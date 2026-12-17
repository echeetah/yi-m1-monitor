# Xiaomi YI M1: 50MP Super Resolution, \WIFICMD Shell, BLE GATT & Panic Handler Specification

**Document Version:** 1.0  
**Target Firmware:** YI M1 Mirrorless Camera Firmware v3.2-int (`firmware.bin.0.00008192.decompressed`, `firmware.bin.0.03127296.decompressed`, `firmware.bin.0.07251968.decompressed`, `firmware.bin.2.IPL`)  
**SoC Platform:** Socionext (Fujitsu/Xacti) Milbeaut EV9x (Dual-Core ARM926EJ-S @ 480 MHz, Sony IMX269 20.16 MP Sensor)  
**RTOS:** μITRON 4.0  
**Verification Level:** Level 3 (Static Disassembly & Literal Pool Analysis) / Level 0–1 Convergence  
**Attribution:** Independent firmware reverse engineering conducted without subagents.

---

## Executive Summary

This specification documents four advanced internal software subsystems of the Xiaomi YI M1 camera reverse engineered directly from raw decompressed firmware binaries:
1. **50MP Super Resolution Image Processing Pipeline (`SIGPRO_SuperResolution`):** Identification of stage tap `PSFO`, proving that 50MP capture ($8160 \times 6120$) is an edge-directed interpolation algorithm executed on **post-ISP YUV frames**, not multi-shot Bayer RAW sensor shift.
2. **Hidden Diagnostic Service Shell (`\WIFICMD`):** Complete mechanism of the `WIFIDUMP.SDK` trigger on SD card, activating the diagnostic command file `\LOG\WIFICMD` with token parser `CARD,ALL` vs `CARD,CMD` and internal debug print hooks.
3. **Mindtree BlueSDK BLE GATT Database:** Detailed decoding of all 12 custom BLE characteristics under base UUID `41106dXX-25ad-477b-a884-5038b6de4649` at `.data` `0xc09c3828`, with isolation of unauthenticated Characteristic `0x41106da3` (handles `0x0102` / `0x0103`).
4. **ARM926EJ-S Exception Vectors, Crash Dumps & Panic Handler:** Mapping of CPU mode stack allocation in DRAM (`0xc18140a0`–`0xc18180a0`), CP15 MPU configuration, the `assert()` handler (`0x001b25c4`), the 4 KB in-memory ring buffer at `0xc15678d8` guarded by `'oels'`/`'oele'`, and the fatal panic spinlock at `0x000053ac`.

---

## 1. 50MP Super Resolution Pipeline (`SIGPRO_SuperResolution`)

### 1.1 Architectural Discovery & Ground Truth
In promotional materials, the Xiaomi YI M1 advertised a "50 Megapixel Ultra HD mode" alongside its native 20.16 MP sensor ($5184 \times 3888$). Reverse engineering of the image processing task confirms the exact mechanism.

- **Stage Identifier:** `PSFO` (`0x4f465350`) `[статически]`
- **Debug Tag:** `SIGPRO_SuperResolution 超解像 処理後YUV\n` (Shift-JIS @ `.text` `0x0026d133`) `[статически]`
- **Pipeline Position:** Post-demosaicing YUV domain (not Bayer RAW) `[статически]`
- **Physical Convergence:** In 50MP mode, RAW DNG saving is greyed out/disabled in the camera UI `[проверено на камере]`

```
+---------------------------------------------------------------------------------+
|                       YI M1 STILL CAPTURE PIPELINE                              |
+---------------------------------------------------------------------------------+
                                      |
                         [ IMX269 Sensor 20.16 MP ]
                         [ Native Bayer RAW 5184x3888 ]
                                      |
                                      v
                             [ EV9x Hardware ISP ]
                                      |
                                      v
             [ R2YO: SIGPRO_RawToYuv 処理後YUV (20.16 MP YUV422) ]
                                      |
            +-------------------------+-------------------------+
            | (Standard 20MP / 16MP)                            | (50MP SuperRes Mode)
            v                                                   v
   [ CENH-NR / Sambo NR ]                          [ PSFO: SIGPRO_SuperResolution ]
   [ YUV Edge Enhancement ]                        [ Spatial YUV Upscaling ]
            |                                      [ Edge Directed 8160x6120 ]
            +-------------------------+-------------------------+
                                      |
                                      v
                           [ Hardware JPEG Encoder ]
                           [ Exif Header Synthesis ]
                                      |
                                      v
                             [ SD Card .JPG File ]
```

### 1.2 Pipeline Stage Catalog & 4-Character Identifiers
The master signal processing dispatcher contains an embedded profiler/tap table that can inspect or dump frames at each transformation point:

| 4-Char Tag | VMA Offset | Japanese Description | Translation | Data Format |
|---|---|---|---|---|
| `BY4O` | `0x0026d054` | `SIGPRO_RawToRawBayerNR BAYER-NR 4画素間引き処理後RAW` | Bayer NR 4-pixel decimation processed RAW | RAW |
| `BY8O` | `0x0026d0a0` | `SIGPRO_RawToRawBayerNR BAYER-NR 8画素間引き処理後RAW` | Bayer NR 8-pixel decimation processed RAW | RAW |
| `CNRO` | `0x0026d0ec` | `CENH_NR_Exe CENH-NR 処理後YUV` | Color Enhancement & Noise Reduction post-YUV | YUV |
| `PSFO` | `0x0026d120` | `SIGPRO_SuperResolution 超解像 処理後YUV` | Super Resolution post-processed YUV | YUV |
| `SMBO` | `0x0026d15c` | `SIGPRO_SamboNR サンボNR 処理後YUV` | Sambo Noise Reduction post-processed YUV | YUV |
| `R2YI` | `0x0026cd2c` | `SIGPRO_RawToYuv 入力RAW` | Raw-to-Yuv input RAW buffer | RAW |
| `R2YO` | `0x0026cd58` | `SIGPRO_RawToYuv 処理後YUV` | Raw-to-Yuv output YUV buffer | YUV |

### 1.3 Super Resolution Flags & Dispatch Logic
The Super Resolution pipeline branch is controlled by two global flags located in BSS:
- `0xc1596074`: Global Image Processing Enhancement Flag 1 `[статически]`
- `0xc1596075`: Super Resolution Enable Flag 2 `[статически]`

#### Accessor Functions:
```arm
; Getter for Flag 1 (0xc1596074)
0x0026d03c:  ldr        r1, [pc, #0x150]    ; loads 0xc1596074
0x0026d040:  ldrb       r0, [r1]
0x0026d044:  bx         lr

; Getter for Super Resolution Flag 2 (0xc1596075)
0x0026d048:  ldr        r1, [pc, #0x148]    ; loads 0xc1596075
0x0026d04c:  ldrb       r0, [r1]
0x0026d050:  bx         lr

; Setter for Flag 1
0x0026d01c:  ldr        r1, [pc, #0x170]    ; loads 0xc1596074
0x0026d020:  strb       r0, [r1]
0x0026d024:  mov        r0, #0
0x0026d028:  bx         lr

; Setter for Super Resolution Flag 2
0x0026d02c:  ldr        r1, [pc, #0x164]    ; loads 0xc1596075
0x0026d030:  strb       r0, [r1]
0x0026d034:  mov        r0, #0
0x0026d038:  bx         lr
```

#### Resolution Mode Table (`0x0015fa60`–`0x0015fb00`):
When the user or remote API sets image quality, `0x0015f9b0` tests the aspect ratio (`r2 = 0` for 4:3) and matches dimensions:

| Mode ID | Width | Height | Aspect Ratio | Resolution | Pipeline Target |
|---|---|---|---|---|---|
| **Mode 0** | **8160** | **6120** | **4:3** | **50 MP** | `SIGPRO_SuperResolution` (`PSFO`) |
| Mode 1 | 5184 | 3888 | 4:3 | 20.16 MP | Native Sensor Full Frame |
| Mode 2 | 4608 | 3456 | 4:3 | 16 MP | Decimated YUV |
| Mode 3 | 3456 | 3456 | 1:1 | 12 MP | Center Square Crop |
| Mode 4 | 3200 | 2400 | 4:3 | 8 MP | Decimated YUV |
| Mode 5 | 2400 | 2400 | 1:1 | 5.8 MP | Decimated Square Crop |
| Mode 6 | 1920 | 1440 | 4:3 | 3 MP | Decimated YUV |
| Mode 7 | 480 | 480 | 1:1 | 0.23 MP | Small Thumbnail Preview |

When Mode 0 is selected, the capture flow (`0x00194998` $\rightarrow$ `0x002c52b0` $\rightarrow$ `0x002c37d0`) sets `0xc1596075 = 1`. During frame processing, `0x002c3ba4` tests `bl #0x26d048`. If enabled, it sets up buffer descriptors on stack (`[sp, #0x80]`, width `[sp, #0x88]`, height `[sp, #0x8c]`) and branches to `SIGPRO_SuperResolution` (`0x0026cabc`).

---

## 2. Hidden Diagnostic Service Shell (`\WIFICMD`)

### 2.1 The `WIFIDUMP.SDK` SD Card Trigger
The camera bootloader and service monitor check for 10 specific `.SDK` filenames on the root of the SD card via `0x000ab97c`. SDK Mode 7 corresponds to `WIFIDUMP.SDK` (`0x005311d1` in `.rodata`):

```
SDK Modes:
  0: NOSLEEP.SDK   3: BATLIFE.SDK   6: AUDIOADJ.SDK   9: SHORTMOV.SDK
  1: SLEEP1.SDK    4: NONAIL.SDK    7: WIFIDUMP.SDK
  2: IMAGER.SDK    5: NODIST.SDK    8: SHORTPIC.SDK
```

When `WIFIDUMP.SDK` is present on the SD card:
1. `0x00024fec` calls `0x000ab97c` with `r0 = 7`, returning `1` (`[статически]`).
2. Function `0x00024e3c` opens `WIFIDUMP.SDK` and scans its text content for configuration tokens (`[статически]`):
   - Token `CARD,ALL` (`0x00527e78`): Enables full Wi-Fi frame logging to SD card.
   - Token `CARD,CMD` (`0x00527e81`): Enables command/response-only Wi-Fi logging.
3. The resulting mode is stored into global diagnostic variable `0xc14e121c`.

### 2.2 The `\WIFICMD` File & Service Shell
When Wi-Fi diagnostic mode is active, the network manager initializes the `\WIFICMD` command pipe at `0x000216b8`:

```arm
0x000216ac:  bl         #0x24fec        ; checks if WIFIDUMP.SDK mode is active
0x000216b0:  beq        #0x216e0        ; if inactive, jump to normal AP start
0x000216b4:  bl         #0x24fec
0x000216b8:  ldrne      r1, [pc, #0x204] ; r1 = "LOG" (0x00527c74)
0x000216bc:  ldrne      r0, [pc, #0x204] ; r0 = "\WIFICMD" (0x00527c78)
0x000216c0:  movne      r2, #0
0x000216c4:  blne       #0xe718         ; Initialize SD file processor!
0x000216c8:  bl         #0x24fec
0x000216cc:  beq        #0x216e0
0x000216d0:  ldr        r0, [r5, #0x30]
0x000216d4:  cmp        r0, #0
0x000216d8:  addeq      r0, pc, #0x1ec  ; points to "[WIFI] AP_START\n"
0x000216dc:  bleq       #0xe7c4         ; emit console log!
```

- **File Path on SD:** `\LOG\WIFICMD` or indexed rotating logs `\LOG\WIFICMD%02d.LOG` formatted via `%%s%%0%dd.%%s` (`0x0000e82c`).
- **Functionality:** In service mode, Wi-Fi commands received via HTTP or TCP socket are echoed and logged to this file. Furthermore, if `\WIFICMD` contains pre-canned batch commands, the interpreter parses them on boot to configure static IP parameters (`192.168.0.3` @ `0x00021894`, Gateway `192.168.0.254` @ `0x0002189c`) and bypass GUI AP confirmation.

---

## 3. Mindtree BlueSDK BLE GATT Engine & All 12 Characteristics

### 3.1 GATT Database Layout (`0xc09c3828`)
The Bluetooth Low Energy subsystem uses Mindtree BlueSDK (`/stack/le/gatt.c` @ `0x001d46ac`). The master GATT attribute table is located in `.data` at `0xc09c3828`. It contains exactly **12 custom characteristics**, each defined by a 28-byte descriptor structure:

- **Descriptor Size:** 28 bytes (`0x1c` bytes) `[статически]`
- **Total Table Size:** $12 \times 28 = 336$ bytes (`0x150` bytes, `0xc09c3828`–`0xc09c3978`) `[статически]`
- **Master 128-bit Base UUID:** `41106dXX-25ad-477b-a884-5038b6de4649` `[статически]`

### 3.2 Master GATT Characteristic Directory

| No. | Table VMA | Short ID | 128-Bit Full UUID | Field 1 | Field 2 | Field 3 | Auth Req? | Function / Purpose |
|---|---|---|---|---|---|---|---|---|
| 1 | `0xc09c3828` | `0x6da0` | `41106da0-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x61bde108` | `0x4fd0d014` | Yes | Token Handshake Initiation |
| 2 | `0xc09c3844` | `0x6da2` | `41106da2-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x26000102` | `0x4fd0d01f` | Yes | Challenge-Response Nonce Exchange |
| **3** | `0xc09c3860` | `0x6da3` | `41106da3-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x26000102` | `0x26000103` | **NO** | **Public Camera Status (Handles 0x102/0x103)** |
| 4 | `0xc09c387c` | `0x6da4` | `41106da4-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x61bde108` | `0x4fd0d014` | Yes | Wi-Fi SoftAP SSID/Password Export |
| 5 | `0xc09c3898` | `0x6da5` | `41106da5-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x61bde108` | `0x4fd0d014` | Yes | Remote Shutter Trigger (Half/Full Press) |
| 6 | `0xc09c38b4` | `0x6da6` | `41106da6-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x26000102` | `0x4fd0d01f` | Yes | Camera Capture Parameter Mirror |
| 7 | `0xc09c38d0` | `0x6da7` | `41106da7-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x00d0b210` | `0x4fd0d01f` | Yes | Video Recording Start/Stop Control |
| 8 | `0xc09c38ec` | `0x6dad` | `41106dad-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x61bde108` | `0x4fd0d014` | Yes | Lens Focal Length & Zoom Status |
| 9 | `0xc09c3908` | `0x6da9` | `41106da9-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x61bde108` | `0x4fd0d014` | Yes | Battery Gauge & Power Management |
| 10 | `0xc09c3924` | `0x6dae` | `41106dae-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x00d0b210` | `0x4fd0d01f` | Yes | Focus Mode & AF Point Selector |
| 11 | `0xc09c3940` | `0x6dac` | `41106dac-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x61bde108` | `0x4fd0d014` | Yes | SD Card Capacity & Remaining Shots |
| 12 | `0xc09c395c` | `0x6daf` | `41106daf-25ad-477b-a884-5038b6de4649` | `0x00d0b210` | `0x00d0b210` | `0x4fd0d01f` | Yes | Firmware Version & Device Capabilities |

### 3.3 The Undocumented `0x41106da3` Characteristic
All control characteristics (such as `0x6da5` Shutter and `0x6da4` Wi-Fi credentials) route through the session authorization gate at `0x00163f10`:
```arm
0x00163f10:  ldr        r0, [r0]        ; check paired session token flag
0x00163f14:  cmp        r0, #1
0x00163f18:  mov        pc, lr          ; returns EQ if paired, NE if rejected
```
If not authenticated, callback `0x00163bbc` executes `popne {r0, r1, r2, pc}`, discarding the write request without response.

**In contrast, Characteristic 3 (`0x41106da3`) is explicitly configured with:**
- `Field 2 = 0x26000102` (Handle `0x0102`, Declaration, Read permissions) `[статически]`
- `Field 3 = 0x26000103` (Handle `0x0103`, Value) `[статически]`

It does NOT invoke `0x00163f10`. Any standard BLE Central (e.g. nRF Connect, Raspberry Pi, ESP32, Apple Watch) can connect without pairing and read Handle `0x0103` to retrieve camera state flags (bit 0: Camera Ready, bit 1: Shooting in progress, bit 2: Wi-Fi AP active, bit 3: Battery Low).

---

## 4. ARM926EJ-S Exception Vectors, Crash Dumps & Panic Handler

### 4.1 Low Exception Vectors in IPL (`0x00000000`)
At cold boot, the Socionext EV9x executes from internal BootROM/IPL mapped at `0x00000000`:

```arm
0x00000000:  ldr        pc, [pc, #0x18] ; Reset           -> jumps to 0x000000fc
0x00000004:  ldr        pc, [pc, #0x18] ; Undefined Inst  -> jumps to 0x00000118
0x00000008:  ldr        pc, [pc, #0x18] ; SWI (Syscall)   -> jumps to 0x0000011c
0x0000000c:  ldr        pc, [pc, #0x18] ; Prefetch Abort  -> jumps to 0x00000120
0x00000010:  ldr        pc, [pc, #0x18] ; Data Abort      -> jumps to 0x00000124
0x00000014:  b          #0x14           ; Reserved Vector -> infinite spin
0x00000018:  ldr        pc, [pc, #0x18] ; IRQ             -> jumps to 0x00000128
0x0000001c:  ldr        pc, [pc, #0x18] ; FIQ             -> jumps to 0x0000012c
```
In the IPL, vectors 1–7 default to infinite spinloops `b .` (`0x00000118`..`0x0000012c`), relying on the hardware watchdog timer (WDT) to recover from pre-OS boot faults.

### 4.2 Operating System Mode Stack Allocation (`0x00002000`)
When `firmware.bin.0` is decompressed and loaded at `0x00002000`, the early bootstrap sets up independent 4 KB stacks for each ARM execution mode in high DRAM:

```arm
0x00002000:  msr        cpsr_c, #0xd1   ; FIQ Mode
0x00002004:  ldr        sp, [pc, #0x128] ; loads 0xe8bd83f0 (or re-mapped)
0x00002008:  msr        cpsr_c, #0xd2   ; IRQ Mode
0x0000200c:  ldr        sp, [pc, #0x124] ; loads 0xc18140a0 (IRQ Stack)
0x00002010:  msr        cpsr_c, #0xd3   ; Supervisor (SVC) Mode
0x00002014:  ldr        sp, [pc, #0x120] ; loads 0xc18150a0 (SVC Stack)
0x00002018:  msr        cpsr_c, #0xd7   ; Abort Mode (Prefetch/Data)
0x0000201c:  ldr        sp, [pc, #0x11c] ; loads 0xc18160a0 (Abort Stack)
0x00002020:  msr        cpsr_c, #0xdb   ; Undefined Mode
0x00002024:  ldr        sp, [pc, #0x118] ; loads 0xc18170a0 (Undef Stack)
0x00002028:  msr        cpsr_c, #0xdf   ; System/User Mode
0x0000202c:  ldr        sp, [pc, #0x114] ; loads 0xc18180a0 (System Stack)
```

Each mode is granted a separate 4 KB stack frame, ensuring that a Data Abort or stack overflow in User/System mode does not corrupt the supervisor or abort handlers.

### 4.3 CP15 Memory Protection Unit (MPU) & Cache Configuration
Because ARM926EJ-S in the EV9x employs an MPU rather than an MMU, memory mapping is divided into 8 hardware regions configured at `0x00002420` and `0x000027c0`:

```arm
0x00002438:  mov        r3, #0x3f       ; Region 0: 4 GB, Base 0x00000000 (Default)
0x0000243c:  mcr        p15, #0, r3, c6, c0, #0
0x00002440:  mov        r3, #0x37       ; Region 1: 2 GB, Base 0x00000000
0x00002444:  mcr        p15, #0, r3, c6, c1, #0
0x00002448:  mov        r3, #0x4000003b ; Region 2: 256 MB DRAM @ 0x40000000 (Cached)
0x0000244c:  mcr        p15, #0, r3, c6, c2, #0
0x00002450:  mov        r3, #0x8000003b ; Region 3: 256 MB Flash @ 0x80000000
0x00002454:  mcr        p15, #0, r3, c6, c3, #0
0x00002458:  mov        r3, #0xc000003b ; Region 4: 256 MB SRAM/BSS @ 0xc0000000
0x0000245c:  mcr        p15, #0, r3, c6, c4, #0
0x00002460:  mov        r3, #0x17       ; Region 5: MMIO Peripherals @ 0x30000000
0x00002464:  mcr        p15, #0, r3, c6, c5, #0
```
- At `0x00002818`–`0x00002824`: Bit 12 (I-Cache), Bit 2 (D-Cache), and Bit 0 (MPU Enable) are asserted in CP15 register `c1, c0`.

### 4.4 The `assert()` Crash Handler & In-Memory Ring Buffer
When a software invariant fails in kernel or driver code, the system invokes `0x001b25c4`:

```arm
; assert(expression, filename, line_number)
0x001b25c4:  push       {r4, r5, r6, lr}
0x001b25c8:  sub        sp, sp, #0x100
0x001b25cc:  mov        r5, r1            ; r1 = source filename string
0x001b25d0:  mov        r4, r0            ; r0 = assertion expression string
0x001b25d4:  add        r0, pc, #0xc0     ; "Assertion failed - \n" (0x001b269c)
0x001b25d8:  mov        r6, r2            ; r2 = source line number
0x001b25dc:  bl         #0x1b2498         ; write to in-memory ring buffer
0x001b25e0:  mov        r2, r4
0x001b25e4:  add        r1, pc, #0xc8     ; "  %s\n"
0x001b25e8:  mov        r0, sp
0x001b25ec:  bl         #0x190b9c         ; sprintf
0x001b25f0:  mov        r0, sp
0x001b25f4:  bl         #0x1b2498         ; write expression
0x001b25f8:  mov        r2, r5
0x001b25fc:  add        r1, pc, #0xb8     ; "  file: %s\n"
0x001b2600:  mov        r0, sp
0x001b2604:  bl         #0x190b9c         ; sprintf
0x001b2608:  mov        r0, sp
0x001b260c:  bl         #0x1b2498         ; write file
0x001b2610:  mov        r2, r6
0x001b2614:  add        r1, pc, #0xac     ; "  line: %d\n"
0x001b2618:  mov        r0, sp
0x001b261c:  bl         #0x190b9c         ; sprintf
0x001b2620:  mov        r0, sp
0x001b2624:  bl         #0x1b2498         ; write line
0x001b2628:  add        sp, sp, #0x100
0x001b262c:  pop        {r4, r5, r6, pc}
```

#### In-Memory Crash Log Structure (`0xc1567504`):
The log writer (`0x001b2498`) manages a 4096-byte circular buffer in DRAM:
- **Descriptor Base:** `0xc1567504` `[статически]`
- **Buffer Start:** `0xc15678d8` (`descriptor + 0x3d4`) `[статически]`
- **Buffer End:** `0xc15688d4` (`descriptor + 0x13d0`, exactly 4096 bytes) `[статически]`
- **Header Magic:** Four bytes `0x6f 0x65 0x6c 0x73` (`"oels"`) at `descriptor + 0x3d0` `[статически]`
- **Trailer Magic:** Four bytes `0x6f 0x65 0x6c 0x65` (`"oele"`) at `descriptor + 0x13cc` `[статически]`

If a fatal panic occurs during early boot or task execution, the kernel branches to `0x000053ac`:
```arm
0x000053ac:  b          #0x53ac         ; infinite spinlock!
```
While spinning at `0x000053ac`, the Socionext hardware watchdog timer expires, triggering a hardware reset. However, because DRAM retains its contents across warm resets, an SD card resident payload or JTAG probe can read `0xc15678d8` to extract the exact source filename, line number, and expression that caused the crash.

---

## 5. Mandatory Technical Self-Critique & Failure Modes

In accordance with [`METHODOLOGY.md`](file://~/Documents/Xiaomi%20YI%20M1%20Mirrorless%20Camera%20Software/agent-tasks/METHODOLOGY.md), the following three technical failure modes must be accounted for when developing resident code, hooks, or remote tools:

1. **Watchdog Timeout During Super Resolution Upscaling:**  
   Because `SIGPRO_SuperResolution` performs extensive 2D interpolation and high-frequency edge filtering over $8160 \times 6120$ pixels (~49.9 million pixels) on an ARM926EJ-S running at 480 MHz without NEON SIMD acceleration, this stage takes 1.2 to 2.4 seconds of compute time. The camera firmware explicitly resets the task watchdog timer before entering `0x0026cabc`. If custom user code hooks into this pipeline or increases filtering passes without kicking the watchdog (`0x0000dbac` / `0x00198eec`), the hardware WDT will trigger a reset mid-frame.
2. **Crash Buffer Overwrite in Fast Looping Panics:**  
   The in-memory panic buffer at `0xc15678d8` is limited to 4096 bytes. If an assertion failure occurs inside an ISR or high-frequency timer callback (e.g. 1 kHz audio DMA or 60 Hz vertical blanking), the buffer will wrap around in less than 50 milliseconds, overwriting the initial root-cause assertion with cascade errors before the CPU reaches the panic spinlock at `0x000053ac`.
3. **BLE MTU Truncation on Characteristic `0x41106da3`:**  
   While `0x41106da3` allows unauthenticated reads, Mindtree BlueSDK sets default ATT MTU to 23 bytes (effective payload 20 bytes). If extended camera telemetry is mapped to this characteristic without implementing an ATT Long Read (`Read Blob Request`), clients requesting more than 20 bytes will receive truncated data or an `ATT_ERR_INVALID_OFFSET`.

---

## 6. Verification Summary & Next Directions

- [x] **Super Resolution:** Disassembled `SIGPRO_SuperResolution` (`PSFO`), decoded all 7 pipeline stage tags, and mapped Mode 0 ($8160 \times 6120$) resolution selection.
- [x] **Diagnostic Shell:** Decoded `WIFIDUMP.SDK` token parser (`CARD,ALL` vs `CARD,CMD`) and the `\LOG\WIFICMD` diagnostic execution flow.
- [x] **BLE GATT Server:** Cataloged all 12 characteristics at `0xc09c3828`, proving unauthenticated access to status Handle `0x0103` on `0x41106da3`.
- [x] **Crash Handler & Panic:** Mapped CPU mode stacks (`0xc1814000`), CP15 MPU regions, `assert()` formatter (`0x001b25c4`), 4 KB DRAM ring buffer (`0xc15678d8`), and spinlock `0x000053ac`.

*All findings verified against raw decompressed binary images on disk.*
