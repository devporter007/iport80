/*
 * iPort80 - Intel 8085 Microprocessor Emulator
 * Copyright (C) 2024 devporter007
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "cpu8085.hpp"
#include "disasm.hpp"
#include "loader.hpp"
#include "machine.hpp"

using namespace i8085;

namespace {

const char* const kVersion = "iPort80 1.0.0";

enum ExitCode { kOk = 0, kError = 1, kUsage = 2, kLimit = 3 };

struct Options {
    std::string input;
    std::string outputFile;
    bool trace = false;
    std::string traceFile;
    bool busTrace = false;
    bool debug = false;
    std::vector<uint16_t> breakpoints;
    double clockMHz = 3.0;
    bool realtime = false;
    unsigned waitStates = 0;
    bool romSizeSet = false;
    uint32_t romSize = 0x4000;
    bool undocumented = true;
    uint64_t maxTStates = 100000000ULL;
    std::vector<std::pair<uint16_t, uint32_t>> dumps;
    bool memDiff = true;
    bool quiet = false;
    std::vector<std::string> directives;
};

void printUsage(std::ostream& os) {
    os << kVersion << " - Intel 8085 emulator\n\n"
          "Usage: 8085 [options] [program-file]\n\n"
          "If no program file is given you will be prompted for one.\n"
          "Program files use the iPort80 text format (see docs/INPUT.MD) or Intel HEX.\n\n"
          "Output\n"
          "  -o, --output FILE       also write the final report to FILE\n"
          "  -t, --trace             print an instruction trace\n"
          "      --trace-file FILE   write the instruction trace to FILE (implies --trace)\n"
          "      --bus               include every machine cycle (OF/MR/MW/IOR/IOW/INA/BI) in the trace\n"
          "      --dump ADDR[:LEN]   hex-dump memory in the report (LEN hex, default 40H); repeatable\n"
          "      --no-mem-diff       do not list memory locations changed by the program\n"
          "  -q, --quiet             report only (no banner)\n\n"
          "Debugging\n"
          "  -d, --debug             interactive debugger (type 'h' at the prompt for help)\n"
          "  -b, --break ADDR        breakpoint; repeatable (without --debug, a register snapshot is printed)\n\n"
          "Timing\n"
          "      --clock MHZ         CPU clock (CLK OUT) in MHz used for elapsed time, default 3.0\n"
          "      --realtime          throttle execution to the configured clock\n"
          "      --wait N            insert N wait states into every READY-sampled machine cycle\n"
          "      --max-t N           stop after N T-states (default 100000000, 0 = unlimited)\n\n"
          "Machine\n"
          "      --rom SIZE          size of the write-protected ROM at 0000H in hex (default 4000, 0 = none)\n"
          "      --no-undocumented   treat the 10 undocumented 8085 opcodes as illegal\n"
          "      --start ADDR        override the start address\n"
          "      --reg NAME=VAL      preset a register (A..L, BC, DE, HL, SP, PC, PSW, F); repeatable\n"
          "      --port PP=VV[,VV]   queue input values for port PP; repeatable\n"
          "      --irq SPEC          schedule an interrupt, e.g. 'RST7.5@500' or 'INTR CF@1200'\n"
          "      --sid 0|1[@T]       set (or schedule) the SID input pin\n"
          "  -D  \"KEY: args\"         any input-file directive, e.g. -D \"PORT: 01 = 3F\"\n\n"
          "  -h, --help              this help\n"
          "  -v, --version           print version\n\n"
          "Exit status: 0 = halted normally, 1 = load/emulation error, 2 = bad usage, 3 = T-state limit reached.\n";
}

bool parseArgs(int argc, char** argv, Options& o, std::string& err) {
    static const std::set<std::string> valued = {"-o", "--output", "--trace-file", "-b", "--break", "--rom",
                                                 "--dump", "--clock", "--wait", "--max-t", "--start", "--reg",
                                                 "--port", "--irq", "--sid", "-D"};
    // Normalise "--opt=value" into "--opt" "value".
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        size_t eq = a.find('=');
        if (a.rfind("--", 0) == 0 && eq != std::string::npos && valued.count(a.substr(0, eq))) {
            args.push_back(a.substr(0, eq));
            args.push_back(a.substr(eq + 1));
        } else {
            args.push_back(a);
        }
    }

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        std::string v;
        if (valued.count(a)) {
            if (i + 1 >= args.size()) {
                err = "option " + a + " needs an argument";
                return false;
            }
            v = args[++i];
        }

        if (a == "-h" || a == "--help") { printUsage(std::cout); std::exit(kOk); }
        else if (a == "-v" || a == "--version") { std::cout << kVersion << "\n"; std::exit(kOk); }
        else if (a == "-o" || a == "--output") o.outputFile = v;
        else if (a == "-t" || a == "--trace") o.trace = true;
        else if (a == "--trace-file") { o.traceFile = v; o.trace = true; }
        else if (a == "--bus") { o.busTrace = true; o.trace = true; }
        else if (a == "-d" || a == "--debug") o.debug = true;
        else if (a == "-q" || a == "--quiet") o.quiet = true;
        else if (a == "--realtime") o.realtime = true;
        else if (a == "--no-undocumented") o.undocumented = false;
        else if (a == "--no-mem-diff") o.memDiff = false;
        else if (a == "-b" || a == "--break") {
            uint32_t addr;
            if (!parseHexValue(v, 0xFFFF, addr)) { err = "bad breakpoint address '" + v + "'"; return false; }
            o.breakpoints.push_back(static_cast<uint16_t>(addr));
        } else if (a == "--rom") {
            if (!parseHexValue(v, 0x10000, o.romSize)) { err = "bad ROM size '" + v + "'"; return false; }
            o.romSizeSet = true;
        } else if (a == "--dump") {
            size_t colon = v.find(':');
            uint32_t addr, len = 0x40;
            if (!parseHexValue(v.substr(0, colon), 0xFFFF, addr) ||
                (colon != std::string::npos && !parseHexValue(v.substr(colon + 1), 0x10000, len))) {
                err = "bad --dump spec '" + v + "' (expected ADDR[:LEN] in hex)";
                return false;
            }
            o.dumps.emplace_back(static_cast<uint16_t>(addr), len);
        } else if (a == "--clock") {
            char* endp = nullptr;
            o.clockMHz = std::strtod(v.c_str(), &endp);
            if (endp == v.c_str() || *endp != '\0' || !(o.clockMHz > 0)) { err = "bad clock '" + v + "' (MHz > 0)"; return false; }
        } else if (a == "--wait" || a == "--max-t") {
            char* endp = nullptr;
            unsigned long long n = std::strtoull(v.c_str(), &endp, 10);
            if (v.empty() || *endp != '\0' || v[0] == '-') { err = "bad number '" + v + "' for " + a; return false; }
            if (a == "--wait") {
                if (n > 1000) { err = "--wait is limited to 1000"; return false; }
                o.waitStates = static_cast<unsigned>(n);
            } else {
                o.maxTStates = n;
            }
        } else if (a == "--start") o.directives.push_back("START: " + v);
        else if (a == "--reg") o.directives.push_back("REG: " + v);
        else if (a == "--port") o.directives.push_back("PORT: " + v);
        else if (a == "--irq") o.directives.push_back("IRQ: " + v);
        else if (a == "--sid") o.directives.push_back("SID: " + v);
        else if (a == "-D") o.directives.push_back(v);
        else if (!a.empty() && a[0] == '-') { err = "unknown option " + a; return false; }
        else if (!o.input.empty()) { err = "more than one program file given"; return false; }
        else o.input = a;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Formatting helpers
// ---------------------------------------------------------------------------
std::string flagString(const Flags& f) {
    std::string s;
    s += f.s ? 'S' : '-';
    s += f.z ? 'Z' : '-';
    s += f.k ? 'K' : '-';
    s += f.ac ? 'A' : '-';
    s += f.p ? 'P' : '-';
    s += f.v ? 'V' : '-';
    s += f.cy ? 'C' : '-';
    return s;
}

std::string regLine(const CPU& c) {
    std::ostringstream os;
    os << "A=" << hexByte(c.a) << " B=" << hexByte(c.b) << " C=" << hexByte(c.c) << " D=" << hexByte(c.d)
       << " E=" << hexByte(c.e) << " H=" << hexByte(c.h) << " L=" << hexByte(c.l) << " SP=" << hexWord(c.sp)
       << " PC=" << hexWord(c.pc) << " F=" << flagString(c.f);
    return os.str();
}

std::string formatMicros(uint64_t t, double mhz) {
    double us = static_cast<double>(t) / mhz;
    std::ostringstream os;
    os << std::fixed;
    if (us >= 1e6) os << std::setprecision(6) << us / 1e6 << " s";
    else if (us >= 1e3) os << std::setprecision(3) << us / 1e3 << " ms";
    else os << std::setprecision(3) << us << " us";
    return os.str();
}

void hexDump(std::ostream& os, const Memory& mem, uint16_t start, uint32_t len) {
    uint32_t addr = start & 0xFFF0U;
    uint32_t end = static_cast<uint32_t>(start) + len;
    if (end > 0x10000) end = 0x10000;
    for (; addr < end; addr += 16) {
        os << "  " << hexWord(static_cast<uint16_t>(addr)) << ": ";
        std::string ascii;
        for (uint32_t i = 0; i < 16; ++i) {
            uint32_t a = addr + i;
            if (a < start || a >= end) {
                os << (i == 7 ? "    " : "   ");
                ascii += ' ';
                continue;
            }
            uint8_t v = mem.read(static_cast<uint16_t>(a));
            os << hexByte(v) << (i == 7 ? "  " : " ");
            ascii += (v >= 0x20 && v < 0x7F) ? static_cast<char>(v) : '.';
        }
        os << " |" << ascii << "|\n";
    }
}

// ---------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------
struct OutRecord {
    uint64_t t;
    uint8_t port;
    uint8_t value;
};
struct SodRecord {
    uint64_t t;
    bool level;
};
struct IrqRecord {
    uint64_t t;
    Line line;
    uint16_t vector;
};

class Session {
public:
    Session(const Options& o, Machine& m) : opt(o), machine(m), cpu(m.cpu) {}

    const Options& opt;
    Machine& machine;
    CPU& cpu;

    std::ostream* trace = nullptr;
    std::array<uint8_t, 65536> before{};
    std::vector<OutRecord> outs;
    std::vector<SodRecord> sods;
    std::vector<IrqRecord> irqs;
    std::vector<BusCycle> pendingCycles;
    std::set<uint16_t> breakpoints;
    bool traceOn = false;
    std::string stopReason;
    int exitCode = kOk;

    void installHooks() {
        cpu.onOut = [this](uint8_t port, uint8_t value, uint64_t t) { outs.push_back({t, port, value}); };
        cpu.onSod = [this](bool level, uint64_t t) { sods.push_back({t, level}); };
        cpu.onInterrupt = [this](Line line, uint16_t vec, uint64_t t) { irqs.push_back({t, line, vec}); };
        cpu.onBusCycle = [this](const BusCycle& c) {
            if (traceOn && opt.busTrace) pendingCycles.push_back(c);
        };
    }

    void traceHeader() {
        if (!trace) return;
        *trace << "        T  ADDR  BYTES     INSTRUCTION        A  B  C  D  E  H  L  SP   FLAGS     +T\n";
    }

    void traceStep(const CPU::StepResult& r, uint64_t tBefore, const std::array<uint8_t, 3>& bytes) {
        if (!trace || !traceOn) return;
        std::ostream& os = *trace;
        os << std::setw(9) << tBefore << "  ";
        if (r.kind == CPU::StepKind::Instruction) {
            unsigned len = CPU::instructionLength(r.opcode);
            std::string bs;
            for (unsigned i = 0; i < len; ++i) bs += hexByte(bytes[i]) + " ";
            os << hexWord(r.pc) << "  " << std::left << std::setw(10) << bs << std::setw(18)
               << disassemble(bytes[0], bytes[1], bytes[2]) << std::right;
        } else if (r.kind == CPU::StepKind::Interrupt) {
            std::string what = std::string("<") + lineName(r.line) + ">";
            if (r.line == Line::INTR) what += " " + disassemble(r.opcode, 0, 0).substr(0, 5);
            os << "----  " << std::left << std::setw(10) << "" << std::setw(18) << what << std::right;
        } else {
            os << hexWord(r.pc) << "  " << std::left << std::setw(10) << "" << std::setw(18) << "(halted)"
               << std::right;
        }
        os << " " << hexByte(cpu.a) << " " << hexByte(cpu.b) << " " << hexByte(cpu.c) << " " << hexByte(cpu.d) << " "
           << hexByte(cpu.e) << " " << hexByte(cpu.h) << " " << hexByte(cpu.l) << " " << hexWord(cpu.sp) << " "
           << flagString(cpu.f) << " " << std::setw(4) << (cpu.tStates - tBefore) << "\n";
        for (const auto& c : pendingCycles) {
            os << "           " << std::left << std::setw(4) << cycleName(c.type) << std::right << hexWord(c.address)
               << "  " << (c.type == Cycle::BusIdle || c.type == Cycle::Halt ? std::string("--") : hexByte(c.data))
               << "  " << c.tStates << "T  @" << c.startT << "\n";
        }
        pendingCycles.clear();
    }

    // Returns false when execution should stop.
    bool runOne() {
        if (opt.maxTStates != 0 && cpu.tStates >= opt.maxTStates) {
            stopReason = "T-state limit (" + std::to_string(opt.maxTStates) + ") reached at PC=" + hexWord(cpu.pc) + "H";
            exitCode = kLimit;
            return false;
        }
        uint64_t t0 = cpu.tStates;
        std::array<uint8_t, 3> bytes = {cpu.memory.read(cpu.pc), cpu.memory.read(static_cast<uint16_t>(cpu.pc + 1)),
                                        cpu.memory.read(static_cast<uint16_t>(cpu.pc + 2))};
        CPU::StepResult r;
        pendingCycles.clear();
        if (!machine.step(&r)) {
            stopReason = "HLT at " + hexWord(static_cast<uint16_t>(cpu.pc - 1)) + "H";
            return false;
        }
        traceStep(r, t0, bytes);
        throttle();
        return true;
    }

    std::chrono::steady_clock::time_point wallStart = std::chrono::steady_clock::now();
    uint64_t lastSync = 0;

    void throttle() {
        if (!opt.realtime || cpu.tStates - lastSync < 2000) return;
        lastSync = cpu.tStates;
        auto target = wallStart + std::chrono::nanoseconds(
                                      static_cast<int64_t>(static_cast<double>(cpu.tStates) * 1000.0 / opt.clockMHz));
        auto now = std::chrono::steady_clock::now();
        if (target > now) std::this_thread::sleep_until(target);
    }

    bool atBreakpoint() const { return !cpu.halted && breakpoints.count(cpu.pc) != 0; }

    // Free-running execution until halt, limit or breakpoint.
    // Returns true if stopped on a breakpoint.
    bool runUntilBreak(bool skipFirstBreak) {
        bool first = true;
        while (true) {
            if (!(first && skipFirstBreak) && atBreakpoint()) return true;
            first = false;
            if (!runOne()) return false;
        }
    }

    void debugger();
    std::string report() const;
};

void printDebugHelp() {
    std::cout << "Commands:\n"
                 "  s [N]            step N instructions (default 1); empty line repeats the last command\n"
                 "  c                continue until breakpoint / HLT\n"
                 "  b ADDR           toggle breakpoint            bl   list breakpoints\n"
                 "  r                show registers and interrupt state\n"
                 "  m ADDR [LEN]     hex dump memory (LEN hex, default 40)\n"
                 "  u [ADDR] [N]     disassemble N instructions (default: at PC, 10)\n"
                 "  set NAME=VAL     set register (A..L, BC, DE, HL, SP, PC, PSW, F)\n"
                 "  poke ADDR BB..   write bytes to memory (ignores ROM protection)\n"
                 "  irq LINE [BB..]  raise TRAP, RST7.5, RST6.5, RST5.5 or INTR [vector bytes] now\n"
                 "  port PP=VV..     queue input values for port PP\n"
                 "  sid 0|1          set SID pin\n"
                 "  t                toggle instruction trace\n"
                 "  q                quit (prints the report)\n";
}

void Session::debugger() {
    std::cout << "iPort80 debugger - 'h' for help\n";
    std::string last = "s";
    bool pendingBreakSkip = true;
    while (true) {
        if (machine.finished()) {
            std::cout << "Program halted.\n";
            stopReason = "HLT at " + hexWord(static_cast<uint16_t>(cpu.pc - 1)) + "H";
            return;
        }
        std::cout << hexWord(cpu.pc) << "  " << std::left << std::setw(16) << disassembleAt(cpu.memory, cpu.pc)
                  << std::right << " T=" << cpu.tStates << (cpu.halted ? " [HALTED]" : "") << "\n(8085) ";
        std::string line;
        if (!std::getline(std::cin, line)) {
            std::cout << "\n";
            line = "c";
        }
        std::istringstream in(line);
        std::string cmd;
        in >> cmd;
        if (cmd.empty()) {
            in.clear();
            in.str(last);
            in >> cmd;
        } else {
            last = line;
        }
        try {
            if (cmd == "h" || cmd == "help" || cmd == "?") {
                printDebugHelp();
            } else if (cmd == "s" || cmd == "step" || cmd == "n") {
                unsigned long n = 1;
                in >> n;
                bool saved = traceOn;
                traceOn = true;
                std::ostream* savedTrace = trace;
                if (!trace) trace = &std::cout;
                for (unsigned long i = 0; i < n; ++i) {
                    if (!runOne()) break;
                    if (i + 1 < n && atBreakpoint()) {
                        std::cout << "Breakpoint at " << hexWord(cpu.pc) << "H\n";
                        break;
                    }
                }
                trace = savedTrace;
                traceOn = saved;
                pendingBreakSkip = true;
                if (exitCode == kLimit) return;
            } else if (cmd == "c" || cmd == "cont" || cmd == "continue") {
                bool hit = runUntilBreak(pendingBreakSkip);
                pendingBreakSkip = true;
                if (hit) std::cout << "Breakpoint at " << hexWord(cpu.pc) << "H\n";
                else return;
            } else if (cmd == "b" || cmd == "break") {
                std::string s;
                in >> s;
                uint32_t addr;
                if (!parseHexValue(s, 0xFFFF, addr)) throw std::runtime_error("usage: b ADDR");
                auto key = static_cast<uint16_t>(addr);
                if (breakpoints.erase(key)) std::cout << "Breakpoint removed at " << hexWord(key) << "H\n";
                else {
                    breakpoints.insert(key);
                    std::cout << "Breakpoint set at " << hexWord(key) << "H\n";
                }
            } else if (cmd == "bl") {
                if (breakpoints.empty()) std::cout << "No breakpoints.\n";
                for (uint16_t bp : breakpoints) std::cout << "  " << hexWord(bp) << "  " << disassembleAt(cpu.memory, bp) << "\n";
            } else if (cmd == "r" || cmd == "regs") {
                std::cout << regLine(cpu) << "\n"
                          << "PSW=" << hexByte(cpu.a) << hexByte(cpu.psw()) << " IE=" << cpu.inte
                          << " MASK(7.5,6.5,5.5)=" << ((cpu.masks >> 2) & 1) << ((cpu.masks >> 1) & 1) << (cpu.masks & 1)
                          << " PEND(7.5,6.5,5.5)=" << cpu.rst75Latch << cpu.rst65Pin << cpu.rst55Pin
                          << " TRAP=" << cpu.trapPending << " INTR=" << cpu.intrPin << " SID=" << cpu.sid
                          << " SOD=" << cpu.sod << "\n";
            } else if (cmd == "m" || cmd == "mem") {
                std::string s, ls;
                in >> s >> ls;
                uint32_t addr, len = 0x40;
                if (!parseHexValue(s, 0xFFFF, addr) || (!ls.empty() && !parseHexValue(ls, 0x10000, len)))
                    throw std::runtime_error("usage: m ADDR [LEN]");
                hexDump(std::cout, cpu.memory, static_cast<uint16_t>(addr), len);
            } else if (cmd == "u" || cmd == "dis") {
                std::string s;
                unsigned n = 10;
                uint32_t addr = cpu.pc;
                if (in >> s && !parseHexValue(s, 0xFFFF, addr)) throw std::runtime_error("usage: u [ADDR] [N]");
                in >> n;
                for (unsigned i = 0; i < n; ++i) {
                    unsigned len;
                    std::string text = disassembleAt(cpu.memory, static_cast<uint16_t>(addr), &len);
                    std::string bs;
                    for (unsigned k = 0; k < len; ++k) bs += hexByte(cpu.memory.read(static_cast<uint16_t>(addr + k))) + " ";
                    std::cout << (breakpoints.count(static_cast<uint16_t>(addr)) ? "*" : " ") << hexWord(static_cast<uint16_t>(addr))
                              << "  " << std::left << std::setw(10) << bs << text << std::right << "\n";
                    addr = (addr + len) & 0xFFFF;
                }
            } else if (cmd == "set") {
                std::string rest;
                std::getline(in, rest);
                Program p;
                parseDirective(p, "REG: " + rest);
                for (const auto& r : p.registers) setRegister(cpu, r.first, r.second);
                std::cout << regLine(cpu) << "\n";
            } else if (cmd == "poke") {
                std::string s;
                in >> s;
                uint32_t addr;
                if (!parseHexValue(s, 0xFFFF, addr)) throw std::runtime_error("usage: poke ADDR BB ..");
                std::string bs;
                while (in >> bs) {
                    uint32_t v;
                    if (!parseHexValue(bs, 0xFF, v)) throw std::runtime_error("bad byte '" + bs + "'");
                    cpu.memory.poke(static_cast<uint16_t>(addr), static_cast<uint8_t>(v));
                    addr = (addr + 1) & 0xFFFF;
                }
            } else if (cmd == "irq") {
                std::string rest;
                std::getline(in, rest);
                Program p;
                parseDirective(p, "IRQ: " + rest);
                for (const auto& ev : p.events) {
                    if (ev.kind == ScheduledEvent::Kind::Lower) cpu.lower(ev.line);
                    else cpu.raise(ev.line, ev.vector);
                    std::cout << lineName(ev.line) << (ev.kind == ScheduledEvent::Kind::Lower ? " lowered" : " raised")
                              << (cpu.pendingInterrupt() ? " (will be accepted before the next instruction)\n"
                                                         : " (not deliverable now: check EI / SIM masks)\n");
                }
            } else if (cmd == "port") {
                std::string rest;
                std::getline(in, rest);
                Program p;
                parseDirective(p, "PORT: " + rest);
                for (const auto& pr : p.ports)
                    for (uint8_t v : pr.second) cpu.inQueue[pr.first].push_back(v);
            } else if (cmd == "sid") {
                int v = 0;
                in >> v;
                cpu.sid = v != 0;
            } else if (cmd == "t" || cmd == "trace") {
                traceOn = !traceOn;
                if (!trace) trace = &std::cout;
                std::cout << "Trace " << (traceOn ? "on" : "off") << "\n";
            } else if (cmd == "q" || cmd == "quit" || cmd == "exit") {
                stopReason = "stopped by user at PC=" + hexWord(cpu.pc) + "H";
                return;
            } else {
                std::cout << "Unknown command '" << cmd << "' - type 'h' for help\n";
            }
        } catch (const std::exception& ex) {
            std::cout << "error: " << ex.what() << "\n";
        }
    }
}

std::string Session::report() const {
    std::ostringstream os;
    os << "=== iPort80 report ===\n";
    os << "Program    : " << (opt.input.empty() ? "<stdin>" : opt.input) << "\n";
    os << "Stopped    : " << stopReason << "\n\n";

    os << "Registers  : A=" << hexByte(cpu.a) << " B=" << hexByte(cpu.b) << " C=" << hexByte(cpu.c)
       << " D=" << hexByte(cpu.d) << " E=" << hexByte(cpu.e) << " H=" << hexByte(cpu.h) << " L=" << hexByte(cpu.l)
       << "\n";
    os << "Pairs      : BC=" << hexWord(cpu.bc()) << " DE=" << hexWord(cpu.de()) << " HL=" << hexWord(cpu.hl())
       << " SP=" << hexWord(cpu.sp) << " PC=" << hexWord(cpu.pc) << "\n";
    os << "Flags      : S=" << cpu.f.s << " Z=" << cpu.f.z << " AC=" << cpu.f.ac << " P=" << cpu.f.p
       << " CY=" << cpu.f.cy << "   (undocumented V=" << cpu.f.v << " K=" << cpu.f.k << ")  PSW=" << hexByte(cpu.a)
       << hexByte(cpu.psw()) << "\n";
    os << "Interrupts : IE=" << cpu.inte << " masks M7.5=" << ((cpu.masks >> 2) & 1) << " M6.5="
       << ((cpu.masks >> 1) & 1) << " M5.5=" << (cpu.masks & 1) << "  pending I7.5=" << cpu.rst75Latch
       << " I6.5=" << cpu.rst65Pin << " I5.5=" << cpu.rst55Pin << " TRAP=" << cpu.trapPending
       << " INTR=" << cpu.intrPin << "  SID=" << cpu.sid << " SOD=" << cpu.sod << "\n\n";

    std::ostringstream clk;
    clk << std::fixed << std::setprecision(3) << opt.clockMHz;
    os << "Timing     : " << cpu.tStates << " T-states (" << cpu.haltTStates << " in HLT), " << cpu.machineCycles
       << " machine cycles, " << cpu.instructions << " instructions";
    if (cpu.interruptsServiced) os << ", " << cpu.interruptsServiced << " interrupts";
    os << "\n";
    os << "Elapsed    : " << formatMicros(cpu.tStates, opt.clockMHz) << " @ " << clk.str() << " MHz CLK ("
       << std::fixed << std::setprecision(3) << opt.clockMHz * 2 << " MHz crystal)";
    if (opt.waitStates) os << ", " << opt.waitStates << " wait state(s)/cycle";
    os << "\n";

    if (!irqs.empty()) {
        os << "\nInterrupts serviced (" << irqs.size() << "):\n";
        size_t shown = 0;
        for (const auto& r : irqs) {
            if (++shown > 64) { os << "  ... " << (irqs.size() - 64) << " more\n"; break; }
            os << "  T=" << std::setw(9) << r.t << "  " << std::left << std::setw(7) << lineName(r.line) << std::right
               << " -> " << hexWord(r.vector) << "H\n";
        }
    }
    if (!outs.empty()) {
        os << "\nPort output (" << outs.size() << " OUT):\n";
        size_t shown = 0;
        for (const auto& r : outs) {
            if (++shown > 256) { os << "  ... " << (outs.size() - 256) << " more\n"; break; }
            os << "  T=" << std::setw(9) << r.t << "  OUT " << hexByte(r.port) << "H <- " << hexByte(r.value) << "H\n";
        }
    }
    if (!sods.empty()) {
        os << "\nSOD transitions (" << sods.size() << "):\n";
        size_t shown = 0;
        for (const auto& r : sods) {
            if (++shown > 256) { os << "  ... " << (sods.size() - 256) << " more\n"; break; }
            os << "  T=" << std::setw(9) << r.t << "  SOD=" << r.level << "\n";
        }
    }
    if (cpu.romWritesBlocked) os << "\nWarning    : " << cpu.romWritesBlocked << " write(s) to ROM (below "
                                 << hexWord(static_cast<uint16_t>(cpu.memory.romSize() - 1)) << "H) were ignored\n";

    if (opt.memDiff) {
        std::vector<uint16_t> changed;
        const auto& now = cpu.memory.raw();
        for (uint32_t i = 0; i < 0x10000; ++i)
            if (now[i] != before[i]) changed.push_back(static_cast<uint16_t>(i));
        os << "\nMemory changed by program (" << changed.size() << " byte" << (changed.size() == 1 ? "" : "s") << ")"
           << (changed.empty() ? "\n" : ":\n");
        size_t shown = 0;
        for (uint16_t a : changed) {
            if (++shown > 256) { os << "  ... " << (changed.size() - 256) << " more\n"; break; }
            os << "  " << hexWord(a) << ": " << hexByte(before[a]) << " -> " << hexByte(now[a]) << "\n";
        }
    }
    for (const auto& d : opt.dumps) {
        os << "\nMemory " << hexWord(d.first) << "H +" << std::hex << std::uppercase << d.second << std::dec << "H:\n";
        hexDump(os, cpu.memory, d.first, d.second);
    }
    return os.str();
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    std::string err;
    if (!parseArgs(argc, argv, opt, err)) {
        std::cerr << "8085: " << err << "\nTry '8085 --help'.\n";
        return kUsage;
    }

    if (opt.input.empty()) {
        std::cout << "Enter input.txt location: " << std::flush;
        if (!std::getline(std::cin, opt.input)) return kUsage;
        // trim surrounding whitespace / quotes (drag-and-drop paths)
        while (!opt.input.empty() && (opt.input.back() == ' ' || opt.input.back() == '\r' || opt.input.back() == '"' ||
                                      opt.input.back() == '\''))
            opt.input.pop_back();
        size_t s = opt.input.find_first_not_of(" \"'");
        opt.input = s == std::string::npos ? std::string() : opt.input.substr(s);
    }

    Config cfg;
    cfg.undocumented = opt.undocumented;
    cfg.waitStates = opt.waitStates;
    Machine machine(cfg);
    if (opt.romSizeSet) machine.cpu.memory.setRomSize(opt.romSize);

    Session session(opt, machine);
    std::ofstream traceFile;

    try {
        Program prog = parseProgramFile(opt.input);
        for (const auto& d : opt.directives) parseDirective(prog, d);
        if (opt.romSizeSet) {
            prog.hasRomSize = true;
            prog.romSize = opt.romSize;
        }
        applyProgram(machine, prog);
        session.before = machine.cpu.memory.raw();
        for (uint16_t bp : prog.breakpoints) session.breakpoints.insert(bp);
        for (uint16_t bp : opt.breakpoints) session.breakpoints.insert(bp);
    } catch (const std::exception& ex) {
        std::cerr << "Load error: " << ex.what() << "\n";
        return kError;
    }

    if (opt.trace) {
        if (!opt.traceFile.empty()) {
            traceFile.open(opt.traceFile);
            if (!traceFile) {
                std::cerr << "Cannot open trace file " << opt.traceFile << "\n";
                return kError;
            }
            session.trace = &traceFile;
        } else {
            session.trace = &std::cout;
        }
        session.traceOn = true;
    }
    session.installHooks();

    if (!opt.quiet && !opt.debug) {
        std::cout << kVersion << " | start " << hexWord(machine.cpu.pc) << "H | ROM 0000-"
                  << (machine.cpu.memory.romSize() ? hexWord(static_cast<uint16_t>(machine.cpu.memory.romSize() - 1)) + "H"
                                                   : std::string("none"))
                  << " | " << opt.clockMHz << " MHz\n";
    }
    if (session.traceOn) session.traceHeader();

    int rc = kOk;
    try {
        if (opt.debug) {
            session.debugger();
        } else {
            while (true) {
                if (session.runUntilBreak(false)) {
                    std::cout << "[break] " << hexWord(machine.cpu.pc) << "  " << disassembleAt(machine.cpu.memory, machine.cpu.pc)
                              << "  " << regLine(machine.cpu) << " T=" << machine.cpu.tStates << "\n";
                    if (!session.runOne()) break;
                    continue;
                }
                break;
            }
        }
        rc = session.exitCode;
    } catch (const std::exception& ex) {
        session.stopReason = std::string("ERROR: ") + ex.what();
        rc = kError;
    }

    std::string text = session.report();
    std::cout << (session.traceOn || opt.debug ? "\n" : "") << text;
    if (!opt.outputFile.empty()) {
        std::ofstream out(opt.outputFile);
        if (!out) {
            std::cerr << "Cannot write report to " << opt.outputFile << "\n";
            return kError;
        }
        out << text;
    }
    if (rc == kError) std::cerr << "Emulation error: " << session.stopReason.substr(7) << "\n";
    return rc;
}
