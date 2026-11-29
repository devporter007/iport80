/*
 * iPort80 - Intel 8085 Microprocessor Emulator - test suite
 * Copyright (C) 2024 devporter007
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#include <cstdio>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "cpu8085.hpp"
#include "disasm.hpp"
#include "loader.hpp"
#include "machine.hpp"

using namespace i8085;

// ---------------------------------------------------------------------------
// Minimal test harness
// ---------------------------------------------------------------------------
namespace {
struct TestCase {
    const char* name;
    std::function<void()> fn;
};
std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}
struct Registrar {
    Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};
template <typename T>
auto show(const T& v) -> decltype(+v) { return +v; }   // promote uint8_t etc. to print as numbers
inline const std::string& show(const std::string& v) { return v; }

int g_failures = 0;
int g_checks = 0;
bool g_currentFailed = false;

void report(const char* file, int line, const std::string& msg) {
    g_failures++;
    g_currentFailed = true;
    std::cerr << "  " << file << ":" << line << ": " << msg << "\n";
}
}  // namespace

#define TEST(name)                                     \
    static void test_##name();                         \
    static Registrar reg_##name(#name, test_##name);   \
    static void test_##name()

#define CHECK(cond)                                                        \
    do {                                                                   \
        g_checks++;                                                        \
        if (!(cond)) report(__FILE__, __LINE__, "CHECK failed: " #cond);   \
    } while (0)

#define CHECK_EQ(a, b)                                                                              \
    do {                                                                                            \
        g_checks++;                                                                                 \
        auto va_ = (a);                                                                             \
        auto vb_ = (b);                                                                             \
        if (!(va_ == vb_)) {                                                                        \
            std::ostringstream os_;                                                                 \
            os_ << "CHECK_EQ failed: " #a " == " #b " (" << show(va_) << " vs " << show(vb_) << ")";          \
            report(__FILE__, __LINE__, os_.str());                                                  \
        }                                                                                           \
    } while (0)

#define CHECK_THROWS(expr)                                                       \
    do {                                                                         \
        g_checks++;                                                              \
        bool threw_ = false;                                                     \
        try {                                                                    \
            expr;                                                                \
        } catch (const std::exception&) {                                        \
            threw_ = true;                                                       \
        }                                                                        \
        if (!threw_) report(__FILE__, __LINE__, "expected exception: " #expr);   \
    } while (0)

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
namespace {

// Loads bytes at 4000H, points PC there, SP at 6000H.
void load(CPU& cpu, const std::vector<uint8_t>& code, uint16_t at = 0x4000) {
    for (size_t i = 0; i < code.size(); ++i) cpu.memory.poke(static_cast<uint16_t>(at + i), code[i]);
    cpu.pc = at;
    cpu.sp = 0x6000;
}

void runToHalt(CPU& cpu, unsigned limit = 1000000) {
    for (unsigned i = 0; i < limit && !cpu.halted; ++i) cpu.step();
    if (!cpu.halted) throw std::runtime_error("did not halt");
}

void runMachine(Machine& m, unsigned limit = 1000000) {
    for (unsigned i = 0; i < limit; ++i)
        if (!m.step()) return;
    throw std::runtime_error("machine did not finish");
}

Machine machineFrom(const std::string& text) {
    Machine m;
    applyProgram(m, parseProgramText(text, "test"));
    return m;
}

bool cond(const CPU& c, unsigned cc) {
    switch (cc) {
        case 0: return !c.f.z;
        case 1: return c.f.z;
        case 2: return !c.f.cy;
        case 3: return c.f.cy;
        case 4: return !c.f.p;
        case 5: return c.f.p;
        case 6: return !c.f.s;
        default: return c.f.s;
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Timing: every opcode against the 8085 User Manual instruction timing table
// ---------------------------------------------------------------------------
namespace {
// 0 marks conditional opcodes, checked separately.
const int kT[256] = {
    // 0x00
    4, 10, 7, 6, 4, 4, 7, 4, 10, 10, 7, 6, 4, 4, 7, 4,
    // 0x10
    7, 10, 7, 6, 4, 4, 7, 4, 10, 10, 7, 6, 4, 4, 7, 4,
    // 0x20
    4, 10, 16, 6, 4, 4, 7, 4, 10, 10, 16, 6, 4, 4, 7, 4,
    // 0x30
    4, 10, 13, 6, 10, 10, 10, 4, 10, 10, 13, 6, 4, 4, 7, 4,
    // 0x40 MOV B,r / MOV C,r
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    // 0x50
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    // 0x60
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    // 0x70 MOV M,r / HLT / MOV A,r
    7, 7, 7, 7, 7, 7, 5, 7, 4, 4, 4, 4, 4, 4, 7, 4,
    // 0x80 ALU
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    // 0xC0
    0, 10, 0, 10, 0, 12, 7, 12, 0, 10, 0, 0, 0, 18, 7, 12,
    // 0xD0
    0, 10, 0, 10, 0, 12, 7, 12, 0, 10, 0, 10, 0, 0, 7, 12,
    // 0xE0
    0, 10, 0, 16, 0, 12, 7, 12, 0, 6, 0, 4, 0, 10, 7, 12,
    // 0xF0
    0, 10, 0, 4, 0, 12, 7, 12, 0, 6, 0, 4, 0, 0, 7, 12,
};

void prepTiming(CPU& cpu, uint8_t op) {
    cpu.reset();
    cpu.memory.clear();
    load(cpu, {op, 0x00, 0x50});
    cpu.setBC(0x5200);
    cpu.setDE(0x5100);
    cpu.setHL(0x5000);
}
}  // namespace

TEST(timing_unconditional_all_opcodes) {
    CPU cpu;
    for (int op = 0; op < 256; ++op) {
        if (kT[op] == 0) continue;
        prepTiming(cpu, static_cast<uint8_t>(op));
        CPU::StepResult r = cpu.step();
        if (static_cast<int>(r.tStates) != kT[op]) {
            std::ostringstream os;
            os << "opcode " << hexByte(static_cast<uint8_t>(op)) << " (" << disassemble(static_cast<uint8_t>(op), 0, 0x50)
               << ") took " << r.tStates << "T, manual says " << kT[op];
            report(__FILE__, __LINE__, os.str());
        }
        g_checks++;
        CHECK_EQ(cpu.machineCycles > 0, true);
    }
}

TEST(timing_conditional_both_paths) {
    CPU cpu;
    for (int op = 0xC0; op < 0x100; ++op) {
        if (kT[op] != 0) continue;
        for (int flagState = 0; flagState < 2; ++flagState) {
            prepTiming(cpu, static_cast<uint8_t>(op));
            bool all = flagState == 1;
            cpu.f.z = cpu.f.cy = cpu.f.p = cpu.f.s = cpu.f.v = cpu.f.k = all;
            bool taken;
            int expectTaken, expectNot;
            unsigned cc = (static_cast<unsigned>(op) >> 3) & 7;
            if (op == 0xCB) { taken = cpu.f.v; expectNot = 6; expectTaken = 12; }
            else if (op == 0xDD) { taken = !cpu.f.k; expectNot = 7; expectTaken = 10; }
            else if (op == 0xFD) { taken = cpu.f.k; expectNot = 7; expectTaken = 10; }
            else if ((op & 7) == 0) { taken = cond(cpu, cc); expectNot = 6; expectTaken = 12; }
            else if ((op & 7) == 2) { taken = cond(cpu, cc); expectNot = 7; expectTaken = 10; }
            else { taken = cond(cpu, cc); expectNot = 9; expectTaken = 18; }
            uint16_t pc0 = cpu.pc;
            unsigned t = cpu.step().tStates;
            int expect = taken ? expectTaken : expectNot;
            if (static_cast<int>(t) != expect) {
                std::ostringstream os;
                os << "opcode " << hexByte(static_cast<uint8_t>(op)) << (taken ? " taken" : " not taken") << " took " << t
                   << "T, manual says " << expect;
                report(__FILE__, __LINE__, os.str());
            }
            g_checks++;
            if (!taken) CHECK_EQ(cpu.pc, static_cast<uint16_t>(pc0 + CPU::instructionLength(static_cast<uint8_t>(op))));
        }
    }
}

TEST(instruction_lengths) {
    CHECK_EQ(CPU::instructionLength(0x3E), 2u);  // MVI A
    CHECK_EQ(CPU::instructionLength(0x21), 3u);  // LXI H
    CHECK_EQ(CPU::instructionLength(0xCD), 3u);  // CALL
    CHECK_EQ(CPU::instructionLength(0xDB), 2u);  // IN
    CHECK_EQ(CPU::instructionLength(0x28), 2u);  // LDHI
    CHECK_EQ(CPU::instructionLength(0xFD), 3u);  // JK
    CHECK_EQ(CPU::instructionLength(0xED), 1u);  // LHLX
    // Every opcode advances PC by its length (non-branching ones)
    CPU cpu;
    const uint8_t straight[] = {0x00, 0x01, 0x06, 0x3E, 0x32, 0x3A, 0x22, 0x2A, 0xC6, 0xFE, 0xD3, 0xDB, 0x28, 0x38, 0x08};
    for (uint8_t op : straight) {
        prepTiming(cpu, op);
        cpu.step();
        CHECK_EQ(cpu.pc, static_cast<uint16_t>(0x4000 + CPU::instructionLength(op)));
    }
}

TEST(machine_cycle_breakdown) {
    CPU cpu;
    std::vector<BusCycle> cycles;
    cpu.onBusCycle = [&](const BusCycle& c) { cycles.push_back(c); };
    load(cpu, {0xCD, 0x00, 0x50});  // CALL 5000H : OF(6) MR MR MW MW
    cpu.step();
    CHECK_EQ(cycles.size(), static_cast<size_t>(5));
    CHECK(cycles[0].type == Cycle::OpcodeFetch && cycles[0].tStates == 6);
    CHECK(cycles[1].type == Cycle::MemoryRead && cycles[1].address == 0x4001);
    CHECK(cycles[2].type == Cycle::MemoryRead && cycles[2].address == 0x4002);
    CHECK(cycles[3].type == Cycle::MemoryWrite && cycles[3].address == 0x5FFF && cycles[3].data == 0x40);
    CHECK(cycles[4].type == Cycle::MemoryWrite && cycles[4].address == 0x5FFE && cycles[4].data == 0x03);
    CHECK_EQ(cycles[4].startT, static_cast<uint64_t>(15));

    cycles.clear();
    cpu.reset();
    load(cpu, {0x09});  // DAD B: OF BI BI
    cpu.step();
    CHECK_EQ(cycles.size(), static_cast<size_t>(3));
    CHECK(cycles[1].type == Cycle::BusIdle && cycles[2].type == Cycle::BusIdle);

    cycles.clear();
    cpu.reset();
    load(cpu, {0xD3, 0x42});  // OUT 42H: port address mirrored on A15-A8
    cpu.a = 0x99;
    cpu.step();
    CHECK(cycles[2].type == Cycle::IoWrite && cycles[2].address == 0x4242 && cycles[2].data == 0x99);
}

TEST(wait_states) {
    Config cfg;
    cfg.waitStates = 1;
    CPU cpu(cfg);
    load(cpu, {0x3E, 0x05, 0x09, 0x76});  // MVI A (OF+MR), DAD B (OF+BI+BI), HLT
    CHECK_EQ(cpu.step().tStates, 9u);   // (4+1) + (3+1)
    CHECK_EQ(cpu.step().tStates, 11u);  // (4+1) + 3 + 3: BI cycles do not sample READY
    CHECK_EQ(cpu.step().tStates, 6u);   // (4+1) + 1
}

// ---------------------------------------------------------------------------
// Data transfer / arithmetic / logic
// ---------------------------------------------------------------------------
TEST(add_flags) {
    CPU cpu;
    load(cpu, {0x80, 0x76});  // ADD B
    cpu.a = 0x3A;
    cpu.b = 0xC6;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x00);
    CHECK(cpu.f.z && cpu.f.cy && cpu.f.ac && cpu.f.p && !cpu.f.s && !cpu.f.v);

    cpu.reset();
    load(cpu, {0x80, 0x76});
    cpu.a = 0x7F;
    cpu.b = 0x01;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x80);
    CHECK(cpu.f.s && cpu.f.v && cpu.f.ac && !cpu.f.cy && !cpu.f.z && !cpu.f.k);  // K = V xor S = 0
}

TEST(adc_sbb_carry_chain) {
    CPU cpu;
    load(cpu, {0x37, 0x88, 0x37, 0x98, 0x76});  // STC; ADC B; STC; SBB B
    cpu.a = 0x10;
    cpu.b = 0x05;
    cpu.step();
    cpu.step();
    CHECK_EQ(cpu.a, 0x16);
    cpu.step();
    cpu.step();
    CHECK_EQ(cpu.a, 0x10);
    CHECK(!cpu.f.cy);
}

TEST(sub_cmp_flags) {
    CPU cpu;
    load(cpu, {0x90, 0x76});  // SUB B: 05 - 07 = FE, borrow
    cpu.a = 0x05;
    cpu.b = 0x07;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0xFE);
    CHECK(cpu.f.cy && cpu.f.s && !cpu.f.z);
    CHECK(!cpu.f.ac);  // nibble borrow -> complement-add produces no carry from bit 3

    cpu.reset();
    load(cpu, {0xFE, 0x05, 0x76});  // CPI 05 with A = 05
    cpu.a = 0x05;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x05);
    CHECK(cpu.f.z && !cpu.f.cy && cpu.f.ac);

    cpu.reset();
    load(cpu, {0xB8, 0x76});  // CMP B: A < B -> CY
    cpu.a = 0x10;
    cpu.b = 0x20;
    runToHalt(cpu);
    CHECK(cpu.f.cy && !cpu.f.z);

    // Signed compare with K: -1 (FF) vs 1 -> FF - 01 = FE, S=1 V=0 -> K=1 (less than)
    cpu.reset();
    load(cpu, {0xB8, 0x76});
    cpu.a = 0xFF;
    cpu.b = 0x01;
    runToHalt(cpu);
    CHECK(cpu.f.k);
    // 7F vs 80 (127 vs -128): 7F - 80 = FF, V=1 S=1 -> K=0 (not less)
    cpu.reset();
    load(cpu, {0xB8, 0x76});
    cpu.a = 0x7F;
    cpu.b = 0x80;
    runToHalt(cpu);
    CHECK(cpu.f.v && cpu.f.s && !cpu.f.k);
}

TEST(logic_flags) {
    CPU cpu;
    load(cpu, {0xA0, 0x76});  // ANA B: 8085 sets AC, clears CY
    cpu.a = 0xF0;
    cpu.b = 0x0F;
    cpu.f.cy = true;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x00);
    CHECK(cpu.f.z && cpu.f.ac && !cpu.f.cy && cpu.f.p);

    cpu.reset();
    load(cpu, {0xB0, 0xEE, 0xFF, 0x76});  // ORA B; XRI FF
    cpu.a = 0x01;
    cpu.b = 0x02;
    cpu.f.ac = true;
    cpu.step();
    CHECK_EQ(cpu.a, 0x03);
    CHECK(!cpu.f.ac && cpu.f.p);
    cpu.step();
    CHECK_EQ(cpu.a, 0xFC);
    CHECK(cpu.f.s && cpu.f.p);
}

TEST(inr_dcr_flags_preserve_carry) {
    CPU cpu;
    load(cpu, {0x04, 0x05, 0x05, 0x76});  // INR B; DCR B; DCR B
    cpu.b = 0x0F;
    cpu.f.cy = true;
    cpu.step();
    CHECK_EQ(cpu.b, 0x10);
    CHECK(cpu.f.ac && cpu.f.cy);
    cpu.step();
    CHECK_EQ(cpu.b, 0x0F);
    CHECK(!cpu.f.ac);  // 10h + FFh: no carry out of bit 3
    cpu.step();
    CHECK_EQ(cpu.b, 0x0E);
    CHECK(cpu.f.ac && cpu.f.cy);

    cpu.reset();
    load(cpu, {0x34, 0x76});  // INR M
    cpu.setHL(0x5000);
    cpu.memory.poke(0x5000, 0xFF);
    runToHalt(cpu);
    CHECK_EQ(cpu.memory.read(0x5000), 0x00);
    CHECK(cpu.f.z && !cpu.f.cy);
}

TEST(daa) {
    CPU cpu;
    load(cpu, {0x80, 0x27, 0x76});  // 15 + 27 = 3C -> 42
    cpu.a = 0x15;
    cpu.b = 0x27;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x42);
    CHECK(!cpu.f.cy);

    cpu.reset();
    load(cpu, {0x80, 0x27, 0x76});  // 99 + 01 = 9A -> 00, CY
    cpu.a = 0x99;
    cpu.b = 0x01;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x00);
    CHECK(cpu.f.cy && cpu.f.z);

    cpu.reset();
    load(cpu, {0x80, 0x27, 0x76});  // 38 + 49 = 81 (AC) -> 87
    cpu.a = 0x38;
    cpu.b = 0x49;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x87);

    cpu.reset();
    load(cpu, {0x80, 0x27, 0x76});  // 83 + 54 = D7 -> 37 CY
    cpu.a = 0x83;
    cpu.b = 0x54;
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x37);
    CHECK(cpu.f.cy);
}

TEST(rotates) {
    CPU cpu;
    load(cpu, {0x07, 0x0F, 0x17, 0x1F, 0x76});
    cpu.a = 0x81;
    cpu.step();  // RLC
    CHECK_EQ(cpu.a, 0x03);
    CHECK(cpu.f.cy);
    cpu.step();  // RRC
    CHECK_EQ(cpu.a, 0x81);
    CHECK(cpu.f.cy);
    cpu.f.cy = false;
    cpu.step();  // RAL
    CHECK_EQ(cpu.a, 0x02);
    CHECK(cpu.f.cy);
    cpu.step();  // RAR
    CHECK_EQ(cpu.a, 0x81);
    CHECK(!cpu.f.cy);
}

TEST(sixteen_bit_ops) {
    CPU cpu;
    load(cpu, {0x01, 0x34, 0x12, 0x21, 0xFF, 0xFF, 0x09, 0x23, 0x0B, 0xEB, 0x76});
    // LXI B,1234; LXI H,FFFF; DAD B; INX H; DCX B; XCHG
    runToHalt(cpu);
    CHECK_EQ(cpu.de(), 0x1234);   // HL after DAD+INX, swapped into DE
    CHECK_EQ(cpu.hl(), 0x0000);   // DE was 0
    CHECK_EQ(cpu.bc(), 0x1233);
    CHECK(cpu.f.cy);
}

TEST(memory_transfers) {
    CPU cpu;
    // LXI H,5000; MVI M,12; LDA 5000; INR A; STA 5001; LHLD 5000; SHLD 5010; LXI D,5010; LDAX D; LXI B,5020; STAX B
    load(cpu, {0x21, 0x00, 0x50, 0x36, 0x12, 0x3A, 0x00, 0x50, 0x3C, 0x32, 0x01, 0x50, 0x2A, 0x00, 0x50,
               0x22, 0x10, 0x50, 0x11, 0x10, 0x50, 0x1A, 0x01, 0x20, 0x50, 0x02, 0x76});
    runToHalt(cpu);
    CHECK_EQ(cpu.memory.read(0x5000), 0x12);
    CHECK_EQ(cpu.memory.read(0x5001), 0x13);
    CHECK_EQ(cpu.hl(), 0x1312);
    CHECK_EQ(cpu.memory.read(0x5010), 0x12);
    CHECK_EQ(cpu.memory.read(0x5011), 0x13);
    CHECK_EQ(cpu.memory.read(0x5020), 0x12);
}

TEST(stack_push_pop_psw_xthl_sphl) {
    CPU cpu;
    // LXI SP,6000; LXI B,BEEF; PUSH B; POP D; MVI A,0; STC; PUSH PSW; POP H
    load(cpu, {0x31, 0x00, 0x60, 0x01, 0xEF, 0xBE, 0xC5, 0xD1, 0x3E, 0x80, 0xB7, 0x37, 0xF5, 0xE1, 0x76});
    runToHalt(cpu);
    CHECK_EQ(cpu.de(), 0xBEEF);
    CHECK_EQ(cpu.h, 0x80);
    CHECK_EQ(cpu.l & 0x08, 0);          // bit 3 always 0
    CHECK_EQ(cpu.l & 0x81, 0x81);       // S and CY
    CHECK_EQ(cpu.sp, 0x6000);

    cpu.reset();
    load(cpu, {0xE3, 0xF9, 0x76});  // XTHL; SPHL
    cpu.sp = 0x5000;
    cpu.memory.poke(0x5000, 0x34);
    cpu.memory.poke(0x5001, 0x12);
    cpu.setHL(0xABCD);
    cpu.step();
    CHECK_EQ(cpu.hl(), 0x1234);
    CHECK_EQ(cpu.memory.read(0x5000), 0xCD);
    CHECK_EQ(cpu.memory.read(0x5001), 0xAB);
    cpu.step();
    CHECK_EQ(cpu.sp, 0x1234);

    // POP PSW round trip of all flag bits
    cpu.reset();
    load(cpu, {0xF1, 0xF5, 0x76});
    cpu.sp = 0x5000;
    cpu.memory.poke(0x5000, 0xFF);
    cpu.memory.poke(0x5001, 0x42);
    runToHalt(cpu);
    CHECK_EQ(cpu.a, 0x42);
    CHECK_EQ(cpu.psw(), 0xF7);  // bit 3 cannot be set
}

TEST(call_ret_rst_pchl) {
    CPU cpu;
    // 4000: CALL 4010; HLT   4010: RST 2 -> 0010: RET  ... back at 4013: RET -> 4003 HLT
    load(cpu, {0xCD, 0x10, 0x40, 0x76});
    cpu.memory.poke(0x4010, 0xD7);  // RST 2
    cpu.memory.poke(0x4011, 0xC9);  // RET
    cpu.memory.poke(0x0010, 0xC9);  // RET
    runToHalt(cpu);
    CHECK_EQ(cpu.pc, 0x4004);
    CHECK_EQ(cpu.sp, 0x6000);

    cpu.reset();
    load(cpu, {0x21, 0x08, 0x40, 0xE9, 0x00, 0x00, 0x00, 0x00, 0x76});
    runToHalt(cpu);
    CHECK_EQ(cpu.pc, 0x4009);
}

TEST(io_ports_and_queue) {
    CPU cpu;
    load(cpu, {0xDB, 0x01, 0x47, 0xDB, 0x01, 0x4F, 0xDB, 0x01, 0xD3, 0x02, 0x76});
    cpu.inQueue[1] = {0x11, 0x22};
    std::vector<std::pair<uint8_t, uint8_t>> outs;
    cpu.onOut = [&](uint8_t p, uint8_t v, uint64_t) { outs.emplace_back(p, v); };
    runToHalt(cpu);
    CHECK_EQ(cpu.b, 0x11);
    CHECK_EQ(cpu.c, 0x22);
    CHECK_EQ(cpu.a, 0x22);  // queue exhausted: last value stays latched
    CHECK_EQ(outs.size(), static_cast<size_t>(1));
    CHECK_EQ(cpu.outPorts[2], 0x22);
}

TEST(rom_protection) {
    CPU cpu;
    load(cpu, {0x3E, 0x55, 0x32, 0x00, 0x10, 0x32, 0x00, 0x40, 0x76});  // STA 1000 (ROM), STA 4000 (RAM)
    runToHalt(cpu);
    CHECK_EQ(cpu.memory.read(0x1000), 0x00);
    CHECK_EQ(cpu.memory.read(0x4000), 0x55);
    CHECK_EQ(cpu.romWritesBlocked, static_cast<uint64_t>(1));

    cpu.reset();
    cpu.memory.setRomSize(0);
    load(cpu, {0x3E, 0x55, 0x32, 0x00, 0x10, 0x76});
    runToHalt(cpu);
    CHECK_EQ(cpu.memory.read(0x1000), 0x55);
}

// ---------------------------------------------------------------------------
// Undocumented instructions
// ---------------------------------------------------------------------------
TEST(undocumented_instructions) {
    CPU cpu;
    load(cpu, {0x08, 0x76});  // DSUB
    cpu.setHL(0x1000);
    cpu.setBC(0x0001);
    runToHalt(cpu);
    CHECK_EQ(cpu.hl(), 0x0FFF);
    CHECK(!cpu.f.cy && !cpu.f.z);

    cpu.reset();
    load(cpu, {0x08, 0x76});
    cpu.setHL(0x0001);
    cpu.setBC(0x0002);
    runToHalt(cpu);
    CHECK_EQ(cpu.hl(), 0xFFFF);
    CHECK(cpu.f.cy && cpu.f.s);

    cpu.reset();
    load(cpu, {0x10, 0x76});  // ARHL
    cpu.setHL(0x8003);
    runToHalt(cpu);
    CHECK_EQ(cpu.hl(), 0xC001);
    CHECK(cpu.f.cy);

    cpu.reset();
    load(cpu, {0x18, 0x76});  // RDEL
    cpu.setDE(0x8001);
    cpu.f.cy = true;
    runToHalt(cpu);
    CHECK_EQ(cpu.de(), 0x0003);
    CHECK(cpu.f.cy && cpu.f.v);

    cpu.reset();
    load(cpu, {0x28, 0x10, 0x38, 0x02, 0x76});  // LDHI 10; LDSI 02
    cpu.setHL(0x5000);
    cpu.step();
    CHECK_EQ(cpu.de(), 0x5010);
    cpu.step();
    CHECK_EQ(cpu.de(), 0x6002);

    cpu.reset();
    load(cpu, {0xD9, 0xED, 0x76});  // SHLX; LHLX
    cpu.setDE(0x5000);
    cpu.setHL(0xA55A);
    cpu.step();
    CHECK_EQ(cpu.memory.read(0x5000), 0x5A);
    CHECK_EQ(cpu.memory.read(0x5001), 0xA5);
    cpu.setHL(0);
    cpu.step();
    CHECK_EQ(cpu.hl(), 0xA55A);

    // RSTV after an overflowing ADD
    cpu.reset();
    load(cpu, {0x3E, 0x7F, 0xC6, 0x01, 0xCB, 0x76});
    cpu.memory.poke(0x0040, 0x76);
    runToHalt(cpu);
    CHECK_EQ(cpu.pc, 0x0041);
    CHECK_EQ(cpu.memory.read(0x5FFE), 0x05);  // return address 4005

    // JK after INX overflow (16-bit loop counter idiom)
    cpu.reset();
    load(cpu, {0x01, 0xFF, 0xFF, 0x03, 0xFD, 0x00, 0x50, 0x76});
    cpu.memory.poke(0x5000, 0x76);
    runToHalt(cpu);
    CHECK_EQ(cpu.pc, 0x5001);
}

TEST(undocumented_disabled_throws) {
    Config cfg;
    cfg.undocumented = false;
    CPU cpu(cfg);
    load(cpu, {0x08});
    CHECK_THROWS(cpu.step());
}

// ---------------------------------------------------------------------------
// Interrupt system
// ---------------------------------------------------------------------------
TEST(rst75_wakes_halt_with_exact_timing) {
    Machine m = machineFrom(
        "START: 4000\n"
        "31\n00\n60\n"   // LXI SP,6000
        "3E\n08\n"       // MVI A,08 (MSE, unmask all)
        "30\n"           // SIM
        "FB\n"           // EI
        "76\n"           // HLT
        "76\n"           // HLT (after return)
        "DATA: 003C\n"
        "06\n55\n"       // MVI B,55
        "FB\n"           // EI
        "C9\n"           // RET
        "IRQ: RST7.5 @ 500\n");
    std::vector<uint64_t> when;
    m.cpu.onInterrupt = [&](Line l, uint16_t v, uint64_t t) {
        CHECK(l == Line::RST75);
        CHECK_EQ(v, 0x3C);
        when.push_back(t);
    };
    runMachine(m);
    CHECK_EQ(m.cpu.b, 0x55);
    CHECK_EQ(when.size(), static_cast<size_t>(1));
    CHECK_EQ(when[0], static_cast<uint64_t>(500));
    // 10+7+4+4+5 = 30 T to reach HLT, idle until 500, 12 T response, 7+4+10 handler, 5 T HLT
    CHECK_EQ(m.cpu.tStates, static_cast<uint64_t>(500 + 12 + 21 + 5));
    CHECK_EQ(m.cpu.haltTStates, static_cast<uint64_t>(500 - 30));
    CHECK_EQ(m.cpu.pc, 0x4009);
}

TEST(masked_interrupt_pending_in_rim) {
    Machine m = machineFrom(
        "START: 4000\n"
        "31\n00\n60\n"
        "3E\n0F\n30\n"   // SIM: mask all
        "FB\n"           // EI
        "00\n00\n00\n00\n"
        "20\n"           // RIM
        "76\n"
        "IRQ: RST7.5 @ 10\n"
        "IRQ: RST6.5 @ 10\n");
    runMachine(m);
    CHECK_EQ(m.cpu.interruptsServiced, static_cast<uint64_t>(0));
    // RIM: masks 111, IE 1, I7.5 1, I6.5 1
    CHECK_EQ(m.cpu.a, 0x3F);
}

TEST(sim_resets_rst75_latch) {
    CPU cpu;
    load(cpu, {0x3E, 0x10, 0x30, 0x20, 0x76});  // MVI A,10 (R7.5); SIM; RIM
    cpu.raise(Line::RST75);
    runToHalt(cpu);
    CHECK_EQ(cpu.a & 0x10, 0);
}

TEST(ei_takes_effect_after_next_instruction) {
    CPU cpu;
    load(cpu, {0x3E, 0x08, 0x30, 0xFB, 0x04, 0x04, 0x76});  // unmask; EI; INR B; INR B
    cpu.memory.poke(0x002C, 0x76);
    cpu.step();
    cpu.step();
    cpu.raise(Line::RST55);
    cpu.step();  // EI
    CHECK(cpu.inte);
    auto r = cpu.step();  // INR B executes despite pending interrupt
    CHECK(r.kind == CPU::StepKind::Instruction);
    CHECK_EQ(cpu.b, 1);
    r = cpu.step();
    CHECK(r.kind == CPU::StepKind::Interrupt && r.line == Line::RST55);
    CHECK_EQ(r.tStates, 12u);
    CHECK_EQ(cpu.pc, 0x002C);
    CHECK(!cpu.inte);
    CHECK(!cpu.rst55Pin);  // auto-cleared on acknowledge
}

TEST(trap_is_non_maskable_and_rim_reports_prior_ie) {
    CPU cpu;
    load(cpu, {0x3E, 0x08, 0x30, 0xFB, 0x00, 0x76});
    cpu.memory.poke(0x0024, 0x20);  // RIM
    cpu.memory.poke(0x0025, 0x76);
    for (int i = 0; i < 4; ++i) cpu.step();  // up to and including NOP after EI
    cpu.raise(Line::TRAP);
    auto r = cpu.step();
    CHECK(r.kind == CPU::StepKind::Interrupt && r.line == Line::TRAP);
    CHECK_EQ(cpu.pc, 0x0024);
    CHECK(!cpu.inte);
    cpu.step();  // RIM
    CHECK_EQ(cpu.a & 0x08, 0x08);  // IE before TRAP was 1

    // TRAP also works under DI
    cpu.reset();
    load(cpu, {0xF3, 0x00, 0x76});
    cpu.memory.poke(0x0024, 0x76);
    cpu.step();
    cpu.raise(Line::TRAP);
    cpu.step();
    CHECK_EQ(cpu.pc, 0x0024);
}

TEST(interrupt_priority) {
    CPU cpu;
    load(cpu, {0x3E, 0x08, 0x30, 0xFB, 0x00, 0x00, 0x76});
    for (int i = 0; i < 4; ++i) cpu.step();
    cpu.raise(Line::RST55);
    cpu.raise(Line::INTR, {0xFF});
    cpu.raise(Line::RST75);
    cpu.raise(Line::RST65);
    Line l;
    CHECK(cpu.pendingInterrupt(&l) && l == Line::RST75);
    cpu.raise(Line::TRAP);
    CHECK(cpu.pendingInterrupt(&l) && l == Line::TRAP);
    cpu.lower(Line::TRAP);
    cpu.rst75Latch = false;
    CHECK(cpu.pendingInterrupt(&l) && l == Line::RST65);
    cpu.lower(Line::RST65);
    CHECK(cpu.pendingInterrupt(&l) && l == Line::RST55);
    cpu.lower(Line::RST55);
    CHECK(cpu.pendingInterrupt(&l) && l == Line::INTR);
    cpu.inte = false;
    CHECK(!cpu.pendingInterrupt());
}

TEST(intr_with_rst_and_call_vectors) {
    CPU cpu;
    load(cpu, {0xFB, 0x00, 0x76});
    cpu.memory.poke(0x0008, 0x76);
    cpu.step();
    cpu.step();
    cpu.raise(Line::INTR, {0xCF});  // RST 1
    std::vector<BusCycle> cycles;
    cpu.onBusCycle = [&](const BusCycle& c) { cycles.push_back(c); };
    auto r = cpu.step();
    CHECK(r.kind == CPU::StepKind::Interrupt);
    CHECK_EQ(r.tStates, 12u);
    CHECK_EQ(cpu.pc, 0x0008);
    CHECK(cycles[0].type == Cycle::InterruptAck && cycles[0].tStates == 6);
    CHECK_EQ(cpu.memory.read(0x5FFE), 0x02);  // pushed PC = 4002 (PC frozen during INTA)

    cpu.reset();
    load(cpu, {0xFB, 0x00, 0x76});
    cpu.memory.poke(0x5000, 0x76);
    cpu.step();
    cpu.step();
    cpu.raise(Line::INTR, {0xCD, 0x00, 0x50});  // CALL 5000H
    cycles.clear();
    r = cpu.step();
    CHECK_EQ(r.tStates, 18u);
    CHECK_EQ(cpu.pc, 0x5000);
    CHECK(cycles[1].type == Cycle::InterruptAck && cycles[2].type == Cycle::InterruptAck);
    CHECK_EQ(cpu.memory.read(0x5FFE), 0x02);
}

TEST(sid_sod_serial_pins) {
    CPU cpu;
    load(cpu, {0x20, 0x47, 0x3E, 0xC0, 0x30, 0x3E, 0x40, 0x30, 0x76});  // RIM; MOV B,A; SOD=1; SOD=0
    cpu.sid = true;
    std::vector<bool> levels;
    cpu.onSod = [&](bool lv, uint64_t) { levels.push_back(lv); };
    runToHalt(cpu);
    CHECK_EQ(cpu.b & 0x80, 0x80);
    CHECK_EQ(levels.size(), static_cast<size_t>(2));
    CHECK(!cpu.sod);
}

TEST(halt_without_wakeup_finishes) {
    Machine m = machineFrom("START: 4000\nFB\n76\n");
    runMachine(m);
    CHECK(m.finished());
    CHECK_EQ(m.cpu.tStates, static_cast<uint64_t>(9));
}

// ---------------------------------------------------------------------------
// Whole programs (README examples)
// ---------------------------------------------------------------------------
TEST(readme_example_mvi_m) {
    Machine m = machineFrom("START: 4001\n26 (MVI H,40H)\n40\n2E (MVI L, 10H)\n10\n36 (MVI M, 12H)\n12\n76 (HLT)\n");
    runMachine(m);
    CHECK_EQ(m.cpu.memory.read(0x4010), 0x12);
    CHECK_EQ(m.cpu.tStates, static_cast<uint64_t>(7 + 7 + 10 + 5));
}

TEST(multiply_by_repeated_addition) {
    // 0x0C * 0x0A = 0x78, result at 5000
    Machine m = machineFrom(
        "DATA: 4800\n0C\n0A\n"
        "START: 4000\n"
        "3A\n00\n48\n"  // LDA 4800
        "47\n"          // MOV B,A
        "3A\n01\n48\n"  // LDA 4801
        "4F\n"          // MOV C,A
        "AF\n"          // XRA A
        "80\n"          // loop: ADD B
        "0D\n"          // DCR C
        "C2\n09\n40\n"  // JNZ loop
        "32\n00\n50\n"  // STA 5000
        "76\n");
    runMachine(m);
    CHECK_EQ(m.cpu.memory.read(0x5000), 0x78);
    // 13+4+13+4+4 + 10*(4+4+10) - 3 (last JNZ not taken) + 13 + 5
    CHECK_EQ(m.cpu.tStates, static_cast<uint64_t>(38 + 180 - 3 + 13 + 5));
}

TEST(delay_loop_timing) {
    // Classic delay: MVI C,FF ; loop: DCR C ; JNZ loop   =>  7 + 255*14 - 3
    Machine m = machineFrom("START: 4000\n0E\nFF\n0D\nC2\n02\n40\n76\n");
    runMachine(m);
    CHECK_EQ(m.cpu.tStates, static_cast<uint64_t>(7 + 255 * 14 - 3 + 5));
}

// ---------------------------------------------------------------------------
// Loader
// ---------------------------------------------------------------------------
TEST(loader_directives) {
    Program p = parseProgramText(
        "; full-line comment\n"
        "REG: A=15 HL = 4000, SP=FFFF\n"
        "PORT: 01 = 3F 40\n"
        "IRQ: INTR CD 00 50 @ 1200\n"
        "IRQ: RST6.5 OFF @ 1300\n"
        "SID: 1\n"
        "SID: 0 @ 99\n"
        "BREAK: 4002 4003\n"
        "ROM: 0\n"
        "DATA: 2000\n"
        "DB: 01 02 03   // three bytes\n"
        "START: 4000\n"
        "87 (ADD A)\n"
        "76 ; HLT\n",
        "t");
    CHECK(p.hasStart && p.start == 0x4000);
    CHECK_EQ(p.registers.size(), static_cast<size_t>(3));
    CHECK_EQ(p.ports.size(), static_cast<size_t>(1));
    CHECK_EQ(p.ports[0].second.size(), static_cast<size_t>(2));
    CHECK_EQ(p.events.size(), static_cast<size_t>(3));
    CHECK(p.events[0].line == Line::INTR && p.events[0].at == 1200 && p.events[0].vector.size() == 3);
    CHECK(p.events[1].kind == ScheduledEvent::Kind::Lower);
    CHECK(p.events[2].kind == ScheduledEvent::Kind::Sid && p.events[2].at == 99);
    CHECK_EQ(p.breakpoints.size(), static_cast<size_t>(2));
    CHECK_EQ(p.bytes.size(), static_cast<size_t>(5));

    Machine m;
    applyProgram(m, p);
    CHECK_EQ(m.cpu.a, 0x15);
    CHECK_EQ(m.cpu.hl(), 0x4000);
    CHECK_EQ(m.cpu.sp, 0xFFFF);
    CHECK_EQ(m.cpu.memory.read(0x2001), 0x02);
    CHECK_EQ(m.cpu.memory.romSize(), 0u);
    CHECK(m.cpu.sid);
}

TEST(loader_writes_into_rom_region) {
    // Interrupt vectors live in ROM space; the loader must be able to place code there.
    Machine m = machineFrom("DATA: 0024\n76\nSTART: 4000\n76\n");
    CHECK_EQ(m.cpu.memory.read(0x0024), 0x76);
    CHECK_EQ(m.cpu.memory.romSize(), 0x4000u);
}

TEST(loader_errors_have_line_numbers) {
    try {
        parseProgramText("START: 4000\n3E\nZZ\n", "prog.txt");
        report(__FILE__, __LINE__, "expected LoadError");
    } catch (const LoadError& e) {
        CHECK(std::string(e.what()).find("prog.txt:3") != std::string::npos);
    }
    CHECK_THROWS(parseProgramText("DATA: 4000\n01\n", "x"));         // no START
    CHECK_THROWS(parseProgramText("3E\nSTART: 4000\n", "x"));        // byte before section
    CHECK_THROWS(parseProgramText("START: 10000\n", "x"));           // address too large
    CHECK_THROWS(parseProgramText("IRQ: RST9.5\nSTART: 4000\n", "x"));
    CHECK_THROWS(parseProgramText("REG: Q=1\nSTART: 4000\n", "x"));
    CHECK_THROWS(parseProgramText("REG: A=100\nSTART: 4000\n", "x"));
}

TEST(intel_hex) {
    // 3E 05 76 at 4000, start-linear record 00004000
    std::string hex =
        ":034000003E057604\n"
        ":0400000500004000B7\n"
        ":00000001FF\n";
    Program p = parseProgramText(hex, "h");
    CHECK(p.hasStart && p.start == 0x4000);
    CHECK_EQ(p.bytes.size(), static_cast<size_t>(3));
    Machine m;
    applyProgram(m, p);
    runMachine(m);
    CHECK_EQ(m.cpu.a, 0x05);
    CHECK_THROWS(parseProgramText(":034000003E057605\n:00000001FF\n", "bad"));  // checksum
}

TEST(disassembler) {
    CHECK_EQ(disassemble(0x3E, 0x05), std::string("MVI A,05H"));
    CHECK_EQ(disassemble(0x21, 0x00, 0xF0), std::string("LXI H,0F000H"));
    CHECK_EQ(disassemble(0xC2, 0x09, 0x40), std::string("JNZ 4009H"));
    CHECK_EQ(disassemble(0x7E), std::string("MOV A,M"));
    CHECK_EQ(disassemble(0xBE), std::string("CMP M"));
    CHECK_EQ(disassemble(0xF5), std::string("PUSH PSW"));
    CHECK_EQ(disassemble(0xEF), std::string("RST 5"));
    CHECK_EQ(disassemble(0xFD, 0x00, 0x50), std::string("JK 5000H"));
    CHECK_EQ(disassemble(0x76), std::string("HLT"));
    CHECK_EQ(disassemble(0xFE, 0xAB), std::string("CPI 0ABH"));
    // No opcode falls through to "DB"
    for (int op = 0; op < 256; ++op) CHECK(disassemble(static_cast<uint8_t>(op)).rfind("DB", 0) != 0);
}

// ---------------------------------------------------------------------------
int main() {
    int failedTests = 0;
    for (const auto& t : registry()) {
        g_currentFailed = false;
        try {
            t.fn();
        } catch (const std::exception& ex) {
            report(__FILE__, __LINE__, std::string("unexpected exception: ") + ex.what());
        }
        std::cout << (g_currentFailed ? "[FAIL] " : "[ ok ] ") << t.name << "\n";
        if (g_currentFailed) failedTests++;
    }
    std::cout << "\n" << registry().size() - static_cast<size_t>(failedTests) << "/" << registry().size()
              << " tests passed, " << g_checks << " checks, " << g_failures << " failures\n";
    return failedTests == 0 ? 0 : 1;
}
