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

#include "cpu8085.hpp"

namespace i8085 {

std::string hexByte(uint8_t v);                 // "3F"
std::string hexWord(uint16_t v);                // "4000"
std::string intelHex8(uint8_t v);               // "3FH", "0FFH"
std::string intelHex16(uint16_t v);             // "4000H", "0FFFFH"

// Intel-syntax mnemonic for the instruction encoded by op/b1/b2.
std::string disassemble(uint8_t op, uint8_t b1 = 0, uint8_t b2 = 0);

// Disassemble the instruction at `address`; `length` receives its size.
std::string disassembleAt(const Memory& mem, uint16_t address, unsigned* length = nullptr);

}  // namespace i8085
