// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>

namespace tvtc {

struct CaptionDisplay {
    bool visible = false;
    std::wstring text;
};

struct ScheduleUpdate {
    bool changed = false;
    CaptionDisplay display;
};

class CaptionPtsClock {
public:
    void Reset();
    std::uint64_t Align(std::uint64_t pts, std::uint64_t now);

private:
    bool decided_ = false;
    std::uint64_t offset_ = 0;
};

class CaptionSchedule {
public:
    void Reset();
    void Add(std::uint64_t pts, const std::wstring& text);
    ScheduleUpdate Advance(std::uint64_t now, int delayTenths);
    std::size_t Pending() const { return entries_.size(); }

private:
    struct Entry {
        std::uint64_t pts = 0;
        std::wstring text;
    };

    std::deque<Entry> entries_;
    CaptionDisplay current_;
};

}
