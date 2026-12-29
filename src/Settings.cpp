// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#include "Settings.h"

#include <algorithm>

namespace tvtc {

void CaptionSettings::Clamp() {
    sizePercent = std::clamp(sizePercent, 50, 200);
    backgroundOpacity = std::clamp(backgroundOpacity, 0, 100);
    position = std::clamp(position, 0, 8);
    delayTenths = std::clamp(delayTenths, 0, 100);
}

}
