// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#pragma once

namespace tvtc {

enum class CaptionCommand {
    Toggle,
    Show,
    Hide,
};

constexpr bool CaptionShownAfter(bool shown, CaptionCommand command) {
    return command == CaptionCommand::Show ? true : (command == CaptionCommand::Hide ? false : !shown);
}

struct CaptionSettings {
    bool enabled = true;
    int sizePercent = 100;
    int backgroundOpacity = 60;
    int position = 7;
    int delayTenths = 0;

    void Clamp();
};

}
