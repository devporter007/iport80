# Features

## Instruction set
All 256 opcodes are decoded.

| Group | Instructions |
|---|---|
| Data transfer | `MOV` `MVI` `LXI` `LDA` `STA` `LHLD` `SHLD` `LDAX` `STAX` `XCHG` |
| Arithmetic | `ADD` `ADC` `ADI` `ACI` `SUB` `SBB` `SUI` `SBI` `INR` `DCR` `INX` `DCX` `DAD` `DAA` |
| Logical | `ANA` `ANI` `XRA` `XRI` `ORA` `ORI` `CMP` `CPI` `RLC` `RRC` `RAL` `RAR` `CMA` `CMC` `STC` |
| Branch | `JMP` `Jcc` `CALL` `Ccc` `RET` `Rcc` `RST 0-7` `PCHL` |
| Stack / I/O / control | `PUSH` `POP` (incl. `PSW`) `XTHL` `SPHL` `IN` `OUT` `EI` `DI` `HLT` `NOP` `RIM` `SIM` |
| Undocumented 8085 | `DSUB` (08) `ARHL` (10) `RDEL` (18) `LDHI d8` (28) `LDSI d8` (38) `RSTV` (CB) `SHLX` (D9) `JNK a16` (DD) `LHLX` (ED) `JK a16` (FD) |

`--no-undocumented` turns the ten undocumented opcodes into errors, for checking that a program sticks to the documented set.

## Timing model
The CPU is modelled at the machine-cycle level. Each instruction costs exactly the machine cycles it performs:

| Cycle | Name | T-states |
|---|---|---|
| OF | Opcode fetch (M1) | 4, or 6 for `INX` `DCX` `PUSH` `RST` `CALL` `Ccc` `Rcc` `PCHL` `SPHL` `RSTV` |
| MR / MW | Memory read / write | 3 |
| IOR / IOW | I/O read / write | 3 |
| INA | Interrupt acknowledge (INTR) | 6 for the opcode, 3 per extra byte |
| BI | Bus idle (internal work: `DAD`, `DSUB`, `ARHL`, `RDEL`, `LDHI`, `LDSI`, TRAP/RST x.5 response) | 3 (6 for the interrupt M1) |
| HLT | Halt state | 1 when entering, then one per clock until an interrupt |

These are the 8085 timings, which differ from the 8080. Some examples: `INR r` = 4, `INX` = 6, `PUSH` = 12, `CALL` = 18, `Ccc` = 9/18, `Rcc` = 6/12, `Jcc` = 7/10, `XTHL` = 16, `HLT` = 5. The test suite checks every opcode, and both paths of every conditional, against the manual's table.

* **Wait states**: `--wait N` adds N T-states to every cycle that samples READY (OF, MR, MW, IOR, IOW, INA). BI and halt cycles do not sample READY.
* **Clock**: `--clock MHZ` sets CLK OUT for converting T-states to time. The default is 3 MHz (8085A from a 6 MHz crystal). `--realtime` throttles execution to that clock.
* **Bus trace**: `--bus` prints every machine cycle with its address, data, length and starting T-state. During I/O cycles the port number appears on both address halves, as on the real chip.

## Interrupts
| Input | Vector | Trigger | Maskable |
|---|---|---|---|
| TRAP | 0024H | edge (latched) | no — even works after `DI` |
| RST 7.5 | 003CH | rising edge, latched | `SIM` M7.5 + EI |
| RST 6.5 | 0034H | level | `SIM` M6.5 + EI |
| RST 5.5 | 002CH | level | `SIM` M5.5 + EI |
| INTR | from data bus | level | EI |

* Priority: TRAP > 7.5 > 6.5 > 5.5 > INTR. Interrupts are sampled at instruction boundaries.
* `EI` takes effect after the *following* instruction, so `EI; RET` and `EI; HLT` work as on hardware.
* Accepting any interrupt clears INTE. The vectored response takes 12 T (a 6-T M1 with PC frozen, then two pushes).
* INTR runs the instruction placed on the bus during INTA, normally `RST n` (12 T) or `CALL addr` (18 T). The default is `RST 7` (FFH).
* RST 7.5 latches even while it is masked or interrupts are disabled. `RIM` shows it as pending. `SIM` with bit 4 set clears it.
* `RIM`: bits 0–2 masks, bit 3 IE, bits 4–6 pending 7.5/6.5/5.5, bit 7 SID. The first `RIM` after a TRAP returns the IE state from *before* the TRAP.
* RESET sets all three masks, clears INTE and the 7.5 latch.
* A halted CPU wakes on any deliverable interrupt. The time spent in HLT is counted and reported.
* Level inputs (6.5, 5.5, INTR) that come from `IRQ:` are dropped automatically when the CPU acknowledges them, as if the device withdrew its request. Use `IRQ: RST6.5 OFF @ T` to drop a line explicitly.

## Flags
`PSW` layout (low byte): `S Z K AC 0 P V CY`.

* `S`, `Z`, `P`, `CY`, `AC` behave as documented. `ANA`/`ANI` always set AC, and `ORA`/`XRA` clear it.
* Subtraction (`SUB`, `SBB`, `CMP`, `DCR` …) is computed as on silicon, as `A + ~operand + 1`. CY is the borrow. AC is the carry out of bit 3 of that addition, so `DCR` sets AC unless the low nibble was 0.
* **V** (bit 1, undocumented) is signed overflow from 8-bit add, subtract and compare, `INR`/`DCR`, `DSUB` and `RDEL`.
* **K** (bit 5, also called X5/UI, undocumented) is `V xor S` after 8-bit arithmetic, which makes it a signed less-than after `CMP`. After `INX` it is set when the result wraps to 0000H, and after `DCX` when it wraps to FFFFH. `JK`/`JNK` test it.
* Bit 3 always reads 0.

> Accuracy notes: silicon has been studied less for the undocumented flags than for the documented behaviour. iPort80 follows the commonly published descriptions: S/P from the high byte for `DSUB`, and V/K cleared by logical ops. Programs that use only documented instructions and flags are unaffected.

## Memory and I/O
* 64 KB address space. ROM at 0000H up to a configurable size (default 4000H). Run-time writes there are ignored and counted. The loader and the debugger's `poke` can write anywhere.
* 256 input and 256 output ports. Each input port has a FIFO (`PORT: 01 = 05 0A 0F`). Successive `IN`s take values from it, and the last value then stays latched. Every `OUT` is logged with its T-state.
* SID is an input pin (`SID:` directive or debugger). SOD changes caused by `SIM` are logged with their T-state.

## Loader
* iPort80 text format with `DATA:`/`START:` sections and directives. See [INPUT.MD](INPUT.MD).
* Intel HEX, detected automatically (record types 00, 01, 03, 05; checksums are verified).

## Tooling
* Report: registers, flags, interrupt state, timing, interrupts serviced, port output, SOD changes, changed memory and optional hex dumps. Use `-o FILE` to save it.
* Instruction trace (`-t`, `--trace-file`) and bus trace (`--bus`).
* Interactive debugger (`-d`) with step, continue, breakpoints, memory dump, disassembly, register and memory editing, and interrupt injection. See [OUTPUT.md](OUTPUT.md).
* Disassembler in Intel syntax.
