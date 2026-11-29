# Intel 8080A Fidelity and Evidence Report

This document records the source provenance, clock-edge timing justification, and remaining verification boundaries for the Intel 8080A C99 core (`lib8080.a`).

In accordance with the project specification, behavior is classified into four evidence tiers:

- **Intel-documented**: Directly specified in the *Intel 8080 Microcomputer Systems User's Manual (September 1975)*.
- **Clone-derived**: Supported by die-level reverse engineering of the KR580VM80A (`1801BM1/vm80a`), an Intel-compatible Soviet clone whose Verilog model adds a synchronous clock-enable wrapper (`pin_clk` gating `pin_f1`/`pin_f2`) for FPGA synthesis.
- **Inferred**: Necessary architectural or C-model ordering choice consistent with pin timing and internal state transitions, but not directly observable as an isolated silicon gate transition in Intel documentation.
- **Unresolved**: Physical Intel 8080A die behavior where published documentation and clone evidence do not prove exact sub-phase edge equivalence.

---

## 1. Pinned Reference Inventory

Local verification artifacts cached under `.cache/reference/`:

| Artifact | SHA-256 Digest | Role |
| --- | --- | --- |
| `intel-1975.pdf` | `d5982f96536b1dbecbeff409d2370970638716296dce7b318624d86221597a9e` | Primary architectural and pin-timing reference (*Intel 8080 Microcomputer Systems User's Manual*, Sept 1975, Order No. 98-153B). |
| `intel-1975.txt` | `4aa91fd2be2a9b4e2a84e0aefa68462aa8d701de52a653df91127beadac1fcea` | Extracted plain-text transcription of `intel-1975.pdf` (Chapter 2 state charts, status bit definitions, Chapter 4 instruction timings). |
| `intel-alt.pdf` | `2f93307fcdf635f781b013bf1c27804049173a8a3ab5fb2e6857fbf02761865a` | Secondary Intel MCS-80 manual scan for cross-checking legibility. |
| `vm80a.v` | `46e4e1def4768ddfa92b5585a0f90b9277ab55219db42213165af0b7dad807f` | `1801BM1/vm80a` original-interface RTL model (`org/rtl/vm80a.v`), CC-BY 3.0. Used as a supporting clone-derived structural reference, never as an unexamined Intel timing oracle. |
| `8080PRE.COM` | `18eb3c79cba42c0718f160be6a1853cb64cdce7aa47d65780189a57bdd98c4e0` | Preliminary 8080 instruction diagnostic binary (`9,258` instructions, `228,082` edges). |
| `TST8080.COM` | `9561c6fb6c99efe3de00eb77e4044fd102151058b39ac2d7bce10483838a08e7` | Microcosm Associates 8080/8085 CPU Diagnostic v1.0 (`12,944` instructions, `314,814` edges). |
| `CPUTEST.COM` | `e61a9a75348c774486c2207080ea4effbf6c2367fdace31b0731081a4144030b` | SuperSoft Associates Diagnostics II v1.2 CPU Test (`34,124,916` instructions, `1,026,300,138` edges). |

---

## 2. Clock Phase and Edge Timing Model

### 2.1 Two-Phase Non-Overlapping Clock (`include/config.h`, `src/clock.c`)
- **Evidence Tier**: **Intel-documented** (Intel 1975 Manual, Chapter 2 & Chapter 5 A.C. Characteristics, 2 MHz nominal 500 ns period).
- **Default Timing Constants**:
  - `MACHINE_PHI1_NS = 100u` ($\phi_1$ high pulse width; spec min 60 ns)
  - `MACHINE_GAP12_NS = 50u` ($\phi_1$ fall to $\phi_2$ rise delay; spec min 0 ns)
  - `MACHINE_PHI2_NS = 250u` ($\phi_2$ high pulse width; spec min 220 ns)
  - `MACHINE_GAP21_NS = 100u` ($\phi_2$ fall to $\phi_1$ rise delay; spec min 70 ns)
- **Stepping Contract**: Each call to `machine_step()` advances exactly one edge in repeating order: `MACHINE_PHI1_RISE` $\rightarrow$ `MACHINE_PHI1_FALL` $\rightarrow$ `MACHINE_PHI2_RISE` $\rightarrow$ `MACHINE_PHI2_FALL`. T-state counter (`tstates`) increments on `MACHINE_PHI2_FALL`.

---

## 3. Behavior-to-Source Evidence Inventory

| Subsystem / Behavior | Implementation Site | Evidence Tier | Source & Fidelity Notes |
| --- | --- | --- | --- |
| **Status Word Broadcasting (`SYNC`)** | `src/cpu.c` (`status()`, `cpu_edge()`) | **Intel-documented** | Intel 1975 Manual p. 2-5 ("Status Information Definition"). Driven on data bus during $T_1$ ($\phi_2$ rise) while `SYNC=1`: Fetch `0xA2`, Memory Read `0x82`, Memory Write `0x00`, Stack Read `0x86`, Stack Write `0x04`, Input `0x42`, Output `0x10`, Interrupt `0x23` (or `0x2B` when `HLTA` set), Halt `0x8A`. |
| **Multi-Byte Interrupt Status (`INTA` on M2/M3)** | `src/cpu.c:26, 323` | **Intel-documented** / **Inferred** | Intel 1975 Manual (8228 System Controller multi-byte `CALL` interrupt response). When an injected `CALL` fetches its 2nd and 3rd bytes, `M1` (`0x20`) is cleared from the status word (`0x03`) while `INTA` (`0x01`) and `WO_N` (`0x02`) remain asserted so the external interrupt controller can supply all 3 bytes without incrementing `PC`. |
| **Instruction Fetch & `DBIN` Timing** | `src/cpu.c:318-347` | **Intel-documented** | Address and status output on $T_1$ $\phi_2$ rise; `SYNC` drops and `DBIN` rises on $T_2$ $\phi_2$ rise (`PC` increments in $T_2$); incoming data bus sampled on $T_3$ $\phi_2$ rise and `DBIN` cleared. |
| **`!WR` (`wr_n`) Pulse & Memory Write Commit** | `src/cpu.c:313-320`, `src/machine.c:124-147` | **Intel-documented** / **Inferred** | Write data is driven on $T_2$ $\phi_2$ rise. On $T_3$ (or $T_W$) $\phi_1$ rise, target validity (`MACHINE_UNMAPPED` / `MACHINE_READ_ONLY`) is verified atomically before `wr_n` asserts low, and native RAM mutation commits on the following $\phi_1$ rise when `wr_n` returns high (`write_pending`). |
| **Undocumented Opcode Aliases** | `src/opcode.c:3-51` | **Clone-derived** (`vm80a.v:673-715`) | All 256 opcodes decode deterministically: `0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38` $\rightarrow$ `NOP` (4T); `0xCB` $\rightarrow$ `JMP` (10T); `0xD9` $\rightarrow$ `RET` (10T); `0xDD, 0xED, 0xFD` $\rightarrow$ `CALL` (17T). Confirmed against PLA product terms in `vm80a.v`. |
| **Delayed ALU Accumulator & Flag Commit** | `src/cpu.c:67-70, 330-332` | **Intel-documented** / **Clone-derived** | Register and memory ALU operations (`ADD`, `ADC`, `SUB`, `SBB`, `ANA`, `XRA`, `ORA`, `CMP`, rotates) compute in $T_4$ (or $M_2 T_3$ for memory/immediate) and latch into architectural `A` and `FLAGS` at $T_2$ $\phi_2$ rise of the *next* instruction fetch (`t2222`/`psw_wr` in `vm80a.v:871, 880`). `DAA`, `CMA`, `STC`, `CMC`, `INR`, `DCR` update in their execution cycle. |
| **Auxiliary Carry (`AC`) on `ANA`/`ANI`** | `src/alu.c:76-79` | **Intel-documented** / **Clone-derived** | Logical AND sets `AC` to the bitwise OR of bit 3 of both operands (`((a >> 3) | (b >> 3)) & 1`), matching `vm80a.v:923` (`id_ana & (x[3] \| r[3])`) and verified by `TST8080.COM` / `CPUTEST.COM`. |
| **`DAA` (Decimal Adjust Accumulator)** | `src/alu.c:27-50` | **Intel-documented** / **Inferred** | Evaluates low/high nibble BCD corrections (`+0x06`, `+0x60`) and carry/half-carry propagation across all concrete interpretations consistent with the known-bit mask (`value_merge`). |
| **`DAD` Internal Cycles (`MACHINE_INTERNAL`)** | `src/cpu.c:169-171, 333-373` | **Clone-derived** / **Inferred** | `DAD` executes two 3-T-state cycles after the 4-T-state fetch (10T total): in each cycle, $T_1$ transfers the source pair byte onto `internal_bus`/`temp`/`alu_right`, $T_2$ latches `L`/`H` into `alu_left`/`internal_bus`, and $T_3$ performs `ADD` (cycle 1) or `ADC` (cycle 2) updating only `FLAG_C`. In `vm80a.v:317, 327`, `ready_int = (m4 \| m5) & id_dad` suppresses `SYNC` and bypasses external `READY`. Our model represents these two cycles as `MACHINE_INTERNAL` with external buses undriven (`Z`). |
| **`HALT` ($T_{WH}$) Bus Floating** | `src/cpu.c:273-276, 362` | **Intel-documented** / **Clone-derived** | Intel 1975 Manual Figure 2-11 & `vm80a.v:254, 451`. During the `MACHINE_HALT` cycle following `HLT`, $T_1$ broadcasts status `0x8A` (`MEMR \| HLTA \| WO_N`) with `PC+1` on the address bus, $T_2$ drops `SYNC` without incrementing `PC`, and upon entering $T_{WH}$ ($T_3$ $\phi_2$ rise and `halted` state) both address and data buses float to high impedance (`Z`, `drive_mask = 0`). |
| **`READY` and `WAIT` State ($T_W$) Insertion** | `src/cpu.c:312, 376-379` | **Intel-documented** | `READY` is sampled on $T_2$ (and $T_W$) $\phi_2$ fall. If `READY=0` during a non-internal cycle, the processor enters $T_W$ (`t = 0`), asserts `wait = 1` on the following $\phi_1$ rise, and holds bus signals until `READY=1` on a subsequent $\phi_2$ fall. |
| **`HOLD` and `HLDA` Bus Tri-State** | `src/cpu.c:295-302, 314, 373, 376, 382` | **Intel-documented** / **Clone-derived** | `HOLD` is sampled on $T_2$/$T_W$ $\phi_2$ fall when `READY=1`. For read/internal cycles, `HLDA` asserts on $T_3$ $\phi_1$ rise; for write cycles, `HLDA` asserts on the $\phi_1$ rise following $T_3$ ($T_4$ or next $T_1$). Address and data buses release to high impedance (`Z`, `drive_mask = 0`) on the $\phi_2$ rise after `HLDA` asserts, and execution freezes at the cycle boundary until `HOLD` drops. |
| **`RESET` Synchronization & Minimum 3-T-State Hold** | `src/cpu.c:43-52, 282-298` | **Intel-documented** | Intel 1975 Manual p. 2-13 & Figure 2-13. `RESET` is latched on $\phi_1$ rise and counted across $\phi_2$ rises; it must remain asserted for at least 3 complete clock periods (`reset_count >= 3`) to trigger `apply_reset()`, clearing `PC = 0x0000`, `INTE = 0`, `HLDA = 0`, `halted = 0`, and control outputs while preserving general-purpose registers, `SP`, `FLAGS`, and RAM. |
| **`EI` One-Instruction Holdoff & `INT` Acceptance** | `src/cpu.c:178-179, 271-274` | **Intel-documented** | `EI` sets `inte = 1` with `ei_delay = 2`, preventing interrupt recognition until after the instruction immediately following `EI` completes. `DI` clears `inte = 0` and `ei_delay = 0` immediately. |
| **3-State Logic (`X`/`Z`) & Self-Identical ALU Ops** | `src/logic.c`, `src/bus.c`, `src/cpu.c:126-132` | **Inferred** (Simulation Contract) | Unknown bits (`known = 0`) propagate through boolean, arithmetic, and bus-contention operations (`X & 0 = 0`, `X \| 1 = 1`). When `XRA A`, `SUB A`, or `CMP A` executes on an accumulator containing unknown bits (`X`), both ALU inputs originate from the same physical register latch; `src/cpu.c` resolves the algebraic identity (`A ^ A = 0`, `A - A = 0`) while preserving `A` for `CMP A`. |
| **Indeterminate Control Flow & Atomic Rollback** | `src/cpu.c:57, 236, 321`, `src/machine.c:103-152` | **Inferred** (Simulation Contract) | An unknown opcode bit during fetch, unknown address bit on an external bus cycle, or unknown condition flag bit on a conditional branch (`Jcond`, `Ccond`, `Rcond`) returns `MACHINE_INDETERMINATE` and aborts the edge transaction before any state or memory mutation is committed. |

---

## 4. Disclosed Simplifications and Unresolved Silicon Questions

1. **External Address Bus During `DAD` Internal Cycles (`MACHINE_INTERNAL`)**:
   - Both the Intel 1975 manual and `vm80a.v` confirm that `DAD` suppresses `SYNC`, `DBIN`, and `!WR` during its two 16-bit addition cycles (`M2` and `M3`) and ignores external `READY`.
   - In `vm80a.v:254, 353`, the address output buffer enable (`abufena`) remains asserted unless `HLDA` or `HALT` is active, holding the last latched address on `pin_a`. In this simulator, `MACHINE_INTERNAL` leaves `address_drive = 0` (`Z`) so host bus observers clearly distinguish internal microcycles from external memory transactions. This is an explicit model choice and must not be cited as proof that physical Intel 8080A address pads float during `DAD`.
2. **Exact Sub-Phase Gate Settling vs. Discrete Clock Edges**:
   - Physical NMOS dynamic logic settles continuously across $\phi_1$ and $\phi_2$ high intervals. The simulator discretizes transitions onto the four clock edges (`PHI1_RISE`, `PHI1_FALL`, `PHI2_RISE`, `PHI2_FALL`).
3. **Write Target Validation Point ($T_3$ $\phi_2$ Rise vs. $T_3$ $\phi_1$ Rise)**:
   - `wr_n` drops on $T_3$ $\phi_1$ rise (`src/cpu.c:315`), while `machine_step()` validates `target()` (`MACHINE_UNMAPPED` / `MACHINE_READ_ONLY`) on $T_3$ $\phi_2$ rise (`src/machine.c:135-138`) and commits native RAM bytes on the following $\phi_1$ rise (`src/machine.c:124-129`). This allows a host stepping loop to observe `wr_n == 0` with valid data before commit.
4. **Power-On Reset Minimum Duration**:
   - Intel specifies holding `RESET` high for at least three full clock periods ($\ge 12$ edges) after power-on. `cpu_edge()` enforces explicit `RESET` assertion and release before instruction fetching starts (`started` state machine), while allowing tests and hosts to step 16 edges (4 T-states) during reset initialization.
