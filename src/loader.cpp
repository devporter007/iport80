/*
 * iPort80 - Intel 8085 Microprocessor Emulator
 * Copyright (C) 2024 devporter007
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#include "loader.hpp"

#include <cctype>
#include <fstream>
#include <sstream>

#include "disasm.hpp"

namespace i8085 {

namespace {

std::string trim(const std::string& in) {
    size_t s = 0, e = in.size();
    while (s < e && std::isspace(static_cast<unsigned char>(in[s]))) s++;
    while (e > s && std::isspace(static_cast<unsigned char>(in[e - 1]))) e--;
    return in.substr(s, e - s);
}

std::string upper(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return s;
}

std::string stripComment(const std::string& s) {
    size_t cut = s.size();
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == ';' || s[i] == '#' || (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/')) {
            cut = i;
            break;
        }
    }
    return s.substr(0, cut);
}

std::vector<std::string> tokens(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (std::isspace(static_cast<unsigned char>(ch)) || ch == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += ch;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// "A = 15" -> "A=15"
std::string collapseEquals(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '=') {
            while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
            out += '=';
            while (i + 1 < s.size() && std::isspace(static_cast<unsigned char>(s[i + 1]))) i++;
        } else {
            out += s[i];
        }
    }
    return out;
}

bool parseDecimal(const std::string& text, uint64_t& out) {
    std::string t = trim(text);
    if (t.empty()) return false;
    uint64_t v = 0;
    for (char ch : t) {
        if (ch == '_') continue;
        if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
        uint64_t next = v * 10 + static_cast<uint64_t>(ch - '0');
        if (next / 10 != v) return false;
        v = next;
    }
    out = v;
    return true;
}

struct Cursor {
    uint16_t address = 0;
    bool valid = false;
};

[[noreturn]] void fail(const std::string& where, const std::string& msg) { throw LoadError(where + ": " + msg); }

uint16_t needAddress(const std::string& where, const std::string& text) {
    uint32_t v;
    if (!parseHexValue(text, 0xFFFF, v)) fail(where, "invalid address '" + trim(text) + "' (expected 0000-FFFF hex)");
    return static_cast<uint16_t>(v);
}

uint8_t needByte(const std::string& where, const std::string& text) {
    uint32_t v;
    if (!parseHexValue(text, 0xFF, v)) fail(where, "invalid byte '" + trim(text) + "' (expected 00-FF hex)");
    return static_cast<uint8_t>(v);
}

// Splits "stuff @ 1234" into ("stuff", 1234). Missing '@' means T = 0.
void splitAt(const std::string& where, const std::string& args, std::string& body, uint64_t& t) {
    size_t at = args.find('@');
    t = 0;
    body = trim(args.substr(0, at));
    if (at != std::string::npos) {
        if (!parseDecimal(args.substr(at + 1), t)) fail(where, "invalid T-state after '@' (decimal expected)");
    }
}

void emitByte(Program& prog, Cursor& cur, const std::string& where, uint8_t value) {
    if (!cur.valid) fail(where, "data byte before any DATA:/START: section");
    prog.bytes.emplace_back(cur.address, value);
    cur.address = static_cast<uint16_t>(cur.address + 1);
}

bool handleDirective(Program& prog, Cursor& cur, const std::string& keyword, const std::string& args,
                     const std::string& where) {
    if (keyword == "DATA" || keyword == "ORG") {
        cur.address = needAddress(where, args);
        cur.valid = true;
        return true;
    }
    if (keyword == "START") {
        cur.address = needAddress(where, args);
        cur.valid = true;
        prog.start = cur.address;
        prog.hasStart = true;
        return true;
    }
    if (keyword == "DB") {
        for (const auto& tok : tokens(args)) emitByte(prog, cur, where, needByte(where, tok));
        return true;
    }
    if (keyword == "REG") {
        for (const auto& tok : tokens(collapseEquals(args))) {
            size_t eq = tok.find('=');
            if (eq == std::string::npos) fail(where, "REG expects NAME=VALUE pairs, got '" + tok + "'");
            std::string name = upper(tok.substr(0, eq));
            uint16_t value = needAddress(where, tok.substr(eq + 1));
            CPU probe;
            if (!setRegister(probe, name, value)) fail(where, "unknown register '" + name + "'");
            bool eight = name.size() == 1 || name == "F" || name == "FLAGS";
            if (eight && value > 0xFF) fail(where, "value too large for 8-bit register " + name);
            prog.registers.emplace_back(name, value);
        }
        return true;
    }
    if (keyword == "PORT") {
        auto toks = tokens(collapseEquals(args));
        if (toks.empty() || toks[0].find('=') == std::string::npos)
            fail(where, "PORT expects 'PORT: <port> = <byte> [byte ...]'");
        size_t eq = toks[0].find('=');
        uint8_t port = needByte(where, toks[0].substr(0, eq));
        std::vector<uint8_t> values;
        std::string first = toks[0].substr(eq + 1);
        if (!first.empty()) values.push_back(needByte(where, first));
        for (size_t i = 1; i < toks.size(); ++i) values.push_back(needByte(where, toks[i]));
        if (values.empty()) fail(where, "PORT needs at least one value");
        prog.ports.emplace_back(port, values);
        return true;
    }
    if (keyword == "IRQ" || keyword == "INT") {
        std::string body;
        uint64_t t;
        splitAt(where, args, body, t);
        auto toks = tokens(body);
        if (toks.empty()) fail(where, "IRQ expects 'IRQ: <TRAP|RST7.5|RST6.5|RST5.5|INTR> [OFF] [bytes] [@ T]'");
        ScheduledEvent ev;
        ev.at = t;
        if (!parseLine(toks[0], ev.line)) fail(where, "unknown interrupt line '" + toks[0] + "'");
        size_t i = 1;
        if (i < toks.size() && (upper(toks[i]) == "OFF" || upper(toks[i]) == "LOW")) {
            ev.kind = ScheduledEvent::Kind::Lower;
            i++;
        }
        for (; i < toks.size(); ++i) {
            if (ev.line != Line::INTR) fail(where, "only INTR takes vector bytes");
            ev.vector.push_back(needByte(where, toks[i]));
        }
        prog.events.push_back(ev);
        return true;
    }
    if (keyword == "SID") {
        std::string body;
        uint64_t t;
        bool timed = args.find('@') != std::string::npos;
        splitAt(where, args, body, t);
        if (body != "0" && body != "1") fail(where, "SID expects 0 or 1");
        if (timed) {
            ScheduledEvent ev;
            ev.at = t;
            ev.kind = ScheduledEvent::Kind::Sid;
            ev.level = body == "1";
            prog.events.push_back(ev);
        } else {
            prog.hasSid = true;
            prog.sid = body == "1";
        }
        return true;
    }
    if (keyword == "BREAK" || keyword == "BP") {
        for (const auto& tok : tokens(args)) prog.breakpoints.push_back(needAddress(where, tok));
        return true;
    }
    if (keyword == "ROM") {
        uint32_t v;
        if (!parseHexValue(args, 0x10000, v)) fail(where, "ROM expects a size in hex (0 disables protection)");
        prog.hasRomSize = true;
        prog.romSize = v;
        return true;
    }
    return false;
}

}  // namespace

bool parseHexValue(const std::string& text, uint32_t maxValue, uint32_t& out) {
    std::string t = upper(trim(text));
    if (t.size() > 2 && t[0] == '0' && t[1] == 'X') t = t.substr(2);
    if (!t.empty() && t.back() == 'H') t.pop_back();
    if (t.empty() || t.size() > 8) return false;
    uint32_t v = 0;
    for (char ch : t) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) return false;
        v = v * 16 + static_cast<uint32_t>(std::isdigit(static_cast<unsigned char>(ch)) ? ch - '0' : ch - 'A' + 10);
        if (v > maxValue) return false;
    }
    out = v;
    return true;
}

bool setRegister(CPU& cpu, const std::string& rawName, uint16_t v) {
    std::string n = upper(rawName);
    uint8_t lo = static_cast<uint8_t>(v);
    if (n == "A") cpu.a = lo;
    else if (n == "B") cpu.b = lo;
    else if (n == "C") cpu.c = lo;
    else if (n == "D") cpu.d = lo;
    else if (n == "E") cpu.e = lo;
    else if (n == "H") cpu.h = lo;
    else if (n == "L") cpu.l = lo;
    else if (n == "BC") cpu.setBC(v);
    else if (n == "DE") cpu.setDE(v);
    else if (n == "HL") cpu.setHL(v);
    else if (n == "SP") cpu.sp = v;
    else if (n == "PC") cpu.pc = v;
    else if (n == "F" || n == "FLAGS") cpu.setPsw(lo);
    else if (n == "PSW") {
        cpu.a = static_cast<uint8_t>(v >> 8);
        cpu.setPsw(lo);
    } else return false;
    return true;
}

void parseDirective(Program& prog, const std::string& line) {
    std::string s = trim(stripComment(line));
    size_t colon = s.find(':');
    if (colon == std::string::npos) throw LoadError("directive '" + line + "' must look like KEYWORD: args");
    std::string keyword = upper(trim(s.substr(0, colon)));
    Cursor cur;
    if (!handleDirective(prog, cur, keyword, s.substr(colon + 1), "'" + line + "'"))
        throw LoadError("unknown directive '" + keyword + "'");
}

Program parseProgramText(const std::string& text, const std::string& name) {
    {
        // Intel HEX auto-detection: first non-blank character is ':'
        size_t i = text.find_first_not_of(" \t\r\n");
        if (i != std::string::npos && text[i] == ':') return parseIntelHex(text, name);
    }

    Program prog;
    prog.name = name;
    Cursor cur;
    std::istringstream in(text);
    std::string raw;
    unsigned lineNo = 0;
    while (std::getline(in, raw)) {
        lineNo++;
        const std::string where = name + ":" + std::to_string(lineNo);
        std::string s = trim(stripComment(raw));
        if (s.empty()) continue;

        size_t colon = s.find(':');
        if (colon != std::string::npos) {
            std::string keyword = upper(trim(s.substr(0, colon)));
            bool alpha = !keyword.empty();
            for (char ch : keyword) alpha = alpha && std::isalpha(static_cast<unsigned char>(ch));
            if (alpha) {
                if (!handleDirective(prog, cur, keyword, s.substr(colon + 1), where))
                    fail(where, "unknown directive '" + keyword + "'");
                continue;
            }
        }

        // Byte line: first token is the byte, anything after it is a comment,
        // e.g. "3E (MVI A,05H)" or "3E MVI A".
        size_t end = 0;
        while (end < s.size() && !std::isspace(static_cast<unsigned char>(s[end])) && s[end] != '(') end++;
        uint32_t v;
        if (!parseHexValue(s.substr(0, end), 0xFF, v))
            fail(where, "expected a hex byte (00-FF) or a directive, got '" + s + "'");
        emitByte(prog, cur, where, static_cast<uint8_t>(v));
    }

    if (!prog.hasStart) throw LoadError(name + ": no START: section found");
    return prog;
}

Program parseIntelHex(const std::string& text, const std::string& name) {
    Program prog;
    prog.name = name;
    std::istringstream in(text);
    std::string raw;
    unsigned lineNo = 0;
    bool eof = false;
    bool any = false;
    uint16_t lowest = 0xFFFF;
    while (std::getline(in, raw)) {
        lineNo++;
        const std::string where = name + ":" + std::to_string(lineNo);
        std::string s = trim(raw);
        if (s.empty()) continue;
        if (eof) fail(where, "data after end-of-file record");
        if (s[0] != ':' || s.size() < 11 || (s.size() - 1) % 2 != 0) fail(where, "malformed Intel HEX record");
        std::vector<uint8_t> rec;
        for (size_t i = 1; i < s.size(); i += 2) rec.push_back(needByte(where, s.substr(i, 2)));
        uint8_t sum = 0;
        for (uint8_t b : rec) sum = static_cast<uint8_t>(sum + b);
        if (sum != 0) fail(where, "checksum mismatch");
        uint8_t len = rec[0];
        if (rec.size() != static_cast<size_t>(len) + 5) fail(where, "record length mismatch");
        uint16_t addr = static_cast<uint16_t>((rec[1] << 8) | rec[2]);
        uint8_t type = rec[3];
        switch (type) {
            case 0x00:
                for (uint8_t i = 0; i < len; ++i) {
                    uint16_t a = static_cast<uint16_t>(addr + i);
                    prog.bytes.emplace_back(a, rec[4 + i]);
                    if (a < lowest) lowest = a;
                    any = true;
                }
                break;
            case 0x01: eof = true; break;
            case 0x02: case 0x04:
                if (len != 2 || rec[4] != 0 || rec[5] != 0) fail(where, "extended addressing beyond 64 KB is not supported");
                break;
            case 0x03:
                if (len != 4) fail(where, "bad start-segment record");
                prog.start = static_cast<uint16_t>((((rec[4] << 8) | rec[5]) << 4) + ((rec[6] << 8) | rec[7]));
                prog.hasStart = true;
                break;
            case 0x05:
                if (len != 4) fail(where, "bad start-linear record");
                prog.start = static_cast<uint16_t>((rec[6] << 8) | rec[7]);
                prog.hasStart = true;
                break;
            default: fail(where, "unsupported record type " + hexByte(type));
        }
    }
    if (!any) throw LoadError(name + ": Intel HEX file contains no data");
    if (!prog.hasStart) {
        prog.start = lowest;
        prog.hasStart = true;
    }
    return prog;
}

Program parseProgramFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) throw LoadError("unable to open input file: " + path);
    std::ostringstream ss;
    ss << file.rdbuf();
    return parseProgramText(ss.str(), path);
}

void applyProgram(Machine& m, const Program& prog) {
    CPU& cpu = m.cpu;
    if (prog.hasRomSize) cpu.memory.setRomSize(prog.romSize);
    for (const auto& b : prog.bytes) cpu.memory.poke(b.first, b.second);
    if (prog.hasStart) cpu.pc = prog.start;
    for (const auto& r : prog.registers) setRegister(cpu, r.first, r.second);
    for (const auto& p : prog.ports)
        for (uint8_t v : p.second) cpu.inQueue[p.first].push_back(v);
    if (prog.hasSid) cpu.sid = prog.sid;
    for (const auto& ev : prog.events) m.schedule(ev);
}

}  // namespace i8085
