# Input file format

A program file is plain text, read top to bottom. Each non-blank line is either a **byte** or a **directive** (`KEYWORD: arguments`). Keywords are case-insensitive.

* Numbers are **hexadecimal**: addresses `0000`–`FFFF`, bytes `00`–`FF`. A trailing `H` or a leading `0x` is accepted.
* T-states (after `@`) are **decimal**.
* `;`, `#` and `//` start a comment. After a byte, anything following it on the line is also ignored, so `3E (MVI A,05H)` and `3E MVI A` both work.

## Placing bytes
| Directive | Meaning |
|---|---|
| `START: addr` | Following bytes go at `addr`, and execution starts there. Required (exactly one start address; the last one wins). |
| `DATA: addr` | Following bytes go at `addr`. Use it for data, subroutines, or interrupt handlers. `ORG:` is an alias. |
| `DB: b1 b2 ...` | Several bytes on one line, at the current position. |

Sections can appear in any order and as many times as you like:

```
DATA: 4500
3F
D2

START: 4000
3A (LDA 4500H)
00
45
76 (HLT)

DATA: 003C          ; RST 7.5 handler, inside the ROM area: the loader may write here
C9 (RET)
```

## Machine setup
| Directive | Example | Meaning |
|---|---|---|
| `REG:` | `REG: A=15 B=20 HL=4000 SP=FFFF` | Preset registers. Names: `A B C D E H L BC DE HL SP PC PSW F`. |
| `PORT:` | `PORT: 01 = 3F 40 41` | Values returned by successive `IN 01H`. The last one repeats. |
| `SID:` | `SID: 1` or `SID: 0 @ 2000` | Set the SID pin now, or at a T-state. |
| `ROM:` | `ROM: 2000` / `ROM: 0` | ROM size in bytes from 0000H (hex). `0` makes all memory writable. |
| `BREAK:` | `BREAK: 4010 4020` | Breakpoints. They stop the debugger (`-d`). Without it, a snapshot is printed and the run continues. |

## Interrupts
```
IRQ: <line> [OFF] [vector bytes] [@ T-state]
```
* `<line>` is `TRAP`, `RST7.5`, `RST6.5`, `RST5.5` or `INTR`.
* The event happens at the first instruction boundary at or after the T-state (default 0). While the CPU is halted, the clock fast-forwards to the next event.
* `INTR` takes the bytes the interrupting device places on the data bus. The default is `FF` (RST 7). Examples are `IRQ: INTR CF @ 800` (RST 1) and `IRQ: INTR CD 00 50 @ 800` (CALL 5000H).
* `OFF` lowers a level line (`IRQ: RST6.5 OFF @ 900`).

```
IRQ: RST7.5 @ 300
IRQ: RST5.5 @ 900
IRQ: TRAP   @ 2500
```
Remember that the program must `EI` and unmask with `SIM` (e.g. `MVI A,08H` / `SIM`) before RST 7.5/6.5/5.5 are accepted. RESET leaves them masked.

## Command-line equivalents
Every directive can also be given on the command line, which overrides the file:
```
8085 prog.txt --reg A=15 --port 01=3F --irq "RST7.5@500" --sid 1 --start 4100
8085 prog.txt -D "PORT: 02 = 01 02 03"
```

## Intel HEX
If the first non-blank character of the file is `:`, it is read as Intel HEX. Data records (00) are loaded and checksums are verified. The start address comes from a type 03/05 record if present, otherwise the lowest loaded address. Use the command-line options above to set registers, ports and interrupts for HEX programs.

## Rules and errors
* Bytes must come after a `DATA:`/`START:` line.
* Addresses wrap at FFFFH.
* Without a `HLT` the program runs until the T-state limit (`--max-t`, default 100,000,000) and exits with status 3.
* Errors name the file and line, e.g. `prog.txt:12: expected a hex byte (00-FF) or a directive, got 'XY'`.
