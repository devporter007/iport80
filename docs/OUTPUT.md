# Output

## Report
At the end of every run the emulator prints a report. `-o FILE` also writes it to a file.

```
=== iPort80 report ===
Program    : examples/interrupts.txt
Stopped    : HLT at 0024H

Registers  : A=08 B=02 C=01 D=00 E=00 H=00 L=00
Pairs      : BC=0201 DE=0000 HL=0000 SP=4FFE PC=0025
Flags      : S=0 Z=0 AC=0 P=0 CY=0   (undocumented V=0 K=0)  PSW=0800
Interrupts : IE=0 masks M7.5=0 M6.5=0 M5.5=0  pending I7.5=0 I6.5=0 I5.5=0 TRAP=0 INTR=0  SID=0 SOD=0

Timing     : 2517 T-states (2305 in HLT), 57 machine cycles, 24 instructions, 4 interrupts
Elapsed    : 839.000 us @ 3.000 MHz CLK (6.000 MHz crystal)

Interrupts serviced (4):
  T=      300  RST7.5  -> 003CH
  ...
Port output (n OUT):              (only if the program used OUT)
SOD transitions (n):              (only if SOD changed)
Memory changed by program (2 bytes):
  4FFE: 00 -> 08
  4FFF: 00 -> 40
```
* **Stopped** gives the reason the run ended: `HLT at …`, the T-state limit, an error, or the user quitting the debugger.
* **PSW** is the 16-bit value `PUSH PSW` would store (A, then the flags byte).
* **Memory changed** compares memory after loading with memory at the end, so stack writes show up too. Use `--no-mem-diff` to hide it, and `--dump ADDR[:LEN]` to add hex dumps.
* A warning is shown if the program tried to write into ROM.

Exit status: `0` halted normally, `1` load or emulation error, `2` bad command line, `3` T-state limit reached.

## Instruction trace (`-t`, `--trace-file FILE`)
```
        T  ADDR  BYTES     INSTRUCTION        A  B  C  D  E  H  L  SP   FLAGS     +T
        0  4000  31 00 50  LXI SP,5000H       00 00 00 00 00 00 00 5000 -------   10
       25  4007  76        HLT                08 00 00 00 00 00 00 5000 -------    5
       30  4008            (halted)           08 00 00 00 00 00 00 5000 -------  270
      300  ----            <RST7.5>           08 00 00 00 00 00 00 4FFE -------   12
```
`T` is the T-state when the instruction started, and `+T` is how long it took. The registers are shown *after* the instruction. `FLAGS` lists `S Z K A(C) P V C(Y)`, with `-` for a clear flag.

## Bus trace (`--bus`)
This prints every machine cycle under its instruction:
```
       52  400E  32 02 45  STA 4502H          11 3F 01 00 00 00 00 0000 ------C   13
           OF  400E  32  4T  @52
           MR  400F  02  3T  @56
           MR  4010  45  3T  @59
           MW  4502  11  3T  @62
```

## Debugger (`-d`)
```
iPort80 debugger - 'h' for help
4000  LXI H,4600H      T=0
(8085) b 4008
(8085) c
Breakpoint at 4008H
(8085) s 2
```
| Command | Action |
|---|---|
| `s [N]` / Enter | Step N instructions (Enter repeats the last command) |
| `c` | Continue to a breakpoint or HLT |
| `b ADDR`, `bl` | Toggle a breakpoint, list breakpoints |
| `r` | Registers, flags, interrupt masks and pending lines |
| `m ADDR [LEN]` | Hex dump |
| `u [ADDR] [N]` | Disassemble |
| `set A=FF HL=4000` | Change registers |
| `poke ADDR BB ..` | Write memory (ignores ROM protection) |
| `irq LINE [BB ..]` | Raise TRAP / RST7.5 / RST6.5 / RST5.5 / INTR now |
| `port PP=VV ..` | Queue input values |
| `sid 0\|1` | Set SID |
| `t` | Toggle tracing while continuing |
| `q` | Quit and print the report |
