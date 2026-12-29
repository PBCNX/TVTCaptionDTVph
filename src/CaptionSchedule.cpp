// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#include "CaptionSchedule.h"

#include <algorithm>

namespace tvtc {
namespace {

constexpr std::uint64_t kPtsMask = (1ULL << 33) - 1;
constexpr std::int64_t kPtsModulus = 1LL << 33;
constexpr std::int64_t kLateLimit = 90000LL * 12;
constexpr std::int64_t kClockEpochThreshold = 90000LL * 60;
constexpr std::size_t kQueueLimit = 128;

std::int64_t PtsDifference(std::uint64_t now, std::uint64_t due) {
    std::int64_t value = static_cast<std::int64_t>((now - due) & kPtsMask);
    if (value >= kPtsModulus / 2) value -= kPtsModulus;
    return value;
}

}

void CaptionPtsClock::Reset() {
    decided_ = false;
    offset_ = 0;
}

std::uint64_t CaptionPtsClock::Align(std::uint64_t pts, std::uint64_t now) {
    pts &= kPtsMask;
    now &= kPtsMask;
    if (!decided_) {
        decided_ = true;
        const std::int64_t difference = PtsDifference(now, pts);
        // Some stations send caption times far behind the program clock; a gap over a minute is another clock, not a late caption.
        if (difference > kClockEpochThreshold || difference < -kClockEpochThreshold) {
            offset_ = (pts - now) & kPtsMask;
        }
    }
    return (pts - offset_) & kPtsMask;
}

void CaptionSchedule::Reset() {
    entries_.clear();
    current_ = {};
}

void CaptionSchedule::Add(std::uint64_t pts, const std::wstring& text) {
    entries_.push_back(Entry{pts & kPtsMask, text});
    while (entries_.size() > kQueueLimit) entries_.pop_front();
}

ScheduleUpdate CaptionSchedule::Advance(std::uint64_t now, int delayTenths) {
    ScheduleUpdate update;
    const std::int64_t delayTicks = static_cast<std::int64_t>(std::max(delayTenths, 0)) * 9000;
    while (!entries_.empty()) {
        const std::uint64_t due = (entries_.front().pts + static_cast<std::uint64_t>(delayTicks)) & kPtsMask;
        const std::int64_t elapsed = PtsDifference(now & kPtsMask, due);
        if (elapsed < 0) break;
        const Entry entry = entries_.front();
        entries_.pop_front();
        if (elapsed > kLateLimit) continue;
        const CaptionDisplay next = entry.text.empty() ? CaptionDisplay{} : CaptionDisplay{true, entry.text};
        if (next.visible != current_.visible || next.text != current_.text) {
            current_ = next;
            update.changed = true;
        }
    }
    update.display = current_;
    return update;
}

}
