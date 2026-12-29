// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace tvtc {

struct RawCaptionPes {
    std::uint64_t pts = 0;
    bool hasPts = false;
    std::vector<std::uint8_t> data;
};

struct PmtInfo {
    std::uint16_t pcrPid = 0x1FFF;
    std::uint16_t captionPid = 0x1FFF;
};

bool ParsePmtSection(const std::uint8_t* section, std::size_t size, PmtInfo& result);
std::uint64_t ReadPts(const std::uint8_t* data, std::size_t size);

class TsCaptionDemux {
public:
    void Reset(std::uint16_t pmtPid, std::uint16_t pcrPid);

    std::vector<RawCaptionPes> Feed(const std::uint8_t* packet, std::size_t size, bool& pcrUpdated, std::uint64_t& pcr90);
    std::uint16_t CaptionPid() const { return captionPid_; }
    std::uint16_t PcrPid() const { return pcrPid_; }
    std::uint32_t Epoch() const { return epoch_; }

private:
    void FeedPmtPayload(const std::uint8_t* payload, std::size_t size, bool start);
    void ApplyPmt(const std::uint8_t* section, std::size_t size);
    void StartPes(const std::uint8_t* payload, std::size_t size);
    void ContinuePes(const std::uint8_t* payload, std::size_t size, std::vector<RawCaptionPes>& out);
    void FinishPes(std::vector<RawCaptionPes>& out);

    std::uint16_t pmtPid_ = 0x1FFF;
    std::uint16_t pcrPid_ = 0x1FFF;
    std::uint16_t captionPid_ = 0x1FFF;
    std::uint32_t epoch_ = 0;

    std::vector<std::uint8_t> pmtSection_;
    std::size_t pmtExpected_ = 0;
    bool collectingPmt_ = false;

    std::vector<std::uint8_t> pes_;
    std::size_t pesExpected_ = 0;
    bool collectingPes_ = false;
    int lastCaptionCc_ = -1;
};

}
