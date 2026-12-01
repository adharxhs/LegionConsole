#pragma once

#include <QString>
#include <QStringList>
#include <optional>

namespace legion {

enum class DesktopControl { Output, Microphone, ScreenBrightness, KeyboardBrightness };
enum class DesktopAction { Read, SetLevel, SetMuted };
enum class DesktopOutcome { Unavailable, Read, Confirmed, Rejected, Unconfirmed };

struct DesktopLevel {
    int value;
    int minimum;
    int maximum;
    std::optional<bool> muted;
};

struct DesktopResult {
    std::optional<DesktopLevel> level;
    DesktopOutcome outcome = DesktopOutcome::Unavailable;
};

std::optional<DesktopLevel> parseWirePlumberVolume(const QString &output);
DesktopResult desktopControl(DesktopControl device, DesktopAction action = DesktopAction::Read, int value = 0);
QStringList displayModes();

}
