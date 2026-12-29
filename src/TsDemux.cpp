// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#include "TsDemux.h"

#include <algorithm>

namespace tvtc {
namespace {

constexpr std::uint64_t kPtsMask = (1ULL << 33) - 1;

bool TableCrcOk(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xFFFFFFFF;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= static_cast<std::uint32_t>(data[i]) << 24;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80000000) != 0 ? (crc << 1) ^ 0x04C11DB7 : crc << 1;
        }
    }
    return crc == 0;
}

}

std::uint64_t ReadPts(const std::uint8_t* data, std::size_t size) {
    if (data == nullptr || size < 14 || (data[7] & 0x80) == 0) return 0;
    const std::uint64_t value =
        (static_cast<std::uint64_t>(data[9] & 0x0E) << 29) |
        (static_cast<std::uint64_t>(data[10]) << 22) |
        (static_cast<std::uint64_t>(data[11] & 0xFE) << 14) |
        (static_cast<std::uint64_t>(data[12]) << 7) |
        (static_cast<std::uint64_t>(data[13]) >> 1);
    return value & kPtsMask;
}

bool ParsePmtSection(const std::uint8_t* section, std::size_t size, PmtInfo& result) {
    if (section == nullptr || size < 16 || section[0] != 0x02 || (section[1] & 0x80) == 0) return false;
    const std::size_t declared = 3 + (((static_cast<std::size_t>(section[1]) & 0x0F) << 8) | section[2]);
    if (declared != size || size > 4096 || !TableCrcOk(section, size)) return false;
    const std::uint16_t pcrPid = static_cast<std::uint16_t>(((section[8] & 0x1F) << 8) | section[9]);
    const std::size_t programInfoLength = ((static_cast<std::size_t>(section[10]) & 0x0F) << 8) | section[11];
    std::size_t p = 12 + programInfoLength;
    const std::size_t end = size - 4;
    if (p > end) return false;
    std::uint16_t captionPid = 0x1FFF;
    while (p + 5 <= end) {
        const std::uint8_t streamType = section[p];
        const std::uint16_t pid = static_cast<std::uint16_t>(((section[p + 1] & 0x1F) << 8) | section[p + 2]);
        const std::size_t infoLength = ((static_cast<std::size_t>(section[p + 3]) & 0x0F) << 8) | section[p + 4];
        const std::size_t esStart = p + 5;
        const std::size_t esEnd = esStart + infoLength;
        if (esEnd > end) return false;
        if (streamType == 0x06 && captionPid == 0x1FFF) {
            std::size_t d = esStart;
            while (d + 2 <= esEnd) {
                const std::uint8_t tag = section[d];
                const std::size_t length = section[d + 1];
                const std::size_t valueStart = d + 2;
                if (valueStart + length > esEnd) return false;
                if (tag == 0xFD && length >= 2 && section[valueStart] == 0x00 && section[valueStart + 1] == 0x08) {
                    if (length < 3 || (section[valueStart + 2] & 0x03) == 0x01) {
                        captionPid = pid;
                    }
                }
                d = valueStart + length;
            }
        }
        p = esEnd;
    }
    result.pcrPid = pcrPid;
    result.captionPid = captionPid;
    return true;
}

void TsCaptionDemux::Reset(std::uint16_t pmtPid, std::uint16_t pcrPid) {
    pmtPid_ = pmtPid;
    pcrPid_ = pcrPid;
    captionPid_ = 0x1FFF;
    ++epoch_;
    pmtSection_.clear();
    pmtExpected_ = 0;
    collectingPmt_ = false;
    pes_.clear();
    pesExpected_ = 0;
    collectingPes_ = false;
    lastCaptionCc_ = -1;
}

void TsCaptionDemux::ApplyPmt(const std::uint8_t* section, std::size_t size) {
    PmtInfo info;
    if (!ParsePmtSection(section, size, info)) return;
    if (info.pcrPid != 0x1FFF) pcrPid_ = info.pcrPid;
    if (info.captionPid != captionPid_) {
        captionPid_ = info.captionPid;
        pes_.clear();
        pesExpected_ = 0;
        collectingPes_ = false;
        lastCaptionCc_ = -1;
        ++epoch_;
    }
}

void TsCaptionDemux::FeedPmtPayload(const std::uint8_t* payload, std::size_t size, bool start) {
    if (start) {
        if (size == 0) return;
        const std::size_t pointer = payload[0];
        if (1 + pointer > size) return;
        collectingPmt_ = true;
        pmtSection_.clear();
        pmtExpected_ = 0;
        payload += 1 + pointer;
        size -= 1 + pointer;
    } else if (!collectingPmt_) {
        return;
    }
    for (std::size_t i = 0; i < size; ++i) {
        pmtSection_.push_back(payload[i]);
        if (pmtSection_.size() == 3) {
            if (pmtSection_[0] != 0x02 || (pmtSection_[1] & 0x80) == 0) {
                collectingPmt_ = false;
                pmtSection_.clear();
                return;
            }
            pmtExpected_ = 3 + (((static_cast<std::size_t>(pmtSection_[1]) & 0x0F) << 8) | pmtSection_[2]);
            if (pmtExpected_ > 4096) {
                collectingPmt_ = false;
                pmtSection_.clear();
                return;
            }
        }
        if (pmtExpected_ != 0 && pmtSection_.size() >= pmtExpected_) {
            ApplyPmt(pmtSection_.data(), pmtExpected_);
            collectingPmt_ = false;
            pmtSection_.clear();
            pmtExpected_ = 0;
            return;
        }
    }
}

void TsCaptionDemux::StartPes(const std::uint8_t* payload, std::size_t size) {
    pes_.clear();
    collectingPes_ = false;
    pesExpected_ = 0;
    if (size < 6) return;
    if (!(payload[0] == 0 && payload[1] == 0 && payload[2] == 1 && payload[3] == 0xBD)) return;
    const std::size_t length = (static_cast<std::size_t>(payload[4]) << 8) | payload[5];
    if (length == 0 || length > 65535) return;
    pes_.assign(payload, payload + std::min(size, 6 + length));
    pesExpected_ = 6 + length;
    collectingPes_ = true;
}

void TsCaptionDemux::ContinuePes(const std::uint8_t* payload, std::size_t size, std::vector<RawCaptionPes>& out) {
    if (!collectingPes_) return;
    const std::size_t needed = pesExpected_ - pes_.size();
    pes_.insert(pes_.end(), payload, payload + std::min(size, needed));
    if (pes_.size() >= pesExpected_) FinishPes(out);
}

void TsCaptionDemux::FinishPes(std::vector<RawCaptionPes>& out) {
    RawCaptionPes item;
    item.data = std::move(pes_);
    item.data.resize(pesExpected_);
    item.hasPts = (item.data.size() >= 14 && (item.data[7] & 0x80) != 0);
    item.pts = ReadPts(item.data.data(), item.data.size());
    out.push_back(std::move(item));
    pes_ = {};
    pesExpected_ = 0;
    collectingPes_ = false;
}

std::vector<RawCaptionPes> TsCaptionDemux::Feed(const std::uint8_t* packet, std::size_t size, bool& pcrUpdated, std::uint64_t& pcr90) {
    pcrUpdated = false;
    std::vector<RawCaptionPes> out;
    if (packet == nullptr || size != 188 || packet[0] != 0x47) return out;
    if ((packet[1] & 0x80) != 0) return out;
    const std::uint16_t pid = static_cast<std::uint16_t>(((packet[1] & 0x1F) << 8) | packet[2]);
    const bool start = (packet[1] & 0x40) != 0;
    const int afc = (packet[3] >> 4) & 0x03;
    const int cc = packet[3] & 0x0F;
    if ((packet[3] & 0xC0) != 0 || afc == 0) return out;

    std::size_t p = 4;
    if (afc & 0x02) {
        if (p >= size) return out;
        const std::size_t adaptationLength = packet[p];
        if (p + 1 + adaptationLength > size) return out;
        if (pid == pcrPid_ && adaptationLength >= 7 && (packet[p + 1] & 0x10) != 0) {
            const std::uint8_t* pcr = packet + p + 2;
            const std::uint64_t base =
                (static_cast<std::uint64_t>(pcr[0]) << 25) |
                (static_cast<std::uint64_t>(pcr[1]) << 17) |
                (static_cast<std::uint64_t>(pcr[2]) << 9) |
                (static_cast<std::uint64_t>(pcr[3]) << 1) |
                (static_cast<std::uint64_t>(pcr[4]) >> 7);
            pcr90 = base;
            pcrUpdated = true;
        }
        p += 1 + adaptationLength;
    }
    if ((afc & 0x01) == 0 || p >= size) return out;
    const std::uint8_t* payload = packet + p;
    const std::size_t payloadSize = size - p;

    if (pid == 0x0000 || pid == pmtPid_) {
        if (pid == pmtPid_) FeedPmtPayload(payload, payloadSize, start);
        return out;
    }
    if (pid != captionPid_) return out;
    if (lastCaptionCc_ == cc) return out;
    if (lastCaptionCc_ >= 0 && cc != ((lastCaptionCc_ + 1) & 0x0F) && cc != lastCaptionCc_) {
        pes_.clear();
        pesExpected_ = 0;
        collectingPes_ = false;
    }
    lastCaptionCc_ = cc;
    if (start) {
        StartPes(payload, payloadSize);
        if (collectingPes_ && pes_.size() >= pesExpected_) FinishPes(out);
    } else {
        ContinuePes(payload, payloadSize, out);
    }
    return out;
}

}
