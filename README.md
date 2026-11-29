# iPort80
```angular2html
  Copyright (C) 2024 devporter007
 
  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.
 
  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.
 
  You should have received a copy of the GNU General Public License
  along with this program.  If not, see https://www.gnu.org/licenses/
 
```
iPort80 is an Intel 8085 emulator that models the processor down to the machine cycle: every T-state comes from a real bus cycle (opcode fetch, memory/IO read/write, interrupt acknowledge, bus idle), so instruction timing, wait states, interrupt latency and HLT time all match the 8085 User Manual.

## Highlights
* **Full instruction set** — all 246 documented opcodes plus the 10 undocumented 8085 instructions (`DSUB`, `ARHL`, `RDEL`, `LDHI`, `LDSI`, `RSTV`, `SHLX`, `LHLX`, `JNK`, `JK`) and the undocumented `V`/`K` flags. All 256 opcodes decode.
* **Clock accurate** — 8085 (not 8080) timings, including the 6-T opcode fetches, conditional jumps skipping their high byte (7 T), and `Ccc`/`Rcc` taken/not-taken paths. Optional wait states, a per-cycle bus trace, and real-time throttling at any clock.
* **Complete interrupt system** — TRAP, RST 7.5 (edge latch), RST 6.5/5.5 (level), INTR with an `RST n` or `CALL` vector, `SIM`/`RIM` masks, the EI one-instruction delay, priorities, wake from `HLT`, and scheduled interrupts at exact T-states.
* **Serial & I/O** — SID/SOD pins, 256 input ports with value queues, a log of every `OUT`.
* **Usable** — command-line options, instruction trace, interactive debugger with breakpoints, a report of changed memory, Intel HEX loading, and clear load errors with line numbers.

## Important Information
* The first 16 KB (0000H–3FFFH) is ROM by default: the program cannot write there at run time (attempts are counted and reported). The **loader can**, so you can put interrupt handlers at their vectors (0024H, 002CH, 0034H, 003CH …). Change or disable this with `--rom SIZE` or a `ROM:` directive.
* Refer to the [Intel 8085 manual](Intel(R)%208085%20User%20Manual.pdf) for the architecture and instruction set.

## Build
```
cmake -S . -B build
cmake --build build
ctest --test-dir build        # unit tests + all example programs
```
Requires a C++17 compiler (GCC, Clang or MSVC). No other dependencies.

## Run
```
./build/8085 program.txt                 # run, print the report
./build/8085 -t program.txt              # with an instruction trace
./build/8085 --bus program.txt           # trace every machine cycle
./build/8085 -d program.txt              # interactive debugger
./build/8085 -o report.txt program.txt   # also save the report to a file
./build/8085 --help                      # all options
```
Running `./build/8085` with no arguments still prompts for the input file, as before.

## Input format
```
DATA: 4500          ; data sections — as many as you like
3F
D2

START: 4000         ; code; execution starts here
3A (LDA 4500H)      ; one byte per line, anything after it is a comment
00
45
76 (HLT)
```
* Addresses and bytes are hexadecimal (`0000`–`FFFF`, `00`–`FF`; a trailing `H` is fine).
* Sections may appear in any order. `;`, `#` and `//` start comments.
* Extra directives: `REG:` (preset registers), `PORT:` (input values), `IRQ:` (schedule interrupts), `SID:`, `DB:` (several bytes on one line), `BREAK:`, `ROM:`.
* Intel HEX files (`.hex` from an assembler) are detected automatically.

Full reference: [docs/INPUT.MD](docs/INPUT.MD).

## Example
```
START: 4001
26 (MVI H,40H)
40
2E (MVI L,10H)
10
36 (MVI M,12H)
12
76 (HLT)
```
```
$ ./build/8085 -q example.txt
=== iPort80 report ===
Program    : example.txt
Stopped    : HLT at 4007H

Registers  : A=00 B=00 C=00 D=00 E=00 H=40 L=10
Pairs      : BC=0000 DE=0000 HL=4010 SP=0000 PC=4008
Flags      : S=0 Z=0 AC=0 P=0 CY=0   (undocumented V=0 K=0)  PSW=0000
Interrupts : IE=0 masks M7.5=1 M6.5=1 M5.5=1  pending I7.5=0 I6.5=0 I5.5=0 TRAP=0 INTR=0  SID=0 SOD=0

Timing     : 29 T-states (0 in HLT), 8 machine cycles, 4 instructions
Elapsed    : 9.667 us @ 3.000 MHz CLK (6.000 MHz crystal)

Memory changed by program (1 byte):
  4010: 00 -> 12
```
More in [docs/EXAMPLES.md](docs/EXAMPLES.md) and the [examples/](examples) folder. The report format is described in [docs/OUTPUT.md](docs/OUTPUT.md).

## Documentation
* [FEATURES.md](docs/FEATURES.md) — instruction set, timing model, interrupts, flags and accuracy notes
* [INPUT.MD](docs/INPUT.MD) — input file format and directives
* [OUTPUT.md](docs/OUTPUT.md) — report, trace and debugger
* [EXAMPLES.md](docs/EXAMPLES.md) — walkthroughs
* [CONTRIBUTING.md](docs/CONTRIBUTING.md) — project layout and how to contribute
