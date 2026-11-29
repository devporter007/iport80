/*
 * iPort80 - Intel 8085 Microprocessor Emulator
 * Copyright (C) 2024 devporter007
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#include "cpu8085.hpp"

#include <cctype>

namespace i8085 {

namespace {

bool parity(uint8_t v) {
    v ^= static_cast<uint8_t>(v >> 4);
    v ^= static_cast<uint8_t>(v >> 2);
    v ^= static_cast<uint8_t>(v >> 1);
    return (v & 1U) == 0;   // true = even parity
}

std::string hex2(uint8_t v) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    s += digits[v >> 4];
    s += digits[v & 0x0F];
    return s;
}

std::string hex4(uint16_t v) {
    return hex2(static_cast<uint8_t>(v >> 8)) + hex2(static_cast<uint8_t>(v));
}

}  // namespace

const char* cycleName(Cycle c) {
    switch (c) {
        case Cycle::OpcodeFetch: return "OF";
        case Cycle::MemoryRead: return "MR";
        case Cycle::MemoryWrite: return "MW";
        case Cycle::IoRead: return "IOR";
        case Cycle::IoWrite: return "IOW";
        case Cycle::InterruptAck: return "INA";
        case Cycle::BusIdle: return "BI";
        case Cycle::Halt: return "HLT";
    }
    return "?";
}

const char* lineName(Line l) {
    switch (l) {
        case Line::TRAP: return "TRAP";
        case Line::RST75: return "RST7.5";
        case Line::RST65: return "RST6.5";
        case Line::RST55: return "RST5.5";
        case Line::INTR: return "INTR";
    }
    return "?";
}

bool parseLine(const std::string& text, Line& out) {
    std::string t;
    for (char ch : text) {
        if (ch == ' ' || ch == '_' || ch == '-') continue;
        t += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    if (t == "TRAP" || t == "RST4.5") { out = Line::TRAP; return true; }
    if (t == "RST7.5" || t == "RST75" || t == "7.5") { out = Line::RST75; return true; }
    if (t == "RST6.5" || t == "RST65" || t == "6.5") { out = Line::RST65; return true; }
    if (t == "RST5.5" || t == "RST55" || t == "5.5") { out = Line::RST55; return true; }
    if (t == "INTR" || t == "INT") { out = Line::INTR; return true; }
    return false;
}

// ---------------------------------------------------------------------------
// Static opcode properties
// ---------------------------------------------------------------------------
unsigned CPU::opcodeFetchTStates(uint8_t op) {
    // 6-T opcode fetch: the 8085 needs two extra internal states for 16-bit
    // register-pair work or SP pre-decrement (INX/DCX/PUSH/RST/CALL/Ccc/Rcc/
    // PCHL/SPHL/RSTV). Everything else is a 4-T M1.
    if ((op & 0xC7) == 0x03) return 6;  // INX (x3h) and DCX (xBh)
    if ((op & 0xCF) == 0xC5) return 6;  // PUSH
    if ((op & 0xC7) == 0xC7) return 6;  // RST n
    if ((op & 0xC7) == 0xC4) return 6;  // Ccc
    if ((op & 0xC7) == 0xC0) return 6;  // Rcc
    switch (op) {
        case 0xCD:  // CALL
        case 0xE9:  // PCHL
        case 0xF9:  // SPHL
        case 0xCB:  // RSTV
            return 6;
        default:
            return 4;
    }
}

unsigned CPU::instructionLength(uint8_t op) {
    if ((op & 0xC7) == 0x06 || (op & 0xC7) == 0xC6) return 2;  // MVI, immediate ALU
    if ((op & 0xCF) == 0x01) return 3;                         // LXI
    if ((op & 0xC7) == 0xC2 || (op & 0xC7) == 0xC4) return 3;  // Jcc, Ccc
    switch (op) {
        case 0xD3: case 0xDB: case 0x28: case 0x38:  // OUT, IN, LDHI, LDSI
            return 2;
        case 0x22: case 0x2A: case 0x32: case 0x3A:  // SHLD, LHLD, STA, LDA
        case 0xC3: case 0xCD: case 0xDD: case 0xFD:  // JMP, CALL, JNK, JK
            return 3;
        default:
            return 1;
    }
}

bool CPU::isUndocumented(uint8_t op) {
    switch (op) {
        case 0x08: case 0x10: case 0x18: case 0x28: case 0x38:
        case 0xCB: case 0xD9: case 0xDD: case 0xED: case 0xFD:
            return true;
        default:
            return false;
    }
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
void CPU::reset() {
    a = b = c = d = e = h = l = 0;
    sp = 0;
    pc = 0;
    f = {};
    halted = false;
    inte = false;
    eiShadow = false;
    masks = 0x07;
    rst75Latch = false;
    rst65Pin = rst55Pin = intrPin = false;
    trapPending = false;
    sod = false;
    trapRimPending_ = false;
    inteBeforeTrap_ = false;
    intaActive_ = false;
    intaBytes_.clear();
    intaIndex_ = 0;
    tStates = machineCycles = instructions = interruptsServiced = haltTStates = romWritesBlocked = 0;
}

uint8_t CPU::psw() const {
    return static_cast<uint8_t>((f.s ? 0x80 : 0) | (f.z ? 0x40 : 0) | (f.k ? 0x20 : 0) | (f.ac ? 0x10 : 0) |
                                (f.p ? 0x04 : 0) | (f.v ? 0x02 : 0) | (f.cy ? 0x01 : 0));
}

void CPU::setPsw(uint8_t v) {
    f.s = (v & 0x80) != 0;
    f.z = (v & 0x40) != 0;
    f.k = (v & 0x20) != 0;
    f.ac = (v & 0x10) != 0;
    f.p = (v & 0x04) != 0;
    f.v = (v & 0x02) != 0;
    f.cy = (v & 0x01) != 0;
}

uint8_t CPU::rimValue() const {
    bool ie = trapRimPending_ ? inteBeforeTrap_ : inte;
    return static_cast<uint8_t>((masks & 0x07) | (ie ? 0x08 : 0) | (rst75Latch ? 0x10 : 0) | (rst65Pin ? 0x20 : 0) |
                                (rst55Pin ? 0x40 : 0) | (sid ? 0x80 : 0));
}

void CPU::raise(Line line, const std::vector<uint8_t>& vector) {
    switch (line) {
        case Line::TRAP: trapPending = true; break;
        case Line::RST75: rst75Latch = true; break;
        case Line::RST65: rst65Pin = true; break;
        case Line::RST55: rst55Pin = true; break;
        case Line::INTR:
            intrPin = true;
            if (!vector.empty()) intrVector = vector;
            break;
    }
}

void CPU::lower(Line line) {
    switch (line) {
        case Line::TRAP: trapPending = false; break;
        case Line::RST75: break;  // latched internally; cleared by ack, SIM R7.5 or RESET
        case Line::RST65: rst65Pin = false; break;
        case Line::RST55: rst55Pin = false; break;
        case Line::INTR: intrPin = false; break;
    }
}

bool CPU::pendingInterrupt(Line* which) const {
    auto hit = [which](Line l) {
        if (which) *which = l;
        return true;
    };
    if (trapPending) return hit(Line::TRAP);
    if (!inte || eiShadow) return false;
    if (rst75Latch && !(masks & 0x04)) return hit(Line::RST75);
    if (rst65Pin && !(masks & 0x02)) return hit(Line::RST65);
    if (rst55Pin && !(masks & 0x01)) return hit(Line::RST55);
    if (intrPin) return hit(Line::INTR);
    return false;
}

// ---------------------------------------------------------------------------
// Bus primitives
// ---------------------------------------------------------------------------
void CPU::emit(Cycle type, uint16_t address, uint8_t data, unsigned baseT) {
    bool sampled = type != Cycle::BusIdle && type != Cycle::Halt;
    unsigned t = baseT + (sampled ? config.waitStates : 0);
    if (onBusCycle) onBusCycle(BusCycle{type, address, data, t, tStates});
    tStates += t;
    if (type != Cycle::Halt) machineCycles++;
}

uint8_t CPU::busFetchOperand() {
    if (intaActive_) {
        uint8_t v = intaIndex_ < intaBytes_.size() ? intaBytes_[intaIndex_] : 0xFF;  // floating bus reads FF
        intaIndex_++;
        emit(Cycle::InterruptAck, pc, v, 3);
        return v;
    }
    uint8_t v = memory.read(pc);
    emit(Cycle::MemoryRead, pc, v, 3);
    pc = static_cast<uint16_t>(pc + 1);
    return v;
}

uint16_t CPU::busFetchOperand16() {
    uint8_t lo = busFetchOperand();
    uint8_t hi = busFetchOperand();
    return static_cast<uint16_t>((hi << 8) | lo);
}

uint8_t CPU::busRead(uint16_t address) {
    uint8_t v = memory.read(address);
    emit(Cycle::MemoryRead, address, v, 3);
    return v;
}

void CPU::busWrite(uint16_t address, uint8_t value) {
    uint64_t t = tStates;
    emit(Cycle::MemoryWrite, address, value, 3);
    if (!memory.write(address, value)) {
        romWritesBlocked++;
        if (onRomWrite) onRomWrite(address, value, t);
    }
}

uint8_t CPU::busIn(uint8_t port) {
    uint64_t t = tStates;
    uint8_t v;
    if (!inQueue[port].empty()) {
        v = inQueue[port].front();
        inQueue[port].pop_front();
        inPorts[port] = v;
    } else {
        v = inPorts[port];
    }
    // The 8085 duplicates the port number on A15-A8 and AD7-AD0 during I/O cycles.
    emit(Cycle::IoRead, static_cast<uint16_t>((port << 8) | port), v, 3);
    if (onIn) onIn(port, v, t);
    return v;
}

void CPU::busOut(uint8_t port, uint8_t value) {
    uint64_t t = tStates;
    emit(Cycle::IoWrite, static_cast<uint16_t>((port << 8) | port), value, 3);
    outPorts[port] = value;
    if (onOut) onOut(port, value, t);
}

void CPU::busIdle(unsigned t) { emit(Cycle::BusIdle, pc, 0, t); }

void CPU::idle(uint64_t t) {
    while (t > 0) {
        unsigned chunk = t > 0xFFFFFFFFULL ? 0xFFFFFFFFU : static_cast<unsigned>(t);
        emit(Cycle::Halt, pc, 0, chunk);
        haltTStates += chunk;
        t -= chunk;
    }
}

void CPU::push16(uint16_t value) {
    sp = static_cast<uint16_t>(sp - 1);
    busWrite(sp, static_cast<uint8_t>(value >> 8));
    sp = static_cast<uint16_t>(sp - 1);
    busWrite(sp, static_cast<uint8_t>(value));
}

uint16_t CPU::pop16() {
    uint8_t lo = busRead(sp);
    sp = static_cast<uint16_t>(sp + 1);
    uint8_t hi = busRead(sp);
    sp = static_cast<uint16_t>(sp + 1);
    return static_cast<uint16_t>((hi << 8) | lo);
}

// ---------------------------------------------------------------------------
// Register file
// ---------------------------------------------------------------------------
uint8_t CPU::readReg(unsigned code) {
    switch (code & 7) {
        case 0: return b;
        case 1: return c;
        case 2: return d;
        case 3: return e;
        case 4: return h;
        case 5: return l;
        case 6: return busRead(hl());
        default: return a;
    }
}

void CPU::writeReg(unsigned code, uint8_t v) {
    switch (code & 7) {
        case 0: b = v; break;
        case 1: c = v; break;
        case 2: d = v; break;
        case 3: e = v; break;
        case 4: h = v; break;
        case 5: l = v; break;
        case 6: busWrite(hl(), v); break;
        default: a = v; break;
    }
}

uint16_t CPU::readRP(unsigned code) const {
    switch (code & 3) {
        case 0: return bc();
        case 1: return de();
        case 2: return hl();
        default: return sp;
    }
}

void CPU::writeRP(unsigned code, uint16_t v) {
    switch (code & 3) {
        case 0: setBC(v); break;
        case 1: setDE(v); break;
        case 2: setHL(v); break;
        default: sp = v; break;
    }
}

// ---------------------------------------------------------------------------
// ALU
//
// Subtraction is performed the way the silicon does it: A + ~operand + !borrow.
// CY is the complement of the adder carry (i.e. a borrow); AC is the raw carry
// out of bit 3 of that addition. V is signed overflow, K = V xor S (the
// undocumented "signed compare" flag that JK/JNK test).
// ---------------------------------------------------------------------------
void CPU::setSZP(uint8_t r) {
    f.s = (r & 0x80) != 0;
    f.z = r == 0;
    f.p = parity(r);
}

void CPU::add8(uint8_t v, bool carryIn) {
    unsigned cin = carryIn ? 1U : 0U;
    unsigned sum = a + v + cin;
    uint8_t r = static_cast<uint8_t>(sum);
    f.cy = sum > 0xFF;
    f.ac = ((a & 0x0F) + (v & 0x0F) + cin) > 0x0F;
    f.v = ((a ^ r) & (v ^ r) & 0x80) != 0;
    setSZP(r);
    f.k = f.v != f.s;
    a = r;
}

uint8_t CPU::sub8(uint8_t v, bool borrowIn) {
    unsigned cin = borrowIn ? 0U : 1U;
    uint8_t nv = static_cast<uint8_t>(~v);
    unsigned sum = a + nv + cin;
    uint8_t r = static_cast<uint8_t>(sum);
    f.cy = sum <= 0xFF;   // no carry out == borrow
    f.ac = ((a & 0x0F) + (nv & 0x0F) + cin) > 0x0F;
    f.v = ((a ^ v) & (a ^ r) & 0x80) != 0;
    setSZP(r);
    f.k = f.v != f.s;
    return r;
}

void CPU::logic(unsigned op, uint8_t v) {
    switch (op) {
        case 0: add8(v, false); return;                  // ADD
        case 1: add8(v, f.cy); return;                   // ADC
        case 2: a = sub8(v, false); return;              // SUB
        case 3: a = sub8(v, f.cy); return;               // SBB
        case 4: a &= v; f.ac = true; break;              // ANA: 8085 always sets AC
        case 5: a ^= v; f.ac = false; break;             // XRA
        case 6: a |= v; f.ac = false; break;             // ORA
        default: sub8(v, false); return;                 // CMP
    }
    f.cy = false;
    f.v = false;
    setSZP(a);
    f.k = f.s;   // V = 0, so K = S
}

bool CPU::condition(unsigned cc) const {
    switch (cc & 7) {
        case 0: return !f.z;
        case 1: return f.z;
        case 2: return !f.cy;
        case 3: return f.cy;
        case 4: return !f.p;
        case 5: return f.p;
        case 6: return !f.s;
        default: return f.s;
    }
}

// ---------------------------------------------------------------------------
// Execution
// ---------------------------------------------------------------------------
CPU::StepResult CPU::step() {
    StepResult r;
    uint64_t start = tStates;

    Line line;
    if (pendingInterrupt(&line)) {
        serviceInterrupt(line, r);
        r.tStates = static_cast<unsigned>(tStates - start);
        return r;
    }

    if (halted) {
        idle(1);
        r.kind = StepKind::HaltIdle;
        r.pc = pc;
        r.tStates = 1;
        return r;
    }

    eiShadow = false;
    r.pc = pc;
    uint8_t op = memory.read(pc);
    r.opcode = op;
    if (!config.undocumented && isUndocumented(op)) {
        throw EmulationError("Undocumented opcode " + hex2(op) + "H at " + hex4(pc) +
                             "H (enable undocumented opcodes to execute it)");
    }
    emit(Cycle::OpcodeFetch, pc, op, opcodeFetchTStates(op));
    pc = static_cast<uint16_t>(pc + 1);
    execute(op);
    instructions++;
    r.tStates = static_cast<unsigned>(tStates - start);
    return r;
}

void CPU::serviceInterrupt(Line line, StepResult& r) {
    uint64_t start = tStates;
    halted = false;
    eiShadow = false;
    interruptsServiced++;
    r.kind = StepKind::Interrupt;
    r.line = line;

    uint16_t vector = 0;
    switch (line) {
        case Line::TRAP:
            trapPending = false;
            inteBeforeTrap_ = inte;
            trapRimPending_ = true;
            vector = 0x24;
            break;
        case Line::RST75:
            rst75Latch = false;
            vector = 0x3C;
            break;
        case Line::RST65:
            if (autoClearOnAck) rst65Pin = false;
            vector = 0x34;
            break;
        case Line::RST55:
            if (autoClearOnAck) rst55Pin = false;
            vector = 0x2C;
            break;
        case Line::INTR:
            if (autoClearOnAck) intrPin = false;
            break;
    }
    inte = false;

    if (line != Line::INTR) {
        // Vectored response: 6-T M1 with no opcode fetch (PC not incremented),
        // then two memory writes to push PC. 12 T in total.
        emit(Cycle::BusIdle, pc, 0, 6);
        push16(pc);
        pc = vector;
    } else {
        // INTR: the instruction (normally RST n or CALL) is read from the data bus
        // during INTA cycles. PC is frozen while it is fetched.
        intaActive_ = true;
        intaBytes_ = intrVector;
        intaIndex_ = 0;
        uint8_t op = intaBytes_.empty() ? 0xFF : intaBytes_[0];
        intaIndex_ = 1;
        r.opcode = op;
        emit(Cycle::InterruptAck, pc, op, opcodeFetchTStates(op));
        try {
            execute(op);
        } catch (...) {
            intaActive_ = false;
            throw;
        }
        intaActive_ = false;
    }
    r.pc = pc;
    if (onInterrupt) onInterrupt(line, pc, start);
}

void CPU::execute(uint8_t op) {
    const unsigned ddd = (op >> 3) & 7;
    const unsigned sss = op & 7;
    const unsigned rp = (op >> 4) & 3;

    // MOV / HLT
    if (op >= 0x40 && op <= 0x7F) {
        if (op == 0x76) {
            emit(Cycle::Halt, pc, 0, 1);   // HLT = 4-T M1 + 1 T entering the halt state
            halted = true;
            return;
        }
        writeReg(ddd, readReg(sss));
        return;
    }
    // ALU A,r
    if (op >= 0x80 && op <= 0xBF) {
        logic(ddd, readReg(sss));
        return;
    }

    switch (op & 0xC7) {
        case 0x04: {  // INR r
            uint8_t v = readReg(ddd);
            uint8_t res = static_cast<uint8_t>(v + 1);
            f.ac = (v & 0x0F) == 0x0F;
            f.v = v == 0x7F;
            setSZP(res);
            f.k = f.v != f.s;
            writeReg(ddd, res);
            return;
        }
        case 0x05: {  // DCR r  (v + FFh: AC = carry out of bit 3)
            uint8_t v = readReg(ddd);
            uint8_t res = static_cast<uint8_t>(v - 1);
            f.ac = (v & 0x0F) != 0x00;
            f.v = v == 0x80;
            setSZP(res);
            f.k = f.v != f.s;
            writeReg(ddd, res);
            return;
        }
        case 0x06:  // MVI r,d8
            writeReg(ddd, busFetchOperand());
            return;
        case 0xC0:  // Rcc
            if (condition(ddd)) pc = pop16();
            return;
        case 0xC2: {  // Jcc - when not taken the 8085 skips the high-byte read (7 T)
            uint8_t lo = busFetchOperand();
            if (condition(ddd)) {
                uint8_t hi = busFetchOperand();
                pc = static_cast<uint16_t>((hi << 8) | lo);
            } else {
                skipOperand();
            }
            return;
        }
        case 0xC4: {  // Ccc - 9 T not taken, 18 T taken
            uint8_t lo = busFetchOperand();
            if (condition(ddd)) {
                uint8_t hi = busFetchOperand();
                push16(pc);
                pc = static_cast<uint16_t>((hi << 8) | lo);
            } else {
                skipOperand();
            }
            return;
        }
        case 0xC6:  // ADI/ACI/SUI/SBI/ANI/XRI/ORI/CPI
            logic(ddd, busFetchOperand());
            return;
        case 0xC7:  // RST n
            push16(pc);
            pc = static_cast<uint16_t>(ddd * 8);
            return;
        default:
            break;
    }

    switch (op & 0xCF) {
        case 0x01:  // LXI rp,d16
            writeRP(rp, busFetchOperand16());
            return;
        case 0x03: {  // INX rp
            uint16_t v = static_cast<uint16_t>(readRP(rp) + 1);
            writeRP(rp, v);
            f.k = v == 0x0000;   // undocumented: K flags INX overflow
            return;
        }
        case 0x09: {  // DAD rp - two bus-idle cycles
            busIdle();
            busIdle();
            uint32_t sum = static_cast<uint32_t>(hl()) + readRP(rp);
            f.cy = sum > 0xFFFF;
            setHL(static_cast<uint16_t>(sum));
            return;
        }
        case 0x0B: {  // DCX rp
            uint16_t v = static_cast<uint16_t>(readRP(rp) - 1);
            writeRP(rp, v);
            f.k = v == 0xFFFF;   // undocumented: K flags DCX underflow
            return;
        }
        case 0xC1: {  // POP rp / PSW
            uint16_t v = pop16();
            if (rp == 3) {
                a = static_cast<uint8_t>(v >> 8);
                setPsw(static_cast<uint8_t>(v));
            } else {
                writeRP(rp, v);
            }
            return;
        }
        case 0xC5:  // PUSH rp / PSW
            push16(rp == 3 ? static_cast<uint16_t>((a << 8) | psw()) : readRP(rp));
            return;
        default:
            break;
    }

    switch (op) {
        case 0x00:  // NOP
            return;

        case 0x02: busWrite(bc(), a); return;   // STAX B
        case 0x12: busWrite(de(), a); return;   // STAX D
        case 0x0A: a = busRead(bc()); return;   // LDAX B
        case 0x1A: a = busRead(de()); return;   // LDAX D

        case 0x22: {  // SHLD a16
            uint16_t addr = busFetchOperand16();
            busWrite(addr, l);
            busWrite(static_cast<uint16_t>(addr + 1), h);
            return;
        }
        case 0x2A: {  // LHLD a16
            uint16_t addr = busFetchOperand16();
            l = busRead(addr);
            h = busRead(static_cast<uint16_t>(addr + 1));
            return;
        }
        case 0x32: {  // STA a16
            uint16_t addr = busFetchOperand16();
            busWrite(addr, a);
            return;
        }
        case 0x3A: {  // LDA a16
            uint16_t addr = busFetchOperand16();
            a = busRead(addr);
            return;
        }

        case 0x07: {  // RLC
            bool b7 = (a & 0x80) != 0;
            a = static_cast<uint8_t>((a << 1) | (b7 ? 1 : 0));
            f.cy = b7;
            return;
        }
        case 0x0F: {  // RRC
            bool b0 = (a & 0x01) != 0;
            a = static_cast<uint8_t>((a >> 1) | (b0 ? 0x80 : 0));
            f.cy = b0;
            return;
        }
        case 0x17: {  // RAL
            bool b7 = (a & 0x80) != 0;
            a = static_cast<uint8_t>((a << 1) | (f.cy ? 1 : 0));
            f.cy = b7;
            return;
        }
        case 0x1F: {  // RAR
            bool b0 = (a & 0x01) != 0;
            a = static_cast<uint8_t>((a >> 1) | (f.cy ? 0x80 : 0));
            f.cy = b0;
            return;
        }

        case 0x27: {  // DAA
            uint8_t corr = 0;
            bool cy = f.cy;
            if (f.ac || (a & 0x0F) > 9) corr |= 0x06;
            if (f.cy || a > 0x99) {
                corr |= 0x60;
                cy = true;
            }
            f.ac = ((a & 0x0F) + (corr & 0x0F)) > 0x0F;
            uint8_t r = static_cast<uint8_t>(a + corr);
            f.v = ((a ^ r) & (corr ^ r) & 0x80) != 0;
            a = r;
            f.cy = cy;
            setSZP(a);
            f.k = f.v != f.s;
            return;
        }
        case 0x2F: a = static_cast<uint8_t>(~a); return;  // CMA (no flags)
        case 0x37: f.cy = true; return;                    // STC
        case 0x3F: f.cy = !f.cy; return;                   // CMC

        case 0x20:  // RIM
            a = rimValue();
            trapRimPending_ = false;
            return;
        case 0x30:  // SIM
            if (a & 0x08) masks = static_cast<uint8_t>(a & 0x07);
            if (a & 0x10) rst75Latch = false;
            if (a & 0x40) {
                bool level = (a & 0x80) != 0;
                if (level != sod) {
                    sod = level;
                    if (onSod) onSod(sod, tStates);
                }
            }
            return;

        // ---------------- Undocumented 8085 instructions ----------------
        case 0x08: {  // DSUB: HL <- HL - BC
            busIdle();
            busIdle();
            uint16_t x = hl(), y = bc();
            uint32_t lo = (x & 0xFF) + (~y & 0xFF) + 1U;
            unsigned carryLo = lo > 0xFF ? 1U : 0U;
            uint8_t xh = static_cast<uint8_t>(x >> 8);
            uint8_t nyh = static_cast<uint8_t>(~(y >> 8));
            uint16_t r = static_cast<uint16_t>(x - y);
            f.cy = x < y;
            f.ac = ((xh & 0x0F) + (nyh & 0x0F) + carryLo) > 0x0F;
            f.v = ((x ^ y) & (x ^ r) & 0x8000) != 0;
            f.s = (r & 0x8000) != 0;
            f.z = r == 0;
            f.p = parity(static_cast<uint8_t>(r >> 8));
            f.k = f.v != f.s;
            setHL(r);
            return;
        }
        case 0x10: {  // ARHL: arithmetic shift HL right, bit 0 -> CY
            busIdle();
            uint16_t x = hl();
            f.cy = (x & 1) != 0;
            setHL(static_cast<uint16_t>((x >> 1) | (x & 0x8000)));
            return;
        }
        case 0x18: {  // RDEL: rotate DE left through carry
            busIdle();
            busIdle();
            uint16_t x = de();
            bool out = (x & 0x8000) != 0;
            uint16_t r = static_cast<uint16_t>((x << 1) | (f.cy ? 1 : 0));
            f.v = ((x ^ r) & 0x8000) != 0;
            f.cy = out;
            setDE(r);
            return;
        }
        case 0x28: {  // LDHI d8: DE <- HL + d8
            uint8_t off = busFetchOperand();
            busIdle();
            setDE(static_cast<uint16_t>(hl() + off));
            return;
        }
        case 0x38: {  // LDSI d8: DE <- SP + d8
            uint8_t off = busFetchOperand();
            busIdle();
            setDE(static_cast<uint16_t>(sp + off));
            return;
        }
        case 0xCB:  // RSTV: RST 8 (0040H) if V
            if (f.v) {
                push16(pc);
                pc = 0x40;
            }
            return;
        case 0xD9:  // SHLX: (DE) <- L, (DE+1) <- H
            busWrite(de(), l);
            busWrite(static_cast<uint16_t>(de() + 1), h);
            return;
        case 0xED: {  // LHLX: L <- (DE), H <- (DE+1)
            uint16_t addr = de();
            l = busRead(addr);
            h = busRead(static_cast<uint16_t>(addr + 1));
            return;
        }
        case 0xDD:    // JNK a16
        case 0xFD: {  // JK a16
            bool take = (op == 0xFD) ? f.k : !f.k;
            uint8_t lo = busFetchOperand();
            if (take) {
                uint8_t hi = busFetchOperand();
                pc = static_cast<uint16_t>((hi << 8) | lo);
            } else {
                skipOperand();
            }
            return;
        }
        // ----------------------------------------------------------------

        case 0xC3:  // JMP
            pc = busFetchOperand16();
            return;
        case 0xCD: {  // CALL
            uint16_t addr = busFetchOperand16();
            push16(pc);
            pc = addr;
            return;
        }
        case 0xC9:  // RET
            pc = pop16();
            return;

        case 0xD3: {  // OUT port
            uint8_t port = busFetchOperand();
            busOut(port, a);
            return;
        }
        case 0xDB: {  // IN port
            uint8_t port = busFetchOperand();
            a = busIn(port);
            return;
        }

        case 0xE3: {  // XTHL
            uint8_t lo = busRead(sp);
            uint8_t hi = busRead(static_cast<uint16_t>(sp + 1));
            busWrite(static_cast<uint16_t>(sp + 1), h);
            busWrite(sp, l);
            l = lo;
            h = hi;
            return;
        }
        case 0xE9: pc = hl(); return;   // PCHL
        case 0xF9: sp = hl(); return;   // SPHL
        case 0xEB: {                    // XCHG
            uint16_t t = de();
            setDE(hl());
            setHL(t);
            return;
        }

        case 0xF3:  // DI
            inte = false;
            eiShadow = false;
            return;
        case 0xFB:  // EI - effective after the next instruction
            inte = true;
            eiShadow = true;
            return;

        default:
            break;
    }

    // All 256 opcodes are decoded above; this is unreachable.
    throw EmulationError("Unhandled opcode " + hex2(op) + "H");
}

}  // namespace i8085
