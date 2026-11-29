/*
 * iPort80 - Intel 8085 Microprocessor Emulator
 * Copyright (C) 2024 devporter007
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace i8085 {

// ---------------------------------------------------------------------------
// Bus model
//
// Every T-state the CPU spends is produced by a machine cycle on the bus, the
// same way the real part works (8085 User Manual, chapter 2 / instruction set
// timing). Instruction timing is therefore *derived*, not looked up: an
// instruction costs exactly the sum of the machine cycles it performs.
// ---------------------------------------------------------------------------
enum class Cycle : uint8_t {
    OpcodeFetch,   // OF   - 4 or 6 T (M1)
    MemoryRead,    // MR   - 3 T
    MemoryWrite,   // MW   - 3 T
    IoRead,        // IOR  - 3 T
    IoWrite,       // IOW  - 3 T
    InterruptAck,  // INA  - 6 T (M1 of INTR response) / 3 T (operand bytes)
    BusIdle,       // BI   - internal operation, no READY sampling (DAD, RST x.5/TRAP M1, ...)
    Halt           // HLT  - halt state clock(s)
};

const char* cycleName(Cycle c);

struct BusCycle {
    Cycle type;
    uint16_t address;
    uint8_t data;
    unsigned tStates;   // including any wait states
    uint64_t startT;    // absolute T-state at which the cycle began
};

// Interrupt inputs, in priority order (highest first).
enum class Line : uint8_t { TRAP, RST75, RST65, RST55, INTR };
const char* lineName(Line l);
bool parseLine(const std::string& text, Line& out);

class EmulationError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// Memory: 64 KB, with an optional write-protected ROM region at 0000H.
// ---------------------------------------------------------------------------
class Memory {
public:
    explicit Memory(uint32_t romSize = 0x4000) : romSize_(romSize) { bytes_.fill(0); }

    uint8_t read(uint16_t address) const { return bytes_[address]; }

    // CPU-side write. Writes into ROM are ignored (as on real hardware) and reported.
    bool write(uint16_t address, uint8_t value) {
        if (address < romSize_) return false;
        bytes_[address] = value;
        return true;
    }

    // Loader / debugger write that bypasses ROM protection ("burning the EPROM").
    void poke(uint16_t address, uint8_t value) { bytes_[address] = value; }

    void setRomSize(uint32_t size) { romSize_ = size > 0x10000 ? 0x10000 : size; }
    uint32_t romSize() const { return romSize_; }
    bool isRom(uint16_t address) const { return address < romSize_; }

    const std::array<uint8_t, 65536>& raw() const { return bytes_; }
    void clear() { bytes_.fill(0); }

private:
    std::array<uint8_t, 65536> bytes_{};
    uint32_t romSize_;
};

// 8085 flags. S, Z, AC, P, CY are documented; V (overflow) and K (a.k.a. X5/UI)
// are the undocumented 8085 flags that live in PSW bits 1 and 5.
struct Flags {
    bool s = false;
    bool z = false;
    bool k = false;
    bool ac = false;
    bool p = false;
    bool v = false;
    bool cy = false;
};

struct Config {
    bool undocumented = true;   // execute the 10 undocumented 8085 opcodes
    unsigned waitStates = 0;    // READY-low T-states inserted in every READY-sampled cycle
};

class CPU {
public:
    enum class StepKind { Instruction, Interrupt, HaltIdle };
    struct StepResult {
        StepKind kind = StepKind::Instruction;
        unsigned tStates = 0;
        uint16_t pc = 0;          // address of the instruction (or vector for interrupts)
        uint8_t opcode = 0;
        Line line = Line::TRAP;   // valid when kind == Interrupt
    };

    Config config;
    Memory memory;

    // Programmer-visible registers
    uint8_t a = 0, b = 0, c = 0, d = 0, e = 0, h = 0, l = 0;
    uint16_t sp = 0, pc = 0;
    Flags f;

    // Machine state
    bool halted = false;
    bool inte = false;          // interrupt-enable flip-flop
    bool eiShadow = false;      // EI takes effect after the *next* instruction
    uint8_t masks = 0x07;       // bit0 = M5.5, bit1 = M6.5, bit2 = M7.5 (1 = masked)
    bool rst75Latch = false;    // RST 7.5 is rising-edge latched
    bool rst65Pin = false;      // RST 6.5 / 5.5 / INTR are level sensitive
    bool rst55Pin = false;
    bool intrPin = false;
    bool trapPending = false;   // TRAP edge latch
    std::vector<uint8_t> intrVector{0xFF};   // bytes placed on the bus during INTA (default RST 7)
    bool sid = false;
    bool sod = false;

    // Ports. IN reads from the per-port queue first (FIFO), then the sticky latch.
    std::array<uint8_t, 256> inPorts{};
    std::array<uint8_t, 256> outPorts{};
    std::array<std::deque<uint8_t>, 256> inQueue;

    // Counters
    uint64_t tStates = 0;
    uint64_t machineCycles = 0;
    uint64_t instructions = 0;
    uint64_t interruptsServiced = 0;
    uint64_t haltTStates = 0;
    uint64_t romWritesBlocked = 0;

    // Optional observers
    std::function<void(const BusCycle&)> onBusCycle;
    std::function<void(uint8_t port, uint8_t value, uint64_t t)> onOut;
    std::function<void(uint8_t port, uint8_t value, uint64_t t)> onIn;
    std::function<void(bool level, uint64_t t)> onSod;
    std::function<void(Line line, uint16_t vector, uint64_t t)> onInterrupt;
    std::function<void(uint16_t address, uint8_t value, uint64_t t)> onRomWrite;

    explicit CPU(Config cfg = {}) : config(cfg) { reset(); }

    // RESET IN: PC=0, INTE=0, RST 7.5 latch cleared, all RST masks set, SOD=0.
    // Register contents are undefined on silicon; they are cleared here so runs are reproducible.
    void reset();

    // Executes one instruction, one interrupt acknowledge sequence, or (when halted
    // with nothing deliverable) one halt clock.
    StepResult step();

    // Consumes `t` T-states in the halt state (used to fast-forward while HLTed).
    void idle(uint64_t t);

    // Interrupt pins. TRAP and RST 7.5 are edge triggered (raise() == rising edge);
    // RST 6.5, RST 5.5 and INTR are levels and stay asserted until lower() or until
    // the CPU acknowledges them (autoClear).
    void raise(Line line, const std::vector<uint8_t>& vector = {});
    void lower(Line line);
    bool autoClearOnAck = true;

    // Highest-priority interrupt that would be accepted at the next instruction boundary.
    bool pendingInterrupt(Line* which = nullptr) const;

    // Register helpers
    uint16_t bc() const { return static_cast<uint16_t>((b << 8) | c); }
    uint16_t de() const { return static_cast<uint16_t>((d << 8) | e); }
    uint16_t hl() const { return static_cast<uint16_t>((h << 8) | l); }
    void setBC(uint16_t v) { b = static_cast<uint8_t>(v >> 8); c = static_cast<uint8_t>(v); }
    void setDE(uint16_t v) { d = static_cast<uint8_t>(v >> 8); e = static_cast<uint8_t>(v); }
    void setHL(uint16_t v) { h = static_cast<uint8_t>(v >> 8); l = static_cast<uint8_t>(v); }
    uint8_t psw() const;
    void setPsw(uint8_t value);
    uint8_t rimValue() const;

    // Length in bytes and opcode-fetch T-states for each opcode.
    static unsigned instructionLength(uint8_t opcode);
    static unsigned opcodeFetchTStates(uint8_t opcode);
    static bool isUndocumented(uint8_t opcode);

private:
    // Bus primitives - every one of these emits exactly one machine cycle.
    void emit(Cycle type, uint16_t address, uint8_t data, unsigned baseT);
    uint8_t busFetchOperand();             // MR (or INA during INTR) at PC, PC++
    uint16_t busFetchOperand16();
    uint8_t busRead(uint16_t address);     // MR
    void busWrite(uint16_t address, uint8_t value);  // MW
    uint8_t busIn(uint8_t port);           // IOR
    void busOut(uint8_t port, uint8_t value);        // IOW
    void busIdle(unsigned t = 3);          // BI
    void skipOperand() { if (!intaActive_) pc = static_cast<uint16_t>(pc + 1); else intaIndex_++; }

    void push16(uint16_t value);
    uint16_t pop16();

    uint8_t readReg(unsigned code);
    void writeReg(unsigned code, uint8_t value);
    uint16_t readRP(unsigned code) const;
    void writeRP(unsigned code, uint16_t value);

    void setSZP(uint8_t r);
    void add8(uint8_t v, bool carryIn);
    uint8_t sub8(uint8_t v, bool borrowIn);
    void logic(unsigned op, uint8_t v);
    bool condition(unsigned cc) const;

    void execute(uint8_t opcode);
    void serviceInterrupt(Line line, StepResult& result);

    bool trapRimPending_ = false;  // first RIM after TRAP reports the pre-TRAP IE state
    bool inteBeforeTrap_ = false;

    bool intaActive_ = false;      // operand fetches come from the INTA byte stream
    std::vector<uint8_t> intaBytes_;
    size_t intaIndex_ = 0;
};

}  // namespace i8085
