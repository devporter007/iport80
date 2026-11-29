/*
 * iPort80 - Intel 8085 Microprocessor Emulator
 * Copyright (C) 2024 devporter007
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#include "disasm.hpp"

namespace i8085 {

namespace {
const char* const kReg[8] = {"B", "C", "D", "E", "H", "L", "M", "A"};
const char* const kRP[4] = {"B", "D", "H", "SP"};
const char* const kRPStack[4] = {"B", "D", "H", "PSW"};
const char* const kCond[8] = {"NZ", "Z", "NC", "C", "PO", "PE", "P", "M"};
const char* const kAlu[8] = {"ADD", "ADC", "SUB", "SBB", "ANA", "XRA", "ORA", "CMP"};
const char* const kAluImm[8] = {"ADI", "ACI", "SUI", "SBI", "ANI", "XRI", "ORI", "CPI"};
}  // namespace

std::string hexByte(uint8_t v) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    s += digits[v >> 4];
    s += digits[v & 0x0F];
    return s;
}

std::string hexWord(uint16_t v) { return hexByte(static_cast<uint8_t>(v >> 8)) + hexByte(static_cast<uint8_t>(v)); }

std::string intelHex8(uint8_t v) {
    std::string s = hexByte(v);
    return (s[0] >= 'A' ? "0" : "") + s + "H";
}

std::string intelHex16(uint16_t v) {
    std::string s = hexWord(v);
    return (s[0] >= 'A' ? "0" : "") + s + "H";
}

std::string disassemble(uint8_t op, uint8_t b1, uint8_t b2) {
    const unsigned ddd = (op >> 3) & 7;
    const unsigned sss = op & 7;
    const unsigned rp = (op >> 4) & 3;
    const std::string d8 = intelHex8(b1);
    const std::string a16 = intelHex16(static_cast<uint16_t>((b2 << 8) | b1));

    if (op == 0x76) return "HLT";
    if (op >= 0x40 && op <= 0x7F) return std::string("MOV ") + kReg[ddd] + "," + kReg[sss];
    if (op >= 0x80 && op <= 0xBF) return std::string(kAlu[ddd]) + " " + kReg[sss];

    switch (op & 0xC7) {
        case 0x04: return std::string("INR ") + kReg[ddd];
        case 0x05: return std::string("DCR ") + kReg[ddd];
        case 0x06: return std::string("MVI ") + kReg[ddd] + "," + d8;
        case 0xC0: return std::string("R") + kCond[ddd];
        case 0xC2: return std::string("J") + kCond[ddd] + " " + a16;
        case 0xC4: return std::string("C") + kCond[ddd] + " " + a16;
        case 0xC6: return std::string(kAluImm[ddd]) + " " + d8;
        case 0xC7: return "RST " + std::to_string(ddd);
        default: break;
    }
    switch (op & 0xCF) {
        case 0x01: return std::string("LXI ") + kRP[rp] + "," + a16;
        case 0x03: return std::string("INX ") + kRP[rp];
        case 0x09: return std::string("DAD ") + kRP[rp];
        case 0x0B: return std::string("DCX ") + kRP[rp];
        case 0xC1: return std::string("POP ") + kRPStack[rp];
        case 0xC5: return std::string("PUSH ") + kRPStack[rp];
        default: break;
    }
    switch (op) {
        case 0x00: return "NOP";
        case 0x02: return "STAX B";
        case 0x12: return "STAX D";
        case 0x0A: return "LDAX B";
        case 0x1A: return "LDAX D";
        case 0x07: return "RLC";
        case 0x0F: return "RRC";
        case 0x17: return "RAL";
        case 0x1F: return "RAR";
        case 0x20: return "RIM";
        case 0x30: return "SIM";
        case 0x22: return "SHLD " + a16;
        case 0x2A: return "LHLD " + a16;
        case 0x32: return "STA " + a16;
        case 0x3A: return "LDA " + a16;
        case 0x27: return "DAA";
        case 0x2F: return "CMA";
        case 0x37: return "STC";
        case 0x3F: return "CMC";
        case 0x08: return "DSUB";
        case 0x10: return "ARHL";
        case 0x18: return "RDEL";
        case 0x28: return "LDHI " + d8;
        case 0x38: return "LDSI " + d8;
        case 0xCB: return "RSTV";
        case 0xD9: return "SHLX";
        case 0xDD: return "JNK " + a16;
        case 0xED: return "LHLX";
        case 0xFD: return "JK " + a16;
        case 0xC3: return "JMP " + a16;
        case 0xCD: return "CALL " + a16;
        case 0xC9: return "RET";
        case 0xD3: return "OUT " + d8;
        case 0xDB: return "IN " + d8;
        case 0xE3: return "XTHL";
        case 0xE9: return "PCHL";
        case 0xEB: return "XCHG";
        case 0xF3: return "DI";
        case 0xF9: return "SPHL";
        case 0xFB: return "EI";
        default: return "DB " + intelHex8(op);
    }
}

std::string disassembleAt(const Memory& mem, uint16_t address, unsigned* length) {
    uint8_t op = mem.read(address);
    unsigned len = CPU::instructionLength(op);
    if (length) *length = len;
    uint8_t b1 = len > 1 ? mem.read(static_cast<uint16_t>(address + 1)) : 0;
    uint8_t b2 = len > 2 ? mem.read(static_cast<uint16_t>(address + 2)) : 0;
    return disassemble(op, b1, b2);
}

}  // namespace i8085
