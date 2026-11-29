# Examples

Every file in [`examples/`](../examples) runs as part of `ctest`.

| File | Shows |
|---|---|
| `add_two_numbers.txt` | 8-bit addition with carry. Data in, result in memory. |
| `block_move.txt` | Loop with `INX`/`DCR`/`JNZ`, using `DB:` for compact data |
| `bcd_counter_delay.txt` | `DAA`, `OUT`, `CALL`/`RET` and a delay subroutine. The report's T-stamps show the 210 T loop period. |
| `interrupts.txt` | `SIM`/`EI`/`HLT` idle loop woken by scheduled RST 7.5, RST 5.5 and TRAP |
| `serial_sod.txt` | Bit-banging a byte out of SOD. The report lists each SOD transition with its T-state. |

## 1. Add two numbers
```
./build/8085 examples/add_two_numbers.txt
```
3FH + D2H = 111H. The report shows `4502: 00 -> 11` and `4503: 00 -> 01` (the carry).

## 2. Count T-states in a delay loop
```
START: 4000
0E (MVI C,FFH)
FF
0D (DCR C)        ; 4002
C2 (JNZ 4002H)
02
40
76 (HLT)
```
Expected: 7 + 254 × (4 + 10) + (4 + 7) + 5 = **3579 T**, or 1.193 ms at 3 MHz. The report gives exactly that. Try `--clock 5` for an 8085AH-2, or `--wait 1` to see the effect of slow memory.

## 3. Multiply with a pre-set register
README Example 1 sets `A` by hand. Now a directive does it:
```
REG: A=15
START: 4001
87 (ADD A)
76 (HLT)
```
Result: `A=2A`.

## 4. Reading input ports
```
PORT: 01 = 05 07
START: 4000
DB (IN 01H)
01
47 (MOV B,A)
DB (IN 01H)
01
80 (ADD B)
D3 (OUT 02H)
02
76 (HLT)
```
The report shows `OUT 02H <- 0CH`.

## 5. Interrupts
```
./build/8085 -t examples/interrupts.txt
```
The trace shows the CPU halting, waking at T=300 for `<RST7.5>`, jumping through the vector at 003CH, returning, and halting again. The report lists every interrupt with its T-state and how much time was spent in HLT.

To deliver INTR with a `CALL` instead of `RST`:
```
IRQ: INTR CD 00 50 @ 500     ; CALL 5000H, 18 T response
```

## 6. Debugging
```
./build/8085 -d examples/block_move.txt
(8085) b 4008
(8085) c
(8085) m 4600 10
(8085) s
```
