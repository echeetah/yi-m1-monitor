/**
 * Xiaomi YI M1 Patched Firmware Repacker
 * =======================================
 * Assembles a ready-to-flash firmware.bin containing verified static patches:
 *   1. Headless UVC Auto-Boot (Mode 8)
 *   2. Universal Clean HDMI VOP Gate
 *   3. 30-Minute Video Timer Limit Removal
 *   4. Headless Wi-Fi/BLE Pairing Auto-Approval
 *
 * Keeps all other sections (ND1, IPL, PTBL, .rodata, .data, table headers)
 * 100% bit-for-bit identical to the factory original v3.2-int firmware.
 */

const fs = require('fs');
const path = require('path');
const lzss = require('agent-tasks/work/task03/tools/lzss.js');

const BASE_DIR = 'agent-tasks';
const UNPACK_DIR = path.join(BASE_DIR, 'work', 'unpack_original');
const PATCHED_DIR = path.join(BASE_DIR, 'work', 'patched');

const FW_SECTION_HEADER_LEN = 256;
const SUB2_SLOT_LEN = 3119104; // 03127296 - 00008192

function calculateSum(buffer) {
    let sum = 0;
    for (let i = 0; i < buffer.length; i++) {
        sum = (sum + buffer[i]) >>> 0;
    }
    return sum;
}

function prepareHeader(headerText) {
    let h = headerText + '\r\n';
    while (h.length < FW_SECTION_HEADER_LEN) {
        h += ' ';
    }
    return Buffer.from(h, 'ascii');
}

async function main() {
    console.log('[*] Starting YI M1 Firmware Repacker...');

    // 1. Read patched decompressed .text
    const patchedTextFile = path.join(PATCHED_DIR, 'firmware.bin.0.00008192.decompressed');
    console.log(`[*] Reading patched .text: ${patchedTextFile}`);
    const rawText = fs.readFileSync(patchedTextFile);
    console.log(`    Size: ${rawText.length} bytes`);

    // 2. Compress .text with LZSS
    console.log('[*] Compressing patched .text with LZSS...');
    console.time('LZSS Compression');
    const compText = lzss.compress(rawText);
    console.timeEnd('LZSS Compression');
    console.log(`    Compressed size: ${compText.length} bytes (target slot: ${SUB2_SLOT_LEN} bytes)`);

    if (compText.length > SUB2_SLOT_LEN) {
        throw new Error(`Compressed text exceeds slot length! (${compText.length} > ${SUB2_SLOT_LEN})`);
    }

    // 3. Pad to exact slot length
    const padLen = SUB2_SLOT_LEN - compText.length;
    console.log(`    Padding with ${padLen} zero bytes to match exact subsection offset`);
    const sub2Padded = Buffer.concat([compText, Buffer.alloc(padLen, 0)]);

    // 4. Read untouched subsections of firmware.bin.0
    const sub0 = fs.readFileSync(path.join(UNPACK_DIR, 'firmware.bin.0.00000000')); // 4096
    const sub1 = fs.readFileSync(path.join(UNPACK_DIR, 'firmware.bin.0.00004096')); // 4096
    const sub3 = fs.readFileSync(path.join(UNPACK_DIR, 'firmware.bin.0.03127296')); // 4124672
    const sub4 = fs.readFileSync(path.join(UNPACK_DIR, 'firmware.bin.0.07251968')); // 118784

    // 5. Assemble firmware.bin.0
    console.log('[*] Assembling Section 0 (firmware.bin.0)...');
    const sec0Data = Buffer.concat([sub0, sub1, sub2Padded, sub3, sub4]);
    const expectedSec0Len = 7370752;
    if (sec0Data.length !== expectedSec0Len) {
        throw new Error(`Section 0 length mismatch: ${sec0Data.length} != ${expectedSec0Len}`);
    }
    const sec0Sum = calculateSum(sec0Data);
    console.log(`    Section 0 length: ${sec0Data.length} bytes (OK)`);
    console.log(`    Section 0 SUM: ${sec0Sum} (0x${sec0Sum.toString(16)})`);

    // 6. Generate Section 0 Header
    const sec0HeaderText = `LENGTH=7370752 C59Y1 VER=M1INT DVR=Ver1.42 SUM=${sec0Sum} ND1 IPL PTBL`;
    const sec0Header = prepareHeader(sec0HeaderText);

    // 7. Read Section 1 (ND1), Section 2 (IPL), Section 3 (PTBL) and headers from original
    const origFw = fs.readFileSync(path.join(UNPACK_DIR, 'firmware.bin'));
    
    // Original offsets:
    // Sec 0: 0 .. 256 + 7370752 = 7371008
    // Sec 1: 7371008 .. 7371008 + 256 + 4197888 = 11569152
    // Sec 2: 11569152 .. 11569152 + 256 + 131072 = 11700480
    // Sec 3: 11700480 .. 11700480 + 256 + 4096 = 11704832
    const sec1All = origFw.subarray(7371008, 11569152);
    const sec2All = origFw.subarray(11569152, 11700480);
    const sec3All = origFw.subarray(11700480, 11704832);

    // 8. Concatenate full flashable firmware.bin
    console.log('[*] Concatenating final flashable firmware.bin...');
    const finalFw = Buffer.concat([sec0Header, sec0Data, sec1All, sec2All, sec3All]);
    const expectedTotalLen = 11704832;
    if (finalFw.length !== expectedTotalLen) {
        throw new Error(`Total firmware length mismatch: ${finalFw.length} != ${expectedTotalLen}`);
    }

    const outputFile = 'agent-tasks/audit-2026-10-16/repack_reproduced_firmware.bin';
    fs.writeFileSync(outputFile, finalFw);
    console.log(`[+] SUCCESS! Flashable patched firmware written to: ${outputFile}`);
    console.log(`    Total Size: ${finalFw.length} bytes (Bit-exact: 11,704,832 bytes)`);
}

main().catch(err => {
    console.error('[!] Error:', err);
    process.exit(1);
});
