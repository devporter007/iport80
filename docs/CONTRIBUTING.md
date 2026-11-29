# Contributing

## Layout
```
src/cpu8085.{hpp,cpp}   CPU core: registers, ALU, bus-cycle model, interrupts
src/machine.{hpp,cpp}   CPU + timeline of scheduled pin events (IRQ/SID), HLT fast-forward
src/loader.{hpp,cpp}    Text-format and Intel HEX loader, directives
src/disasm.{hpp,cpp}    Intel-syntax disassembler
src/main.cpp            Command line, trace, debugger, report
tests/testcases.cpp     Unit tests (no external framework)
examples/*.txt          Example programs. Each one also runs as a ctest.
```

## Building and testing
```
cmake -S . -B build && cmake --build build && ctest --test-dir build --output-on-failure
```
CI builds and tests on Linux (GCC, Clang), macOS (Clang) and Windows (MSVC).

## Guidelines
* **Timing is derived, not tabulated.** Never return a cycle count from an instruction. Make the bus calls the real chip makes (`busRead`, `busWrite`, `busIdle`, …), and the T-states follow. `timing_unconditional_all_opcodes` and `timing_conditional_both_paths` check the result against the manual's table, which is typed into the test independently.
* Every behaviour change needs a test. Cite the manual section or source for anything not obvious, especially undocumented behaviour.
* Keep the core (`iport80core`) free of I/O and CLI concerns. Use the `on…` callbacks to observe it.
* Code must stay warning-free with `-Wall -Wextra -Wpedantic` and portable C++17.
* New example programs go in `examples/` and must end in `HLT`.
