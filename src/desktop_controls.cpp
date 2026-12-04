#include "desktop_controls.h"
#include "ui_format.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace legion {
namespace {

std::optional<QByteArray> command(const QString &program, const QStringList &arguments)
{
    const auto path = QStandardPaths::findExecutable(program);
    if (path.isEmpty())
        return std::nullopt;
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    process.setProcessEnvironment(environment);
    process.start(path, arguments);
    if (!process.waitForStarted(300) || !process.waitForFinished(1200)) {
        process.kill();
        process.waitForFinished(300);
        return std::nullopt;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return std::nullopt;
    return process.readAllStandardOutput();
}

struct BrightnessEndpoint {
    QDBusConnection bus;
    const char *service;
    const char *path;
    const char *interface;
    const char *read;
    const char *max;
    const char *write;

    QDBusMessage call(const char *method, const QVariantList &arguments = {}) const
    {
        auto msg = QDBusMessage::createMethodCall(service, path, interface, method);
        msg.setArguments(arguments);
        return bus.call(msg, QDBus::Block, 700);
    }
};

DesktopResult brightness(DesktopControl device, DesktopAction action, int value)
{
    const bool screen = device == DesktopControl::ScreenBrightness;
    const BrightnessEndpoint kde{
        QDBusConnection::sessionBus(), "org.kde.Solid.PowerManagement",
        "/org/kde/Solid/PowerManagement/Actions/BrightnessControl",
        "org.kde.Solid.PowerManagement.Actions.BrightnessControl",
        "brightness", "brightnessMax", "setBrightnessSilent"
    };
    const BrightnessEndpoint upower{
        QDBusConnection::systemBus(), "org.freedesktop.UPower", "/org/freedesktop/UPower/KbdBacklight",
        "org.freedesktop.UPower.KbdBacklight", "GetBrightness", "GetMaxBrightness", "SetBrightness"
    };
    const auto &endpoint = screen ? kde : upower;
    const QDBusReply<int> maximum = endpoint.call(endpoint.max);
    const QDBusReply<int> current = endpoint.call(endpoint.read);
    const QDBusReply<int> safeMinimum = screen ? endpoint.call("knownSafeBrightnessMin") : QDBusMessage{};
    if (!maximum.isValid() || maximum.value() <= 0 || !current.isValid()
        || current.value() < 0 || current.value() > maximum.value()
        || (screen && !safeMinimum.isValid()))
        return {};

    const int minimum = screen ? std::max(1, safeMinimum.value()) : 0;
    if (minimum > maximum.value())
        return {};
    const auto displayValue = [&](int raw) {
        return screen ? qRound(100.0 * raw / maximum.value()) : raw;
    };
    const auto displayMinimum = screen ? int(std::ceil(100.0 * minimum / maximum.value())) : minimum;
    auto level = DesktopLevel{displayValue(current.value()), displayMinimum, screen ? 100 : maximum.value(), {}};
    if (action == DesktopAction::Read)
        return {level, DesktopOutcome::Read};
    if (action != DesktopAction::SetLevel || value < level.minimum || value > level.maximum)
        return {level, DesktopOutcome::Rejected};

    const int rawTarget = screen ? qRound(value / 100.0 * maximum.value()) : value;
    const QDBusReply<void> changed = endpoint.call(endpoint.write, {rawTarget});
    const QDBusReply<int> confirmed = endpoint.call(endpoint.read);
    if (!confirmed.isValid() || confirmed.value() < 0 || confirmed.value() > maximum.value())
        return {{}, DesktopOutcome::Unconfirmed};
    level.value = displayValue(confirmed.value());
    if (!changed.isValid())
        return {level, confirmed.value() == current.value() ? DesktopOutcome::Rejected : DesktopOutcome::Unconfirmed};
    return {level, level.value == value ? DesktopOutcome::Confirmed : DesktopOutcome::Unconfirmed};
}

}

std::optional<DesktopLevel> parseWirePlumberVolume(const QString &output)
{
    static const QRegularExpression volume(QStringLiteral(R"(^Volume: ([0-9]+(?:\.[0-9]+)?)( \[MUTED\])?$)"));
    const auto match = volume.match(output.trimmed());
    if (!match.hasMatch())
        return std::nullopt;
    bool parsed = false;
    const double scale = match.captured(1).toDouble(&parsed);
    if (!parsed || !std::isfinite(scale) || scale < 0 || scale > 100)
        return std::nullopt;
    return DesktopLevel{qRound(scale * 100), 0, 100, !match.captured(2).isEmpty()};
}

DesktopResult desktopControl(DesktopControl device, DesktopAction action, int value)
{
    if (device == DesktopControl::ScreenBrightness || device == DesktopControl::KeyboardBrightness)
        return brightness(device, action, value);

    const auto target = device == DesktopControl::Output ? QStringLiteral("@DEFAULT_AUDIO_SINK@")
                                                        : QStringLiteral("@DEFAULT_AUDIO_SOURCE@");
    const auto read = [&]() -> std::optional<DesktopLevel> {
        const auto result = command(QStringLiteral("wpctl"), {QStringLiteral("get-volume"), target});
        return result ? parseWirePlumberVolume(QString::fromUtf8(*result)) : std::nullopt;
    };

    const auto before = read();
    if (!before)
        return {};
    if (action == DesktopAction::Read)
        return {before, DesktopOutcome::Read};
    if ((action == DesktopAction::SetLevel && (value < 0 || value > 100))
        || (action == DesktopAction::SetMuted && value != 0 && value != 1))
        return {before, DesktopOutcome::Rejected};

    const bool changingLevel = action == DesktopAction::SetLevel;
    const auto changed = command(QStringLiteral("wpctl"), {
        changingLevel ? QStringLiteral("set-volume") : QStringLiteral("set-mute"),
        target, changingLevel ? QString::number(value) + '%' : QString::number(value)
    });
    const auto after = read();
    if (!after)
        return {{}, DesktopOutcome::Unconfirmed};
    if (!changed)
        return {after, DesktopOutcome::Rejected};
    const bool matched = changingLevel ? after->value == value : after->muted == bool(value);
    return {after, matched ? DesktopOutcome::Confirmed : DesktopOutcome::Unconfirmed};
}

QStringList displayModes()
{
    const auto output = command(QStringLiteral("kscreen-doctor"), {QStringLiteral("-j")});
    if (!output)
        return {};
    const auto outputs = QJsonDocument::fromJson(*output).object().value("outputs").toArray();
    QStringList lines;
    for (const auto &entry : outputs) {
        const auto screen = entry.toObject();
        if (!screen.value("connected").toBool())
            continue;

        QStringList modes;
        const auto current = screen.value("currentModeId").toString();
        for (const auto &entry : screen.value("modes").toArray()) {
            const auto mode = entry.toObject();
            const auto size = mode.value("size").toObject();
            const auto width = size.value("width").toInt();
            const auto height = size.value("height").toInt();
            const auto hz = mode.value("refreshRate").toDouble();
            if (width <= 0 || height <= 0 || hz <= 0)
                continue;
            auto text = QStringLiteral("%1 × %2 · %3 Hz").arg(width).arg(height).arg(formatNumber(hz));
            if (screen.value("enabled").toBool() && mode.value("id").toString() == current)
                text += QObject::tr(" (current)");
            modes.append(text);
        }
        if (!modes.isEmpty())
            lines.append(QStringLiteral("%1\n%2").arg(screen.value("name").toString(), modes.join('\n')));
    }
    return lines;
}

}
