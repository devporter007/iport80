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

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "machine.hpp"

namespace i8085 {

struct Program {
    std::string name;
    bool hasStart = false;
    uint16_t start = 0;
    std::vector<std::pair<uint16_t, uint8_t>> bytes;                  // address, value
    std::vector<std::pair<std::string, uint16_t>> registers;          // REG: assignments
    std::vector<std::pair<uint8_t, std::vector<uint8_t>>> ports;      // PORT: input queues
    std::vector<ScheduledEvent> events;                               // IRQ: / SID: @ T
    std::vector<uint16_t> breakpoints;                                // BREAK:
    bool hasRomSize = false;
    uint32_t romSize = 0;
    bool hasSid = false;
    bool sid = false;
};

class LoadError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Parses the iPort80 text format (DATA:/START: sections plus directives) or an
// Intel HEX file (auto-detected by a leading ':').
Program parseProgramFile(const std::string& path);
Program parseProgramText(const std::string& text, const std::string& name = "<input>");
Program parseIntelHex(const std::string& text, const std::string& name = "<input>");

// Parses a single directive (e.g. "IRQ: RST7.5 @ 500") into `prog`. Used for
// command-line overrides. Throws LoadError on bad syntax.
void parseDirective(Program& prog, const std::string& line);

// Loads the program into the machine: bytes are written with ROM protection
// bypassed, then registers, ports, pins and events are applied.
void applyProgram(Machine& m, const Program& prog);

// Register name -> value assignment ("A", "BC", "SP", "PSW", ...). Returns false on unknown name.
bool setRegister(CPU& cpu, const std::string& name, uint16_t value);

// Parses hex with optional trailing H / leading 0x. Returns false if invalid or > maxValue.
bool parseHexValue(const std::string& text, uint32_t maxValue, uint32_t& out);

}  // namespace i8085
