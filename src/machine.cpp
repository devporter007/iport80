/*
 * iPort80 - Intel 8085 Microprocessor Emulator
 * Copyright (C) 2024 devporter007
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#include "machine.hpp"

#include <algorithm>

namespace i8085 {

void Machine::schedule(const ScheduledEvent& ev) {
    // Keep [next_, end) sorted by time, stable for equal timestamps.
    auto pos = std::upper_bound(events_.begin() + static_cast<std::ptrdiff_t>(next_), events_.end(), ev.at,
                                [](uint64_t t, const ScheduledEvent& e) { return t < e.at; });
    events_.insert(pos, ev);
}

void Machine::applyDue() {
    while (next_ < events_.size() && events_[next_].at <= cpu.tStates) {
        const ScheduledEvent& ev = events_[next_++];
        switch (ev.kind) {
            case ScheduledEvent::Kind::Raise: cpu.raise(ev.line, ev.vector); break;
            case ScheduledEvent::Kind::Lower: cpu.lower(ev.line); break;
            case ScheduledEvent::Kind::Sid: cpu.sid = ev.level; break;
        }
    }
}

bool Machine::finished() const {
    return cpu.halted && !cpu.pendingInterrupt() && next_ >= events_.size();
}

bool Machine::step(CPU::StepResult* result) {
    applyDue();
    if (cpu.halted && !cpu.pendingInterrupt()) {
        if (next_ >= events_.size()) return false;
        uint64_t target = events_[next_].at;
        CPU::StepResult r;
        r.kind = CPU::StepKind::HaltIdle;
        r.pc = cpu.pc;
        if (target > cpu.tStates) {
            r.tStates = static_cast<unsigned>(std::min<uint64_t>(target - cpu.tStates, 0xFFFFFFFFULL));
            cpu.idle(target - cpu.tStates);
        }
        applyDue();
        if (result) *result = r;
        return true;
    }
    CPU::StepResult r = cpu.step();
    if (result) *result = r;
    return true;
}

}  // namespace i8085
