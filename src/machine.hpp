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
#include <vector>

#include "cpu8085.hpp"

namespace i8085 {

// Something that happens to the CPU's input pins at a given T-state.
struct ScheduledEvent {
    enum class Kind { Raise, Lower, Sid };
    uint64_t at = 0;
    Kind kind = Kind::Raise;
    Line line = Line::TRAP;
    std::vector<uint8_t> vector;   // INTR only: bytes supplied during INTA
    bool level = false;            // SID only
};

// A CPU plus a timeline of external pin events. Events are applied at the first
// instruction boundary at or after their T-state, which is where the 8085
// samples its interrupt inputs. While the CPU is HLTed the clock is
// fast-forwarded to the next event, and the halt time is accounted for.
class Machine {
public:
    CPU cpu;

    explicit Machine(Config cfg = {}) : cpu(cfg) {}

    void schedule(const ScheduledEvent& ev);
    const std::vector<ScheduledEvent>& events() const { return events_; }
    size_t pendingEvents() const { return events_.size() - next_; }
    void clearEvents() { events_.clear(); next_ = 0; }

    // True once the CPU is halted and nothing (now or in the future) can wake it.
    bool finished() const;

    // One step: an instruction, an interrupt response, or a halt fast-forward.
    // Returns false (and does nothing) if finished().
    bool step(CPU::StepResult* result = nullptr);

private:
    void applyDue();
    std::vector<ScheduledEvent> events_;
    size_t next_ = 0;
};

}  // namespace i8085
