# Intel 8080A Headless Clock-Edge Hardware Simulator (`lib8080.a`)

A pure C99, zero-dependency **headless hardware simulator** of the **Intel 8080A** microprocessor.

Unlike instruction-level emulators that execute whole opcodes in a single jump (`A += B; PC += 1; cycles += 4;`) and fabricate intermediate states, this engine simulates the processor at **every individual clock edge** ($\phi_1$ rise, $\phi_1$ fall, $\phi_2$ rise, $\phi_2$ fall). It exposes real machine cycles ($M_1 \dots M_5$), T-states ($T_1 \dots T_5, T_W, T_{WH}$), internal latches (`instruction`, `temporary`, `WZ`, `internal_bus`, delayed ALU writeback), hardware control pins (`SYNC`, `DBIN`, `!WR`, `WAIT`, `HLDA`, `INTE`), and tri-state buses with explicit unknown-bit (`X`) and high-impedance (`Z`) logic algebra.

---

## Simulator vs. Emulator: What Makes This Different?

| Aspect | Traditional 8080 Emulator | This 8080A Hardware Simulator |
| --- | --- | --- |
| **Execution Step** | 1 full instruction (`4..18` T-states at once) | **1 clock edge** (`MACHINE_PHI1_RISE`, `PHI1_FALL`, `PHI2_RISE`, `PHI2_FALL`) |
| **Data Representation** | Plain `uint8_t` / `uint16_t` (always initialized to `0`) | **4-State Digital Logic (`0`, `1`, `X` unknown, `Z` high-impedance)** via `.bits`, `.known`, `.drive_mask`, and `.conflict_mask` |
| **Internal Datapath** | Hidden C locals | Observable `instruction`, `temporary`, `wz`, `internal_bus`, `alu_left`, `alu_right`, `alu_result`, and delayed $M_1 T_2$ ALU commit |
| **Pin & Bus Protocol** | Abstract `read_mem(addr)` / `write_mem(addr, val)` callbacks | Real $T_1$ `SYNC` + status word broadcast (`0xA2`, `0x82`, `0x00`, `0x86`, `0x04`, `0x42`, `0x10`, `0x23`, `0x8A`), $T_2/T_3$ `DBIN`, $T_3$ `!WR`, `READY`/`WAIT` ($T_W$), `HOLD`/`HLDA` bus floating, and minimum 3-T-state `RESET` |
| **External Peripherals** | Synchronous C-to-host callbacks inside instruction execution | **Callback-free staged host loop**: observe buses/pins $\rightarrow$ update external devices $\rightarrow$ stage drivers $\rightarrow$ step next clock edge |
| **Failure Semantics** | Silent undefined behavior or crash | **Atomic edge rollback**: unmapped accesses, ROM writes, or indeterminate (`X`) control/addresses abort the edge without mutating CPU, RAM, or clock state |

---

## Clock-Edge Pipeline ($\phi_1 / \phi_2$)

Every T-state consists of four discrete clock edges configured via nanosecond constants in `include/config.h` (default 2 MHz / 500 ns period: $\phi_1 = 100\text{ ns}$, $\text{gap}_{12} = 50\text{ ns}$, $\phi_2 = 250\text{ ns}$, $\text{gap}_{21} = 100\text{ ns}$):

1. **`MACHINE_PHI1_RISE`**:
   - Latches `RESET` input (`reset_latch`), asserts `WAIT` when in $T_W$ (`tstate == 0`), asserts `HLDA` when a latched `HOLD` request is acknowledged ($T_3$ for reads, state after $T_3$ for writes).
   - On write cycles (`MACHINE_MEMORY_WRITE`, `MACHINE_STACK_WRITE`, `MACHINE_OUTPUT`), validates target address (`MACHINE_UNMAPPED` / `MACHINE_READ_ONLY`) at $T_3$ / $T_W$ before pulling `!WR` (`wr_n = 0`) low, and commits the staged write when `!WR` returns high (`wr_n = 1`) on the following $\phi_1$ rise.
2. **`MACHINE_PHI1_FALL`**:
   - Ends the $\phi_1$ pulse; enforces the non-overlap gap before $\phi_2$.
3. **`MACHINE_PHI2_RISE`**:
   - **$T_1$**: Drives 16-bit `address_bus`, raises `SYNC = 1`, and broadcasts the 8-bit status word onto `data_bus`. During `DAD` internal cycles (`MACHINE_INTERNAL`), transfers the source register-pair byte onto `internal_bus` / `temporary` / `alu_right` while external buses stay undriven (`Z`).
   - **$T_2$**: Drops `SYNC = 0`, commits any pending delayed ALU result (`pending_a`, `pending_flags`) from the previous instruction into architectural `A` and `FLAGS`, increments `PC` (or updates `SP`), raises `DBIN = 1` on reads, or drives output data onto `data_bus` on writes.
   - **$T_3$**: Samples `data_bus` on read cycles (`DBIN` drops to `0`), decodes the fetched opcode in $M_1 T_3$, executes low/high byte `ADD`/`ADC` in `DAD` internal cycles, or floats address/data buses to `Z` upon entering $T_{WH}$ (`MACHINE_HALT`).
   - **$T_4$ / $T_5$**: Sequences remaining machine cycles (`M2..M5`), evaluates conditional branch flags (`Z, CY, P, S`), computes register ALU results into the delayed writeback latch, and completes 5-T-state register/stack transfers.
4. **`MACHINE_PHI2_FALL`**:
   - Samples `READY` and `HOLD` at the end of $T_2$ / $T_W$ (entering $T_W$ if `READY == 0` on an external cycle), advances `tstates`, and transitions to the next T-state, machine cycle, or instruction fetch.

---

## Repository Structure

| Path | Role |
| --- | --- |
| `include/machine.h` | Public C99 API: opaque `machine`, `machine_value`, memory/I/O region mapping, driver inputs, bus state, events, and `machine_snapshot`. |
| `include/config.h` | Guarded `#define` clock phase durations (`MACHINE_PHI1_NS`, `MACHINE_GAP12_NS`, `MACHINE_PHI2_NS`, `MACHINE_GAP21_NS`) and driver/event limits. |
| `src/logic.c`, `src/logic.h` | Known-bit mask algebra (`value_and`, `value_or`, `value_xor`, `value_not`, `value_add`, `value_merge`). |
| `src/bus.c`, `src/bus.h` | Tri-state bus resolution, driver bitmasks, and multi-driver contention detection (`conflict_mask`). |
| `src/alu.c`, `src/alu.h` | 8-bit ALU, rotates, partial-known `DAA`, logical `ANA` auxiliary carry (`AC = bit3(A) \| bit3(B)`), and flag generation. |
| `src/opcode.c`, `src/opcode.h` | Complete 256-opcode decoder including undocumented `NOP`, `JMP`, `RET`, `CALL` aliases and 4T/5T $M_1$ state counts. |
| `src/cpu.c`, `src/cpu.h` | Clock-edge microcycle sequencer, delayed ALU commit, `RESET`, `READY`/`WAIT`, `HOLD`/`HLDA`, `HALT`, and `INT`/`INTA` state machines. |
| `src/memory.c`, `src/io.c`, `src/clock.c` | 64 KB memory map (RAM/ROM/External), 256 I/O port map, and 4-edge nanosecond clock counter. |
| `src/machine.c` | Public lifecycle, input validation, bus resolution, and atomic single-edge transaction engine. |
| `src/main.c` | Minimal standalone headless example (`bin/8080`). |
| `tests/diagnostic.c` | Headless CP/M diagnostic runner (`bin/diagnostic`) that boots real `.COM` test ROMs via an 8080 copy routine at `0x0000` without private state setters. |
| `tests/test_*.c` | Native assertion test suites: `test_logic.c`, `test_machine.c`, `test_cpu.c`, `test_edges.c`. |
| `roms/` | Real 8080 diagnostic and instruction exerciser ROMs (`8080PRE.COM`, `TST8080.COM`, `CPUTEST.COM`, `8080EXM.COM`, `8080EXER.COM`). |
| `web/` | Standalone WebAssembly + Interactive SVG Micro-Architecture & Logic Analyzer UI (`8080.wasm`, `index.html`, `app.js`, `wasm_bridge.c`). |
| `docs/fidelity.md` | Pinned SHA-256 reference inventory and behavior-to-source evidence report (*Intel 1975 User's Manual* vs. *KR580VM80A `vm80a.v`* vs. *Inferred*). |

---

## Interactive WebAssembly & SVG Hardware Visualizer (`web/`)

The repository includes a zero-dependency WebAssembly build (`web/8080.wasm`) and an interactive hardware lab UI (`web/index.html`, `web/app.js`) featuring:
- **Live SVG Internal Datapath Diagram**: Visualizes the 8-bit internal data bus, instruction register (`IR`) and decoder, `A` / `ACT` / `TMP` / `ALU` (with delayed $M_1 T_2$ writeback), `PSW` flag bits (`0`, `1`, `X`), register array (`WZ`, `BC`, `DE`, `HL`, `SP`, `PC`), and 3-state external address/data buffers (`Driven`, `High-Z`, `X-Bit`, `Bus Conflict`).
- **64-Edge Digital Logic Analyzer Waveform**: Real-time oscilloscope trace of $\phi_1$, $\phi_2$, `SYNC`, `DBIN`, `!WR`, `WAIT`, `HLDA`, `T-State`, and `Data Bus`.
- **Time-Travel Rewind & Multi-Granularity Pacing**:
  - `⏪ -1 Edge` (rewinds hardware state and RAM writes via a 1,024-edge delta undo ring buffer),
  - `⚡ +1 Edge` ($\phi_1\uparrow, \phi_1\downarrow, \phi_2\uparrow, \phi_2\downarrow$), `⏱ +1 T-State`, `🔄 +1 M-Cycle`, `⏭ +1 Instr`,
  - Continuous playback slider from **2 edges/sec (Ultra Slow-Mo)** up to **2 MHz Turbo**.
- **Interactive Hardware Pin & Contention Lab**: Toggle `READY` ($T_W$ wait states), `HOLD` (`HLDA` DMA bus floating), `INT` (interrupt injection), `RESET` (minimum 3-T-state hold), and multi-driver bus conflicts (`conflict_mask` $\rightarrow$ `X` propagation).

### Launching the Web UI Locally

```bash
# Start a local HTTP server from the repository root (port 8085)
make serve
# Or directly:
python3 -m http.server 8085 --bind 127.0.0.1
```

Then open **[http://127.0.0.1:8085/web/](http://127.0.0.1:8085/web/)** in your browser.

---

## Build, Unit Tests & Sanitizers

Requires a standard C99 compiler (`clang` or `gcc`) and `make`:

```bash
# Build static library (lib/lib8080.a), demo runner (bin/8080), and headless ROM runner (bin/diagnostic)
make all

# Run all native unit and clock-edge verification suites
make test

# Run all test suites under AddressSanitizer (ASan) and UndefinedBehaviorSanitizer (UBSan)
make sanitize
```

---

## Running Real ROMs in Headless Mode (`bin/diagnostic`)

`bin/diagnostic` constructs an authentic headless 8080A machine with:
- Boot ROM mapped at `0x0000..0x00FF` containing a cold-reset 8080 copy routine (`0x0020`) and a CP/M BDOS call trap (`0x0005: JMP 9F00h` $\rightarrow$ `OUT 0FEh; RET`),
- 40 KB TPA RAM mapped at `0x0100..0x9FFF` (uninitialized `X` at power-on),
- Payload ROM mapped at `0xA000..0xFFFF` holding the loaded `.COM` binary, which the simulated 8080 CPU copies into RAM byte-by-byte before jumping to `0x0100`.

```bash
# 1. Preliminary 8080 instruction test (9,263 instructions / 228,306 clock edges)
./bin/diagnostic roms/8080PRE.COM

# 2. Microcosm Associates 8080/8085 CPU Diagnostic v1.0 (12,950 instructions / 315,078 clock edges)
./bin/diagnostic roms/TST8080.COM

# 3. SuperSoft Diagnostics II v1.2 CPU Test (34,124,916 instructions / 1,026,300,138 clock edges)
./bin/diagnostic roms/CPUTEST.COM

# 4. 8080 Instruction Exerciser (optional 2nd argument sets max clock edges to step)
./bin/diagnostic roms/8080EXM.COM 5000000000
```

---

## Embedding `lib8080.a` (Headless C99 API)

Link against `lib/lib8080.a` and include `include/machine.h`:

```c
#include <stdio.h>
#include "machine.h"

int main(void)
{
    /* MVI A, 29h; ADI 13h; DAA; HLT */
    const uint8_t rom[] = { 0x3e, 0x29, 0xc6, 0x13, 0x27, 0x76 };
    struct machine_memory_region region = { 0x0000, sizeof(rom), MACHINE_ROM, 0 };
    struct machine_inputs inputs = { 0 };
    struct machine_snapshot snap;
    machine *m = NULL;

    if (machine_create(&m) != MACHINE_OK) return 1;
    if (machine_map_memory(m, &region) != MACHINE_OK) return 1;
    if (machine_load_rom(m, 0x0000, rom, sizeof(rom)) != MACHINE_OK) return 1;

    /* Hold RESET high for at least 3 T-states (16 edges = 4 T-states), then release */
    inputs.ready = 1;
    inputs.reset = 1;
    machine_set_inputs(m, &inputs);
    for (unsigned i = 0; i < 16; ++i) machine_step(m);

    inputs.reset = 0;
    machine_set_inputs(m, &inputs);

    /* Advance one clock edge per step and inspect full internal & bus state */
    for (unsigned i = 0; i < 1000; ++i) {
        if (machine_step(m) != MACHINE_OK) break;
        machine_observe(m, &snap);
        if (snap.halted) break;
    }

    printf("A=%02x (known=%02x) instructions=%llu edges=%llu time=%llu ns\n",
           snap.a.bits, snap.a.known,
           (unsigned long long)snap.instructions,
           (unsigned long long)snap.edges,
           (unsigned long long)snap.time_ns);

    machine_destroy(m);
    return 0;
}
```

### Host Device Stepping Protocol

To attach external hardware (UARTs, shift registers, interrupt controllers, DMA, or arcade video/sound ports):

1. **Observe**: Call `machine_observe(m, &snap)` after `machine_step(m)`. Inspect `snap.address_bus`, `snap.data_bus`, `snap.sync`, `snap.dbin`, `snap.wr_n`, `snap.status`, `snap.wait`, `snap.hlda`, `snap.inte`, and `snap.events[0..snap.event_count-1]`.
2. **Drive or Release**: When an external memory or I/O device is addressed during a read (`snap.dbin == 1`), set `inputs.devices[device_id - 1].value` and `drive_mask = 0xFF`. When the device releases the bus, set `drive_mask = 0x00` (high impedance `Z`).
3. **Control Pins**: Toggle `inputs.ready` (wait states), `inputs.hold` (DMA bus request), `inputs.interrupt` (maskable `INT` line), or `inputs.reset` between any two clock edges via `machine_set_inputs(m, &inputs)`.

For complete timing provenance and silicon evidence classification, see [docs/fidelity.md](docs/fidelity.md).
