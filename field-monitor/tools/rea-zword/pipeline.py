#!/usr/bin/env python3
"""REA + zword dual-tool pipeline for the YI M1 camera firmware.

Both tools analyze the same ARM32 ELF carrier built by build_carrier.py, so
their results are directly comparable at the same virtual addresses.
REA (Ghidra) is the primary structural/decompilation source; zword is a
fast, independent, provenance-bearing second opinion.

Examples
--------
  python3 tools/rea-zword/pipeline.py env
  python3 tools/rea-zword/pipeline.py build
  python3 tools/rea-zword/pipeline.py analyze 0x154c44 0x162890 --out /tmp/m1-analysis
  python3 tools/rea-zword/pipeline.py xrefs 0x8330e2 --out /tmp/m1-xrefs
  python3 tools/rea-zword/pipeline.py search "RCMF" --out /tmp/m1-search

The pipeline never modifies the firmware or publishes anything.  Analysis
outputs may contain firmware-derived code; keep them out of public commits.
"""

from __future__ import annotations

import argparse
import dataclasses
import datetime
import glob
import hashlib
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import time
from typing import Any

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
BUILD_CARRIER = SCRIPT_DIR / "build_carrier.py"
DEFAULT_OUT = pathlib.Path("/tmp/yi-m1-rea-zword")
DEFAULT_CARRIER = DEFAULT_OUT / "carrier.elf"
DEFAULT_STORE = DEFAULT_OUT / "zword-store"


# --------------------------------------------------------------------------
# Discovery
# --------------------------------------------------------------------------

def _version_key(text: str) -> tuple[int, ...]:
    return tuple(int(n) for n in re.findall(r"\d+", text))


def _newest(paths: list[str]) -> str | None:
    paths = [p for p in paths if os.path.exists(p)]
    if not paths:
        return None
    return sorted(paths, key=_version_key)[-1]


def find_open_firmware(explicit: str | None = None) -> pathlib.Path:
    candidates: list[pathlib.Path] = []
    if explicit:
        candidates.append(pathlib.Path(explicit).expanduser())
    env_path = os.environ.get("YI_M1_OPEN_FIRMWARE")
    if env_path:
        candidates.append(pathlib.Path(env_path).expanduser())
    candidates += [
        pathlib.Path.cwd() / "open-firmware",
        pathlib.Path.cwd().parent / "open-firmware",
        pathlib.Path.cwd().parent / "Xiaomi YI M1 Mirrorless Camera Software"
        / "open-firmware",
        pathlib.Path.home() / "Documents"
        / "Xiaomi YI M1 Mirrorless Camera Software" / "open-firmware",
    ]
    for candidate in candidates:
        resolved = candidate.expanduser().resolve()
        if (resolved / "derived" / "trusted" / "text.decompressed").is_file():
            return resolved
    raise SystemExit(
        "error: open-firmware repository not found. Pass --open-firmware "
        "or set YI_M1_OPEN_FIRMWARE. Tried:\n  "
        + "\n  ".join(str(c) for c in candidates))


@dataclasses.dataclass
class Toolchain:
    rea: str
    node_bin_dir: str
    ghidra: str
    java_home: str
    zword: str
    open_firmware: pathlib.Path

    def env(self) -> dict[str, str]:
        env = os.environ.copy()
        path_parts = [self.node_bin_dir]
        if self.java_home:
            path_parts.append(os.path.join(self.java_home, "bin"))
        env["PATH"] = os.pathsep.join(path_parts + [env.get("PATH", "")])
        env["GHIDRA_INSTALL_DIR"] = self.ghidra
        env["JAVA_HOME"] = self.java_home
        return env


def discover_toolchain(
    open_firmware: pathlib.Path,
    rea: str | None = None,
    zword: str | None = None,
) -> Toolchain:
    # Node: prefer the nvm installation that owns the working `rea`, then the
    # newest nvm node, then whatever is on PATH.
    nvm_dirs = sorted(glob.glob(str(pathlib.Path.home()
                                    / ".nvm/versions/node/*/bin")),
                      key=_version_key)
    node_bin_dir = ""
    rea_bin = rea or os.environ.get("REA_BIN")
    rea_candidates = []
    if rea_bin:
        rea_candidates.append(rea_bin)
    else:
        for d in reversed(nvm_dirs):
            candidate = os.path.join(d, "rea")
            if os.path.isfile(candidate):
                rea_candidates.append(candidate)
                break
        found = shutil.which("rea")
        if found:
            rea_candidates.append(found)
    for candidate in rea_candidates:
        if not os.path.isfile(candidate):
            continue
        # Find the node prefix from the selected nvm directory that has rea.
        for d in reversed(nvm_dirs):
            if os.path.isfile(os.path.join(d, "rea")):
                node_bin_dir = d
                break
        rea_bin = candidate
        break
    if not rea_bin:
        raise SystemExit("error: rea not found; set REA_BIN or install rea-agents")
    if not node_bin_dir:
        # Non-nvm install: use the directory of the node binary on PATH.
        node = shutil.which("node")
        if not node:
            raise SystemExit("error: node not found")
        node_bin_dir = str(pathlib.Path(node).resolve().parent)
    if not os.path.isfile(os.path.join(node_bin_dir, "node")):
        raise SystemExit(f"error: no node executable in {node_bin_dir}")

    # JDK: JAVA_HOME, Homebrew openjdk@25, or the usual system JDK.
    java_home = os.environ.get("JAVA_HOME", "")
    if not os.path.isfile(os.path.join(java_home, "bin", "java")):
        java_candidates = sorted(glob.glob(
            "/opt/homebrew/Cellar/openjdk@25/*/libexec/openjdk.jdk/Contents/Home"))
        opt = "/opt/homebrew/opt/openjdk@25/libexec/openjdk.jdk/Contents/Home"
        if os.path.isfile(os.path.join(opt, "bin", "java")):
            java_candidates.append(opt)
        java_home = _newest(java_candidates) or ""
    if not java_home:
        raise SystemExit(
            "error: JDK 25+ not found; set JAVA_HOME (64-bit full JDK 25+)")

    # Ghidra: GHIDRA_INSTALL_DIR or the newest Homebrew Cellar install.
    ghidra = os.environ.get("GHIDRA_INSTALL_DIR", "")
    if not os.path.isfile(os.path.join(ghidra, "Ghidra",
                                       "application.properties")):
        ghidra_candidates = glob.glob(
            "/opt/homebrew/Cellar/ghidra/*/libexec")
        ghidra = _newest(ghidra_candidates) or ""
    if not ghidra or not os.path.isfile(
            os.path.join(ghidra, "Ghidra", "application.properties")):
        raise SystemExit(
            "error: Ghidra install not found; set GHIDRA_INSTALL_DIR to a "
            "Ghidra 12.2+ libexec directory")

    zword_bin = zword or os.environ.get("ZWORD_BIN") or shutil.which("zword")
    if not zword_bin:
        for candidate in ("/opt/homebrew/bin/zword",
                          "/usr/local/bin/zword"):
            if os.path.isfile(candidate):
                zword_bin = candidate
                break
    if not zword_bin or not os.path.isfile(zword_bin):
        raise SystemExit("error: zword not found; set ZWORD_BIN or install it")

    return Toolchain(
        rea=rea_bin,
        node_bin_dir=node_bin_dir,
        ghidra=ghidra,
        java_home=java_home,
        zword=zword_bin,
        open_firmware=open_firmware,
    )


def tool_versions(tc: Toolchain) -> dict[str, str]:
    env = tc.env()
    versions: dict[str, str] = {}

    def capture(args: list[str]) -> str:
        try:
            proc = subprocess.run(args, env=env, text=True,
                                  stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=120)
            return proc.stdout.strip().splitlines()[0] if proc.stdout.strip() else ""
        except Exception as exc:  # noqa: BLE001
            return f"error: {exc}"

    versions["rea"] = capture([tc.rea, "--version"])
    versions["zword"] = capture([tc.zword, "--version"])
    versions["node"] = capture([os.path.join(tc.node_bin_dir, "node"),
                                "--version"])
    return versions


# --------------------------------------------------------------------------
# Command runner
# --------------------------------------------------------------------------

@dataclasses.dataclass
class CommandRecord:
    args: list[str]
    started: str
    duration_s: float
    exit_code: int | None
    stdout: str
    stderr: str
    note: str = ""


def run_command(
    cmd: list[str],
    env: dict[str, str],
    stdout_path: pathlib.Path,
    stderr_path: pathlib.Path,
    timeout: int,
    log: list[CommandRecord],
    *,
    note: str = "",
) -> int:
    started = datetime.datetime.now(datetime.timezone.utc).isoformat()
    t0 = time.monotonic()
    stdout_path.parent.mkdir(parents=True, exist_ok=True)
    with stdout_path.open("wb") as out, stderr_path.open("wb") as err:
        try:
            proc = subprocess.run(cmd, env=env, stdout=out, stderr=err,
                                  timeout=timeout)
            code: int | None = proc.returncode
        except subprocess.TimeoutExpired:
            code = None
            err.write(f"\n[pipeline] timeout after {timeout}s\n".encode())
    duration = round(time.monotonic() - t0, 3)
    log.append(CommandRecord(cmd, started, duration, code,
                             str(stdout_path), str(stderr_path), note))
    return code if code is not None else -1


def read_json(path: pathlib.Path) -> Any:
    try:
        return json.loads(path.read_text())
    except Exception:  # noqa: BLE001
        return None


def _rea_sha(data: Any) -> str | None:
    if not isinstance(data, dict):
        return None
    return (((data.get("subject") or {}).get("identity") or {})
            .get("sha256"))


def _zword_sha(data: Any) -> str | None:
    if not isinstance(data, dict):
        return None
    value = data.get("binary_id")
    return value if isinstance(value, str) else None


# --------------------------------------------------------------------------
# Normalizers
# --------------------------------------------------------------------------

def read_hex(value: str) -> int:
    text = value.strip().lower()
    if text.startswith("0x"):
        return int(text, 16)
    if re.fullmatch(r"[0-9a-f]+", text):
        return int(text, 16)
    return int(text, 10)


def norm_addr(value: str) -> str:
    return "0x%x" % read_hex(value)


def _proc_row(item: dict) -> dict[str, Any]:
    return {
        "address": item.get("address"),
        "name": item.get("name"),
        "signature": item.get("signature"),
    }


def summarize_rea(data: Any, *, error: str | None = None) -> dict[str, Any]:
    if not isinstance(data, dict):
        return {"available": False, "error": error or "no/invalid JSON result"}
    if "normalized_result" not in data:
        return {"available": False,
                "error": error or data.get("message") or "REA returned no result",
                "code": data.get("code")}
    nr = data.get("normalized_result") or {}
    proc = nr.get("procedure") or {}
    body = proc.get("body") or {}
    pseudocode = nr.get("pseudocode") or ""
    callers = [_proc_row(c) for c in nr.get("callers", [])]
    callees = [_proc_row(c) for c in nr.get("callees", [])]
    incoming = [
        {
            "source_address": r.get("source_address"),
            "kind": (r.get("kind") or {}).get("type"),
            "call": (r.get("kind") or {}).get("call"),
            "jump": (r.get("kind") or {}).get("jump"),
            "indirect": (r.get("kind") or {}).get("indirect"),
        }
        for r in nr.get("incoming_references", [])
    ]
    return {
        "available": True,
        "evidence_id": data.get("evidence_id"),
        "operation": data.get("operation"),
        "provider": (data.get("provider") or {}).get("id"),
        "provider_version": (data.get("provider") or {}).get("version"),
        "procedure": {
            "address": proc.get("address"),
            "name": proc.get("name"),
            "signature": proc.get("signature"),
            "body": {
                "total_bytes": body.get("total_bytes"),
                "span_bytes": body.get("span_bytes"),
                "non_contiguous": body.get("non_contiguous"),
                "ranges": body.get("ranges"),
            },
        },
        "pseudocode_lines": len(pseudocode.splitlines()),
        "pseudocode": pseudocode,
        "assembly_instruction_count": len(nr.get("assembly") or []),
        "callers": callers,
        "callees": callees,
        "incoming_references": incoming,
        "referenced_strings": nr.get("referenced_strings") or [],
        "limitations": nr.get("limitations") or [],
        "limitation_codes": nr.get("limitation_codes") or [],
        "error": error,
    }


def summarize_zword(data: Any, *, error: str | None = None) -> dict[str, Any]:
    if not isinstance(data, dict):
        return {"available": False, "error": error or "no/invalid JSON result"}
    available = bool(data.get("pseudocode")) and not error
    return {
        "available": available,
        "error": error or (None if available else data.get("message")
                           or data.get("error")),
        "binary_id": data.get("binary_id"),
        "address": data.get("address"),
        "address_match": data.get("address_match"),
        "status": data.get("status"),
        "analysis_status": data.get("analysis_status"),
        "function": data.get("function"),
        "candidate_function": data.get("candidate_function"),
        "graph": data.get("graph"),
        "decompilation": data.get("decompilation"),
        "pseudocode_lines": len((data.get("pseudocode") or "").splitlines()),
        "pseudocode": data.get("pseudocode") or "",
        "note": data.get("note"),
        "next": data.get("next"),
    }


def summarize_zword_callers(data: Any, *, error: str | None = None) -> dict[str, Any]:
    if not isinstance(data, dict):
        return {"available": False, "error": error or "no/invalid JSON result"}
    return {
        "available": "error" not in data,
        "error": error or data.get("error"),
        "status": data.get("status"),
        "total": data.get("total"),
        "callers": [
            {
                "address": c.get("address"),
                "call_site_count": c.get("call_site_count"),
                "call_sites": c.get("call_sites"),
                "call_sites_truncated": c.get("call_sites_truncated"),
                "via": c.get("via"),
                "confidence": c.get("confidence"),
                "evidence": c.get("evidence"),
                "extent": c.get("extent"),
                "size": c.get("size"),
            }
            for c in data.get("callers", [])
        ],
        "reference_index": data.get("reference_index"),
        "note": data.get("note"),
        "next": data.get("next"),
    }


def summarize_zword_function_at(data: Any, *, error: str | None = None) -> dict[str, Any]:
    if not isinstance(data, dict):
        return {"available": False, "error": error or "no/invalid JSON result"}
    return {
        "available": True,
        "status": data.get("status"),
        "match": data.get("match"),
        "message": data.get("message"),
        "candidate_function": data.get("candidate_function"),
        "function": data.get("function"),
        "index": data.get("index"),
        "next": data.get("next"),
    }


def summarize_rea_xrefs(data: Any, *, error: str | None = None) -> dict[str, Any]:
    if not isinstance(data, dict):
        return {"available": False, "error": error or "no/invalid JSON result"}
    if "normalized_result" not in data:
        return {"available": False,
                "error": error or data.get("message") or "REA returned no result",
                "code": data.get("code")}
    nr = data.get("normalized_result") or []
    refs: list[dict[str, Any]] = []
    if isinstance(nr, list):
        for row in nr:
            if isinstance(row, str):
                refs.append({"address": row})
            elif isinstance(row, dict):
                refs.append(row)
    return {
        "available": True,
        "error": error,
        "evidence_id": data.get("evidence_id"),
        "provider": (data.get("provider") or {}).get("id"),
        "provider_version": (data.get("provider") or {}).get("version"),
        "references": refs,
        "count": len(refs),
    }


def summarize_zword_xrefs(data: Any, *, error: str | None = None) -> dict[str, Any]:
    if not isinstance(data, dict):
        return {"available": False, "error": error or "no/invalid JSON result"}
    available = "error" not in data
    return {
        "available": available,
        "error": error or data.get("message") or data.get("error"),
        "binary_id": data.get("binary_id"),
        "status": data.get("status"),
        "total": data.get("total"),
        "references": data.get("references") or [],
        "data_references": data.get("data_references") or [],
        "data_references_total": data.get("data_references_total"),
        "subject": data.get("subject"),
        "by_kind": data.get("by_kind"),
        "reference_index": data.get("reference_index"),
        "note": data.get("note"),
        "next": data.get("next"),
    }


def _zref_addr(row: Any) -> str | None:
    if not isinstance(row, dict):
        return None
    for key in ("source", "source_address", "address", "slot_address",
                "site", "from"):
        value = row.get(key)
        if isinstance(value, str):
            return value
    return None


def _addr_set(rows: list[dict]) -> set[str]:
    return {str(r.get("address")).lower() for r in rows if r.get("address")}


def _clip(text: str, limit: int) -> tuple[str, bool]:
    if limit and len(text) > limit:
        return text[:limit], True
    return text, False


def _md_code(text: str, language: str = "c") -> str:
    if not text:
        return "_(no pseudocode)_\n"
    # Avoid an accidental early fence close in pseudocode.
    return f"```{language}\n{text.rstrip()}\n```\n"


def _range_text(body: dict | None) -> str:
    if not body:
        return "?"
    ranges = body.get("ranges") or []
    parts = [f"{r.get('start')}..{r.get('end')}" for r in ranges]
    text = ", ".join(parts) if parts else "unknown"
    return f"{text} (bytes={body.get('total_bytes')}, span={body.get('span_bytes')})"


# --------------------------------------------------------------------------
# Report generation
# --------------------------------------------------------------------------

def render_case_report(
    addr: str,
    *,
    carrier: pathlib.Path,
    carrier_sha: str,
    tools: dict[str, str],
    rea: dict[str, Any],
    zword: dict[str, Any],
    zword_callers: dict[str, Any],
    zword_function_at: dict[str, Any] | None,
    pseudocode_limit: int,
) -> str:
    lines: list[str] = []
    lines.append(f"# YI M1 firmware — {addr} — REA + zword\n")
    lines.append(
        f"- Carrier: `{carrier}`  \n"
        f"  SHA-256: `{carrier_sha}`  \n"
        f"  (ELF32 ARM, .text/.rodata/.data; review the carrier caveat below)")
    lines.append(
        f"- Tools: REA `{tools.get('rea')}` (Ghidra), zword `{tools.get('zword')}`, "
        f"Node `{tools.get('node')}`\n")
    lines.append(
        "> Caveats: static analysis only; nothing was executed. REA's Ghidra ARM "
        "lane requires the carrier's armv7-A/hard-float wrapper declaration, "
        "which is not established firmware ABI. zword boundaries and "
        "arguments are inferred; a partial status means some effects are "
        "unknown. Tool disagreement is expected and is not proof of either "
        "being wrong.\n")

    lines.append("## REA (Ghidra)\n")
    if not rea.get("available"):
        lines.append(f"- **Unavailable/error:** {rea.get('error')}\n")
    else:
        proc = rea.get("procedure") or {}
        lines.append(
            f"- Procedure: `{proc.get('address')}` `{proc.get('name')}`  \n"
            f"  Signature: `{proc.get('signature')}`  \n"
            f"  Body: {_range_text(proc.get('body'))}  \n"
            f"  Evidence: `{rea.get('evidence_id')}` (provider "
            f"{rea.get('provider')} {rea.get('provider_version')})")
        callers = rea.get("callers") or []
        if callers:
            caller_text = ", ".join(
                f"`{c.get('address')}` `{c.get('name')}`" for c in callers)
        else:
            caller_text = "_(none observed)_"
        lines.append(f"- Callers ({len(callers)}): {caller_text}")
        callees = rea.get("callees") or []
        if callees:
            callee_text = ", ".join(
                f"`{c.get('address')}` `{c.get('name')}`" for c in callees)
        else:
            callee_text = "_(none observed)_"
        lines.append(f"- Callees ({len(callees)}): {callee_text}")
        strings = rea.get("referenced_strings") or []
        if strings:
            shown = "; ".join(
                str(s.get("value") if isinstance(s, dict) else s)[:160]
                for s in strings[:8])
            suffix = " …" if len(strings) > 8 else ""
            lines.append(f"- Referenced strings ({len(strings)}): {shown}{suffix}")
        notes = rea.get("limitations") or []
        if notes:
            lines.append("- REA limitations:\n")
            for note in notes:
                lines.append(f"  - {note}")
        pseudo, clipped = _clip(rea.get("pseudocode") or "", pseudocode_limit)
        lines.append("\n### REA pseudocode\n")
        if clipped:
            lines.append(
                f"_(truncated to {pseudocode_limit} characters; full text is in "
                "`rea_function.json` → `normalized_result.pseudocode`)_\n")
        lines.append(_md_code(pseudo))
        lines.append(
            f"Assembly instructions reported: {rea.get('assembly_instruction_count')}; "
            f"pseudocode lines: {rea.get('pseudocode_lines')}.\n")

    lines.append("## zword\n")
    if not zword.get("available"):
        lines.append(f"- **Unavailable/error:** {zword.get('error')}\n")
    else:
        graph = zword.get("graph") or {}
        decomp = zword.get("decompilation") or {}
        lines.append(
            f"- Status: `{zword.get('status')}`; analysis: "
            f"`{zword.get('analysis_status')}`; address match: "
            f"`{zword.get('address_match')}`  \n"
            f"  Graph: `{graph.get('artifact_id')}` status `{graph.get('status')}`, "
            f"blocks={graph.get('block_count')}, instructions="
            f"{graph.get('instruction_count')}  \n"
            f"  Decompilation: `{decomp.get('artifact_id')}` status "
            f"`{decomp.get('status')}`; IR `{decomp.get('ir_status')}`, SSA "
            f"`{decomp.get('ssa_status')}`, unknowns={decomp.get('unknown_count')}  \n"
            f"  Binary ID: `{zword.get('binary_id')}`")
        if zword.get("note"):
            lines.append(f"- Note: {zword.get('note')}")
        pseudo, clipped = _clip(zword.get("pseudocode") or "", pseudocode_limit)
        lines.append("\n### zword pseudocode\n")
        if clipped:
            lines.append(
                f"_(truncated to {pseudocode_limit} characters; full text is in "
                "`zword_decompile.json` → `pseudocode`)_\n")
        lines.append(_md_code(pseudo))
        zc = (zword_callers or {}).get("callers") or []
        if zc:
            rows = []
            for c in zc:
                sites = c.get("call_sites") or []
                rows.append(
                    f"`{c.get('address')}` (via {c.get('via')}, "
                    f"confidence {c.get('confidence')}, "
                    f"sites {c.get('call_site_count')}: "
                    + ", ".join(str(s) for s in sites[:12])
                    + (" …" if c.get("call_sites_truncated") or len(sites) > 12 else "")
                    + ")")
            lines.append(
                f"- Callers ({zword_callers.get('total')}): " + "; ".join(rows))
        else:
            lines.append("- Callers: _(none observed)_")
        if zword_function_at:
            cand = zword_function_at.get("candidate_function") or {}
            lines.append(
                f"- function-at: status `{zword_function_at.get('status')}`, "
                f"match `{zword_function_at.get('match')}`; candidate "
                f"`{cand.get('address')}`..`{cand.get('end')}` "
                f"({cand.get('size')} bytes, confidence "
                f"{cand.get('confidence')}). {zword_function_at.get('message') or ''}")
        if zword_callers and zword_callers.get("note"):
            lines.append(f"- zword index note: {zword_callers.get('note')}")

    lines.append("## Mechanical comparison\n")
    if rea.get("available"):
        rea_set = _addr_set(rea.get("callers") or [])
        zw_set = _addr_set((zword_callers or {}).get("callers") or [])
        if rea_set or zw_set:
            common = sorted(rea_set & zw_set)
            only_rea = sorted(rea_set - zw_set)
            only_zw = sorted(zw_set - rea_set)
            lines.append(
                f"- Caller-function sets (REA uses containing procedures; zword "
                f"uses its inferred boundaries): common={common or '[]'}; "
                f"only REA={only_rea or '[]'}; only zword={only_zw or '[]'}.")
        else:
            lines.append("- No caller rows from either tool.")
        rea_sites = sorted({
            str(r.get("source_address")).lower()
            for r in (rea.get("incoming_references") or [])
            if r.get("source_address")
        })
        zw_callers = (zword_callers or {}).get("callers") or []
        zw_sites = sorted({
            str(s).lower()
            for c in zw_callers
            for s in (c.get("call_sites") or [])
        })
        if rea_sites or zw_sites:
            site_common = sorted(set(rea_sites) & set(zw_sites))
            site_rea = sorted(set(rea_sites) - set(zw_sites))
            site_zw = sorted(set(zw_sites) - set(rea_sites))
            lines.append(
                f"- Call-site sets: common={site_common or '[]'}; "
                f"only REA={site_rea or '[]'}; only zword={site_zw or '[]'}. "
                "REA lists all incoming references (call, jump, data); zword "
                "lists at most eight call sites per caller row and marks "
                "truncation, so an apparent difference is not proof of a "
                "missing site.")
        lines.append(
            f"- REA body bytes={((rea.get('procedure') or {}).get('body') or {}).get('total_bytes')}; "
            f"zword graph blocks={((zword.get('graph') or {}).get('block_count'))}; "
            f"zword decompilation unknowns="
            f"{((zword.get('decompilation') or {}).get('unknown_count'))}.")
    else:
        lines.append("- REA result unavailable; comparison limited to zword.")
    lines.append("")
    lines.append("## Files\n")
    lines.append("- `rea_function.json` — complete REA evidence (raw CLI output)")
    lines.append("- `zword_decompile.json` — zword decompile JSON with provenance pins")
    lines.append("- `zword_callers.json`, `zword_function_at.json` — zword reference/index observations")
    lines.append("- `summary.json` — extracted facts without pseudocode blobs")
    return "\n".join(lines) + "\n"


def render_summary(
    cases: list[dict[str, Any]],
    *,
    carrier: pathlib.Path,
    carrier_sha: str,
    tools: dict[str, str],
) -> str:
    lines = ["# YI M1 firmware — REA + zword analysis summary\n"]
    lines.append(
        f"- Carrier: `{carrier}` (SHA-256 `{carrier_sha}`)\n"
        f"- Tools: REA `{tools.get('rea')}`, zword `{tools.get('zword')}`, "
        f"Node `{tools.get('node')}`\n"
        "- Caveats: static analysis only. REA's Ghidra ARM lane uses the "
        "carrier's armv7-A/hard-float wrapper declaration; zword boundaries "
        "are inferred and its index is partial. See each report's comparison "
        "section.\n")
    lines.append(
        "| Address | REA procedure | REA body bytes | zword status | "
        "zword address match | callers REA/zword | Report |")
    lines.append("|---|---|---:|---|---|---:|---|")
    for case in cases:
        addr = case["address"]
        rea = case["rea"]
        zw = case["zword"]
        name = ((rea.get("procedure") or {}).get("name")
                if rea.get("available") else "n/a")
        body = (((rea.get("procedure") or {}).get("body") or {}).get("total_bytes")
                if rea.get("available") else None)
        if body is None:
            body = "n/a"
        zstatus = zw.get("status") if zw.get("available") else "error"
        zmatch = zw.get("address_match") if zw.get("available") else "n/a"
        rc = len(rea.get("callers") or []) if rea.get("available") else 0
        zc = (case.get("zword_callers") or {}).get("total") or 0
        lines.append(
            f"| `{addr}` | {name} | {body} | {zstatus} | {zmatch} | "
            f"{rc}/{zc} | [REPORT]({addr}/REPORT.md) |")
    lines.append("")
    lines.append(
        "Raw per-address files sit beside each report. `run.json` records the "
        "exact commands, versions and exit codes.\n")
    return "\n".join(lines) + "\n"


# --------------------------------------------------------------------------
# Commands
# --------------------------------------------------------------------------

def cmd_env(args: argparse.Namespace) -> int:
    open_firmware = find_open_firmware(args.open_firmware)
    tc = discover_toolchain(open_firmware, args.rea, args.zword)
    versions = tool_versions(tc)
    info = {
        "platform": platform.platform(),
        "open_firmware": str(open_firmware),
        "rea": tc.rea,
        "zword": tc.zword,
        "node_bin_dir": tc.node_bin_dir,
        "ghidra": tc.ghidra,
        "java_home": tc.java_home,
        "versions": versions,
        "carrier": str(pathlib.Path(args.carrier).expanduser()),
        "zword_store": str(pathlib.Path(args.store).expanduser()),
    }
    if args.json:
        print(json.dumps(info, indent=2))
    else:
        for key, value in info.items():
            print(f"{key}: {value}")
    return 0


def cmd_build(args: argparse.Namespace) -> int:
    open_firmware = find_open_firmware(args.open_firmware)
    carrier = pathlib.Path(args.carrier).expanduser().resolve()
    meta = (pathlib.Path(args.meta).expanduser()
            if args.meta else
            carrier.with_suffix(carrier.suffix + ".meta.json"))
    if carrier.exists() and not args.force:
        existing = read_json(meta) if meta.exists() else None
        if existing and existing.get("carrier_sha256") == hashlib.sha256(
                carrier.read_bytes()).hexdigest():
            print(f"carrier already current: {carrier} "
                  f"(sha256 {existing['carrier_sha256']})")
            return 0
    cmd = [
        sys.executable, str(BUILD_CARRIER),
        "--open-firmware", str(open_firmware),
        "--output", str(carrier),
        "--metadata", str(meta),
    ]
    proc = subprocess.run(cmd)
    return proc.returncode


def cmd_analyze(args: argparse.Namespace) -> int:
    open_firmware = find_open_firmware(args.open_firmware)
    tc = discover_toolchain(open_firmware, args.rea, args.zword)
    env = tc.env()
    carrier = pathlib.Path(args.carrier).expanduser().resolve()
    meta_path = carrier.with_suffix(carrier.suffix + ".meta.json")
    if args.rebuild_carrier or not carrier.exists():
        rc = cmd_build(argparse.Namespace(
            open_firmware=str(open_firmware), carrier=str(carrier),
            meta=str(meta_path), force=True))
        if rc != 0:
            return rc
    carrier_sha = hashlib.sha256(carrier.read_bytes()).hexdigest()
    versions = tool_versions(tc)
    addresses = [norm_addr(a) for a in args.addresses]
    out_dir = pathlib.Path(args.out).expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    carrier_meta_src = carrier.with_suffix(carrier.suffix + ".meta.json")
    if carrier_meta_src.is_file():
        shutil.copy2(carrier_meta_src, out_dir / "carrier.meta.json")
    store = pathlib.Path(args.store).expanduser().resolve()
    store.mkdir(parents=True, exist_ok=True)
    # zword refuses a macOS store root that is group/other accessible.
    try:
        store.chmod(0o700)
    except OSError:
        pass
    commands: list[CommandRecord] = []
    cache_hits: list[dict[str, str]] = []
    cases: list[dict[str, Any]] = []
    started = datetime.datetime.now(datetime.timezone.utc).isoformat()

    for addr in addresses:
        work = out_dir / addr
        work.mkdir(parents=True, exist_ok=True)
        cases.append({"address": addr, "work": work})

    for case in cases:
        addr = case["address"]
        work = case["work"]

        # --- REA ---------------------------------------------------------
        rea_json = work / "rea_function.json"
        rea_err = work / "rea_function.stderr"
        rea_summary: dict[str, Any]
        cached_rea = read_json(rea_json) if rea_json.exists() else None
        if args.no_rea:
            rea_summary = {"available": False, "error": "skipped (--no-rea)"}
        elif (cached_rea is not None and not args.force_rea
              and _rea_sha(cached_rea) == carrier_sha):
            cache_hits.append({"address": addr, "tool": "rea_function",
                               "file": str(rea_json)})
            rea_summary = summarize_rea(cached_rea)
            if not rea_summary.get("available"):
                rea_summary["error"] = (
                    read_log_error(rea_err) or "cached result unavailable; "
                    "rerun with --force-rea")
        else:
            cmd = [tc.rea, "function", str(carrier), addr, "--provider",
                   "ghidra", "--detail", "complete", "--json"]
            code = run_command(cmd, env, rea_json, rea_err,
                               args.rea_timeout, commands,
                               note=f"REA function {addr}")
            data = read_json(rea_json) if code == 0 else None
            rea_summary = summarize_rea(
                data, error=None if code == 0 else read_log_error(rea_err)
                or f"REA exited {code}")
        case["rea"] = rea_summary

        # --- zword -------------------------------------------------------
        if args.no_zword:
            case["zword"] = {"available": False, "error": "skipped (--no-zword)"}
            case["zword_callers"] = {"available": False, "error": "skipped"}
            case["zword_function_at"] = None
        else:
            base = [tc.zword]
            zdec_json = work / "zword_decompile.json"
            zdec_err = work / "zword_decompile.stderr"
            cached_zdec = read_json(zdec_json) if zdec_json.exists() else None
            zdec_cached = (cached_zdec is not None and not args.force_zword
                           and _zword_sha(cached_zdec) == carrier_sha)
            if not zdec_cached:
                cmd = base + ["decompile", str(carrier), addr, "--store",
                              str(store), "--detail", "full"]
                if not args.zword_infer_entry:
                    cmd.append("--assume-entry")
                run_command(cmd, env, zdec_json, zdec_err,
                            args.zword_timeout, commands,
                            note=f"zword decompile {addr}")
            zdata = read_json(zdec_json)
            if zdec_cached:
                cache_hits.append({"address": addr, "tool": "zword_decompile",
                                   "file": str(zdec_json)})
            case["zword"] = summarize_zword(
                zdata, error=None if zdata is not None
                else read_log_error(zdec_err) or "no zword result")

            zc_json = work / "zword_callers.json"
            zc_err = work / "zword_callers.stderr"
            cached_zc = read_json(zc_json) if zc_json.exists() else None
            if (args.force_zword or cached_zc is None
                    or _zword_sha(cached_zc) != carrier_sha):
                cmd = base + ["callers", str(carrier), addr, "--store",
                              str(store), "--detail", "full"]
                run_command(cmd, env, zc_json, zc_err,
                            args.zword_timeout, commands,
                            note=f"zword callers {addr}")
            if (cached_zc is not None and not args.force_zword
                    and _zword_sha(cached_zc) == carrier_sha):
                cache_hits.append({"address": addr, "tool": "zword_callers",
                                   "file": str(zc_json)})
            case["zword_callers"] = summarize_zword_callers(
                read_json(zc_json), error=read_log_error(zc_err) or None)

            zf_json = work / "zword_function_at.json"
            zf_err = work / "zword_function_at.stderr"
            cached_zf = read_json(zf_json) if zf_json.exists() else None
            if (args.force_zword or cached_zf is None
                    or _zword_sha(cached_zf) != carrier_sha):
                cmd = base + ["function-at", str(carrier), addr, "--store",
                              str(store), "--detail", "full"]
                run_command(cmd, env, zf_json, zf_err,
                            args.zword_timeout, commands,
                            note=f"zword function-at {addr}")
            if (cached_zf is not None and not args.force_zword
                    and _zword_sha(cached_zf) == carrier_sha):
                cache_hits.append({"address": addr, "tool": "zword_function_at",
                                   "file": str(zf_json)})
            case["zword_function_at"] = summarize_zword_function_at(
                read_json(zf_json), error=read_log_error(zf_err) or None)

        # --- per-case files ----------------------------------------------
        report = render_case_report(
            addr, carrier=carrier, carrier_sha=carrier_sha, tools=versions,
            rea=case["rea"], zword=case["zword"],
            zword_callers=case.get("zword_callers") or {},
            zword_function_at=case.get("zword_function_at"),
            pseudocode_limit=args.pseudocode_limit,
        )
        (work / "REPORT.md").write_text(report)
        summary = {
            "address": addr,
            "carrier": str(carrier),
            "carrier_sha256": carrier_sha,
            "rea": {k: v for k, v in case["rea"].items() if k != "pseudocode"},
            "zword": {k: v for k, v in case["zword"].items() if k != "pseudocode"},
            "zword_callers": case.get("zword_callers"),
            "zword_function_at": case.get("zword_function_at"),
        }
        (work / "summary.json").write_text(
            json.dumps(summary, indent=2, ensure_ascii=False) + "\n")

    (out_dir / "SUMMARY.md").write_text(render_summary(
        cases, carrier=carrier, carrier_sha=carrier_sha, tools=versions))
    run = {
        "started_at": started,
        "finished_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "platform": platform.platform(),
        "open_firmware": str(open_firmware),
        "tools": {
            "rea": tc.rea, "zword": tc.zword, "node_bin_dir": tc.node_bin_dir,
            "ghidra": tc.ghidra, "java_home": tc.java_home,
        },
        "versions": versions,
        "carrier": str(carrier),
        "carrier_sha256": carrier_sha,
        "addresses": addresses,
        "options": {
            "rea": not args.no_rea, "zword": not args.no_zword,
            "force_rea": args.force_rea, "force_zword": args.force_zword,
            "zword_infer_entry": args.zword_infer_entry,
            "pseudocode_limit": args.pseudocode_limit,
        },
        "commands": [dataclasses.asdict(c) for c in commands],
        "cache_hits": cache_hits,
        "provenance_note": (
            "Raw REA and zword JSON files carry their own operation, "
            "subject/binary identity and evidence IDs. A cache hit is reused "
            "only when that identity matches the current carrier SHA-256."),
    }
    (out_dir / "run.json").write_text(
        json.dumps(run, indent=2, ensure_ascii=False) + "\n")
    print(f"analysis written to {out_dir}")
    print(f"summary: {out_dir / 'SUMMARY.md'}")
    return 0


def cmd_xrefs(args: argparse.Namespace) -> int:
    open_firmware = find_open_firmware(args.open_firmware)
    tc = discover_toolchain(open_firmware, args.rea, args.zword)
    env = tc.env()
    carrier = pathlib.Path(args.carrier).expanduser().resolve()
    if args.rebuild_carrier or not carrier.exists():
        rc = cmd_build(argparse.Namespace(
            open_firmware=str(open_firmware), carrier=str(carrier),
            meta=str(carrier.with_suffix(carrier.suffix + ".meta.json")),
            force=True))
        if rc != 0:
            return rc
    carrier_sha = hashlib.sha256(carrier.read_bytes()).hexdigest()
    versions = tool_versions(tc)
    addresses = [norm_addr(a) for a in args.addresses]
    out_dir = pathlib.Path(args.out).expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    carrier_meta_src = carrier.with_suffix(carrier.suffix + ".meta.json")
    if carrier_meta_src.is_file():
        shutil.copy2(carrier_meta_src, out_dir / "carrier.meta.json")
    store = pathlib.Path(args.store).expanduser().resolve()
    store.mkdir(parents=True, exist_ok=True)
    try:
        store.chmod(0o700)
    except OSError:
        pass
    commands: list[CommandRecord] = []
    cache_hits: list[dict[str, str]] = []
    cases: list[dict[str, Any]] = []

    for addr in addresses:
        work = out_dir / addr
        work.mkdir(parents=True, exist_ok=True)
        case: dict[str, Any] = {"address": addr, "work": work, "rea": {},
                                "zword": {}}

        # REA xrefs (no --provider flag: xrefs help does not expose it)
        rea_json = work / "rea_xrefs.json"
        rea_err = work / "rea_xrefs.stderr"
        cached = read_json(rea_json) if rea_json.exists() else None
        if args.no_rea:
            case["rea"] = {"available": False, "error": "skipped (--no-rea)"}
        elif (cached is not None and not args.force_rea
              and _rea_sha(cached) == carrier_sha):
            cache_hits.append({"address": addr, "tool": "rea_xrefs",
                               "file": str(rea_json)})
            case["rea"] = summarize_rea_xrefs(cached)
        else:
            cmd = [tc.rea, "xrefs", str(carrier), addr, "--detail",
                   "complete", "--json"]
            code = run_command(cmd, env, rea_json, rea_err,
                               args.rea_timeout, commands,
                               note=f"REA xrefs {addr}")
            data = read_json(rea_json) if code == 0 else None
            case["rea"] = summarize_rea_xrefs(
                data, error=None if code == 0 else
                read_log_error(rea_err) or f"REA exited {code}")

        # zword xrefs
        z_json = work / "zword_xrefs.json"
        z_err = work / "zword_xrefs.stderr"
        if args.no_zword:
            case["zword"] = {"available": False, "error": "skipped (--no-zword)"}
        else:
            cached_z = read_json(z_json) if z_json.exists() else None
            if (cached_z is not None and not args.force_zword
                    and _zword_sha(cached_z) == carrier_sha):
                cache_hits.append({"address": addr, "tool": "zword_xrefs",
                                   "file": str(z_json)})
            else:
                cmd = [tc.zword, "xrefs", str(carrier), addr, "--store",
                       str(store), "--detail", "full"]
                run_command(cmd, env, z_json, z_err, args.zword_timeout,
                            commands, note=f"zword xrefs {addr}")
            case["zword"] = summarize_zword_xrefs(
                read_json(z_json), error=read_log_error(z_err) or None)
        cases.append(case)

    def render_one(case: dict[str, Any]) -> str:
        addr = case["address"]
        rea = case["rea"]
        zw = case["zword"]
        lines = [f"# YI M1 firmware — xrefs to {addr} — REA + zword\n"]
        lines.append(f"- Carrier: `{carrier}` (SHA-256 `{carrier_sha}`)\n"
                     f"- Tools: REA `{versions.get('rea')}`, zword "
                     f"`{versions.get('zword')}`\n"
                     "- Static references only; absence in either index is "
                     "not proof that nothing uses the target. zword does not "
                     "index ARM32 computed/global-pointer references.\n")
        lines.append("## REA\n")
        if not rea.get("available"):
            lines.append(f"- **Unavailable/error:** {rea.get('error')}\n")
        else:
            refs = rea.get("references") or []
            lines.append(f"- Xrefs ({rea.get('count')}): "
                         + (", ".join(f"`{r.get('address')}`" for r in refs[:64])
                            if refs else "_(none observed)_"))
            if len(refs) > 64:
                lines.append(f"  - … and {len(refs) - 64} more in raw JSON")
            if rea.get("evidence_id"):
                lines.append(f"- Evidence: `{rea.get('evidence_id')}`")
        lines.append("\n## zword\n")
        if not zw.get("available"):
            lines.append(f"- **Unavailable/error:** {zw.get('error')}\n")
        else:
            lines.append(
                f"- Status: `{zw.get('status')}`; total references: "
                f"{zw.get('total')}; data references: "
                f"{zw.get('data_references_total')}\n"
                f"  Subject: `{json.dumps(zw.get('subject'), ensure_ascii=False)}`")
            refs = zw.get("references") or []
            for row in refs[:32]:
                addr_src = _zref_addr(row)
                fn = row.get("function") if isinstance(row, dict) else None
                lines.append(
                    f"  - `{addr_src}` kind={row.get('kind') if isinstance(row, dict) else '?'} "
                    f"function={fn}")
            if zw.get("note"):
                lines.append(f"- Note: {zw.get('note')}")
        lines.append("\n## Comparison\n")
        rea_addrs = {str(r.get("address")).lower()
                     for r in (rea.get("references") or []) if r.get("address")}
        z_addrs = set()
        for row in (zw.get("references") or []):
            a = _zref_addr(row)
            if a:
                z_addrs.add(str(a).lower())
        z_addrs |= {str(r.get("address", "")).lower()
                    for r in (zw.get("data_references") or [])
                    if isinstance(r, dict) and r.get("address")}
        z_addrs.discard("")
        common = sorted(rea_addrs & z_addrs)
        only_rea = sorted(rea_addrs - z_addrs)
        only_z = sorted(z_addrs - rea_addrs)
        lines.append(
            f"- Address sets: common={common or '[]'}; only REA="
            f"{only_rea or '[]'}; only zword={only_z or '[]'}. REA and zword "
            "index different reference models; check raw rows before drawing "
            "conclusions.")
        return "\n".join(lines) + "\n"

    for case in cases:
        (case["work"] / "REPORT.md").write_text(render_one(case))
        (case["work"] / "summary.json").write_text(json.dumps({
            "address": case["address"],
            "carrier": str(carrier),
            "carrier_sha256": carrier_sha,
            "rea": case["rea"],
            "zword": case["zword"],
        }, indent=2, ensure_ascii=False) + "\n")

    summary_lines = [f"# YI M1 firmware — xrefs — REA + zword\n",
                     f"- Carrier: `{carrier}` (SHA-256 `{carrier_sha}`)\n"
                     f"- Tools: REA `{versions.get('rea')}`, zword "
                     f"`{versions.get('zword')}`\n",
                     "| Address | REA xrefs | zword total | zword data refs | Report |",
                     "|---|---:|---:|---:|---|"]
    for case in cases:
        addr = case["address"]
        rc = (case["rea"].get("count") or 0) if case["rea"].get("available") else "n/a"
        zc = (case["zword"].get("total") or 0) if case["zword"].get("available") else "n/a"
        zd = (case["zword"].get("data_references_total") or 0)             if case["zword"].get("available") else "n/a"
        summary_lines.append(f"| `{addr}` | {rc} | {zc} | {zd} | "
                             f"[REPORT]({addr}/REPORT.md) |")
    (out_dir / "SUMMARY.md").write_text("\n".join(summary_lines) + "\n")
    (out_dir / "run.json").write_text(json.dumps({
        "carrier": str(carrier),
        "carrier_sha256": carrier_sha,
        "addresses": addresses,
        "versions": versions,
        "commands": [dataclasses.asdict(c) for c in commands],
        "cache_hits": cache_hits,
        "provenance_note": (
            "Raw REA and zword JSON files carry their own operation and "
            "subject/binary identity. A cache hit is reused only when that "
            "identity matches the current carrier SHA-256."),
    }, indent=2, ensure_ascii=False) + "\n")
    print(f"xrefs written to {out_dir}")
    print(f"summary: {out_dir / 'SUMMARY.md'}")
    return 0


def read_log_error(path: pathlib.Path) -> str:
    try:
        text = path.read_text(errors="replace").strip()
    except OSError:
        return ""
    return text[-1200:] if text else ""


def slugify(text: str) -> str:
    slug = re.sub(r"[^0-9A-Za-z_.-]+", "_", text).strip("_")
    return slug[:80] or "search"


def cmd_search(args: argparse.Namespace) -> int:
    open_firmware = find_open_firmware(args.open_firmware)
    tc = discover_toolchain(open_firmware, args.rea, args.zword)
    env = tc.env()
    carrier = pathlib.Path(args.carrier).expanduser().resolve()
    if not carrier.exists():
        rc = cmd_build(argparse.Namespace(
            open_firmware=str(open_firmware), carrier=str(carrier),
            meta=str(carrier.with_suffix(carrier.suffix + ".meta.json")),
            force=True))
        if rc != 0:
            return rc
    carrier_sha = hashlib.sha256(carrier.read_bytes()).hexdigest()
    versions = tool_versions(tc)
    out_dir = pathlib.Path(args.out).expanduser().resolve() / slugify(args.pattern)
    out_dir.mkdir(parents=True, exist_ok=True)
    carrier_meta_src = carrier.with_suffix(carrier.suffix + ".meta.json")
    if carrier_meta_src.is_file():
        shutil.copy2(carrier_meta_src, out_dir / "carrier.meta.json")
    store = pathlib.Path(args.store).expanduser().resolve()
    store.mkdir(parents=True, exist_ok=True)
    try:
        store.chmod(0o700)
    except OSError:
        pass
    commands: list[CommandRecord] = []

    # REA search
    rea_data = None
    rea_error = None
    if not args.no_rea:
        rea_json = out_dir / "rea_search.json"
        rea_err = out_dir / "rea_search.stderr"
        cached = read_json(rea_json) if rea_json.exists() else None
        if (cached is not None and not args.force_search
                and _rea_sha(cached) == carrier_sha):
            rea_data = cached
        else:
            cmd = [tc.rea, "search", str(carrier), args.pattern,
                   "--mode", args.mode, "--kind", args.kind, "--json"]
            if args.case_sensitive:
                cmd.append("--case-sensitive")
            code = run_command(cmd, env, rea_json, rea_err, args.rea_timeout,
                               commands, note="REA search")
            if code == 0:
                rea_data = read_json(rea_json)
            else:
                rea_error = read_log_error(rea_err) or f"REA exited {code}"

    # zword search
    zword_data = None
    zword_error = None
    if not args.no_zword:
        zword_json = out_dir / "zword_search.json"
        zword_err = out_dir / "zword_search.stderr"
        if args.kind == "procedures":
            cmd = [tc.zword, "find-function", str(carrier), args.pattern,
                   "--store", str(store), "--detail", "full"]
            if not args.exact:
                cmd.append("--contains")
            if not args.case_sensitive:
                cmd.append("--ignore-case")
        elif args.mode == "regex":
            zword_error = ("zword find-string does not support regex; "
                           "run only REA for regex searches")
        else:
            cmd = [tc.zword, "find-string", str(carrier), args.pattern,
                   "--store", str(store), "--detail", "full"]
            if args.exact:
                cmd.append("--exact")
            if not args.case_sensitive:
                cmd.append("--ignore-case")
        if zword_error is None:
            cached = read_json(zword_json) if zword_json.exists() else None
            if (cached is not None and not args.force_search
                    and _zword_sha(cached) == carrier_sha):
                zword_data = cached
            else:
                code = run_command(cmd, env, zword_json, zword_err,
                                   args.zword_timeout, commands,
                                   note="zword search")
                if code == 0:
                    zword_data = read_json(zword_json)
                else:
                    zword_error = (read_log_error(zword_err)
                                   or f"zword exited {code}")

    lines = [f"# REA + zword search — `{args.pattern}`\n"]
    lines.append(
        f"- Mode: `{args.mode}`; kind: `{args.kind}`; case sensitive: "
        f"{args.case_sensitive}; exact: {args.exact}\n"
        f"- Carrier: `{carrier}` (SHA-256 `{carrier_sha}`)\n"
        f"- Tools: REA `{versions.get('rea')}`, zword `{versions.get('zword')}`\n"
        "- Search semantics differ between the tools and both indexes are "
        "bounded; absence is not proof that a string or function does not "
        "exist. Raw JSON is retained.\n")
    lines.append("## REA\n")
    if args.kind == "procedures":
        rea_kind_note = ("REA `search --kind procedures` searches analyzed "
                         "procedure names.")
    else:
        rea_kind_note = ("REA `search --kind strings` searches the analyzer's "
                         "string inventory; it lists string addresses, not "
                         "instruction xrefs.")
    lines.append(f"- {rea_kind_note}\n")
    if rea_error:
        lines.append(f"- Error: {rea_error}\n")
    else:
        lines.append("_Raw result: `rea_search.json`._\n")
        if isinstance(rea_data, dict):
            nr = rea_data.get("normalized_result")
            rows = nr if isinstance(nr, list) else []
            if rows:
                lines.append(f"- Matches: {len(rows)}\n")
                for row in rows[:20]:
                    if isinstance(row, dict):
                        shown = row.get("value")
                        if shown is None:
                            shown = row.get("name")
                        lines.append(
                            f"  - `{row.get('address')}` "
                            f"{str(shown)[:160]!r}")
            elif isinstance(nr, dict):
                lines.append("- Normalized result keys: "
                             + ", ".join(sorted(nr)[:20]) + "\n")
            else:
                lines.append("- No matches in the retained result.\n")
    lines.append("## zword\n")
    if zword_error:
        lines.append(f"- {zword_error}\n")
    else:
        lines.append("_Raw result: `zword_search.json`._\n")
        if isinstance(zword_data, dict):
            if args.kind == "procedures":
                funcs = (zword_data.get("functions")
                         or zword_data.get("matches") or [])
                lines.append(
                    f"- status: `{zword_data.get('status')}`; matches: "
                    f"{len(funcs)}\n")
                for fn in funcs[:20]:
                    if isinstance(fn, dict):
                        lines.append(
                            f"  - `{fn.get('address')}` {fn.get('name')}")
            else:
                strings = zword_data.get("strings") or []
                lines.append(
                    f"- status: `{zword_data.get('status')}`; "
                    f"indexed_total: {zword_data.get('indexed_total')}; "
                    f"total: {zword_data.get('total')}\n")
                for row in strings[:20]:
                    if not isinstance(row, dict):
                        continue
                    refs = row.get("references_total")
                    funcs = row.get("functions") or []
                    fn_addrs = ", ".join(
                        str(f.get("address") if isinstance(f, dict) else f)
                        for f in funcs[:5])
                    lines.append(
                        f"  - `{row.get('address')}` "
                        f"{str(row.get('text', ''))[:160]!r}; "
                        f"references: {refs}; functions: "
                        f"{fn_addrs or 'none'}")
                if zword_data.get("note"):
                    lines.append(f"- Note: {zword_data.get('note')}")
    lines.append(
        "\nTo follow a string address into code, run REA `xrefs` / zword "
        "`xrefs` on that address, or `analyze` on a function address. Raw "
        "JSON keeps every row and reference index.\n")
    (out_dir / "REPORT.md").write_text("\n".join(lines) + "\n")
    (out_dir / "run.json").write_text(json.dumps({
        "pattern": args.pattern,
        "mode": args.mode,
        "kind": args.kind,
        "case_sensitive": args.case_sensitive,
        "exact": args.exact,
        "carrier": str(carrier),
        "carrier_sha256": carrier_sha,
        "versions": versions,
        "commands": [dataclasses.asdict(c) for c in commands],
    }, indent=2, ensure_ascii=False) + "\n")
    print(f"search written to {out_dir}")
    return 0


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------

def common_target_args(p: argparse.ArgumentParser) -> None:
    p.add_argument("--open-firmware", help="path to open-firmware/")
    p.add_argument("--rea", help="path to the rea executable")
    p.add_argument("--zword", help="path to the zword executable")
    p.add_argument("--carrier", default=str(DEFAULT_CARRIER),
                   help=f"ELF carrier path (default: {DEFAULT_CARRIER})")
    p.add_argument("--store", default=str(DEFAULT_STORE),
                   help=f"zword store directory (default: {DEFAULT_STORE})")


def main() -> int:
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)

    p_env = sub.add_parser("env", help="show discovered tools and versions")
    common_target_args(p_env)
    p_env.add_argument("--json", action="store_true")
    p_env.set_defaults(func=cmd_env)

    p_build = sub.add_parser("build", help="build the shared ELF carrier")
    common_target_args(p_build)
    p_build.add_argument("--meta", default=None,
                         help="carrier metadata JSON path (default: "
                              "<carrier>.meta.json)")
    p_build.add_argument("--force", action="store_true")
    p_build.set_defaults(func=cmd_build)

    p_an = sub.add_parser(
        "analyze", help="run REA function + zword decompile/callers on addresses")
    common_target_args(p_an)
    p_an.add_argument("addresses", nargs="+",
                      help="virtual addresses (0x154c44 or 154c44)")
    p_an.add_argument("--out", default=str(DEFAULT_OUT / "analysis"),
                      help="output directory")
    p_an.add_argument("--rebuild-carrier", action="store_true")
    p_an.add_argument("--force-rea", action="store_true",
                      help="ignore cached rea_function.json")
    p_an.add_argument("--force-zword", action="store_true",
                      help="ignore cached zword results")
    p_an.add_argument("--no-rea", action="store_true")
    p_an.add_argument("--no-zword", action="store_true")
    p_an.add_argument("--zword-infer-entry", action="store_true",
                      help="let zword infer the function boundary instead of "
                           "passing --assume-entry (default assumes the given "
                           "address is a function start)")
    p_an.add_argument("--rea-timeout", type=int, default=900)
    p_an.add_argument("--zword-timeout", type=int, default=180)
    p_an.add_argument("--pseudocode-limit", type=int, default=20000,
                      help="max characters of each pseudocode block in REPORT.md")
    p_an.set_defaults(func=cmd_analyze)

    p_xr = sub.add_parser(
        "xrefs", help="run REA xrefs + zword xrefs on data/string addresses")
    common_target_args(p_xr)
    p_xr.add_argument("addresses", nargs="+",
                      help="virtual addresses (0x8330e2 or 8330e2)")
    p_xr.add_argument("--out", default=str(DEFAULT_OUT / "xrefs"),
                      help="output directory")
    p_xr.add_argument("--rebuild-carrier", action="store_true")
    p_xr.add_argument("--force-rea", action="store_true")
    p_xr.add_argument("--force-zword", action="store_true")
    p_xr.add_argument("--no-rea", action="store_true")
    p_xr.add_argument("--no-zword", action="store_true")
    p_xr.add_argument("--rea-timeout", type=int, default=900)
    p_xr.add_argument("--zword-timeout", type=int, default=180)
    p_xr.set_defaults(func=cmd_xrefs)

    p_se = sub.add_parser("search", help="search strings/procedure names in both tools")
    common_target_args(p_se)
    p_se.add_argument("pattern")
    p_se.add_argument("--out", default=str(DEFAULT_OUT / "search"))
    p_se.add_argument("--mode", choices=["literal", "regex"], default="literal")
    p_se.add_argument("--kind", choices=["strings", "procedures"],
                      default="strings")
    p_se.add_argument("--case-sensitive", action="store_true")
    p_se.add_argument("--exact", action="store_true",
                      help="exact match where the tool supports it")
    p_se.add_argument("--no-rea", action="store_true")
    p_se.add_argument("--no-zword", action="store_true")
    p_se.add_argument("--force-search", action="store_true",
                      help="ignore cached search results for this carrier")
    p_se.add_argument("--rea-timeout", type=int, default=900)
    p_se.add_argument("--zword-timeout", type=int, default=180)
    p_se.set_defaults(func=cmd_search)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
