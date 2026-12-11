#include "charging.h"
#include "charging_bus.h"
#include "fan_curve.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusMessage>
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QTimer>

#include <functional>

namespace {
QString attribute(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.read(256)).trimmed() : QString();
}

QString profileDirectory()
{
    if (attribute("/sys/class/dmi/id/product_name") != "83JC"
        || attribute("/sys/class/dmi/id/bios_version") != "PQCN26WW")
        return {};
    QDir parent("/sys/devices/platform/legion/platform-profile");
    for (const auto &entry : parent.entryList({"platform-profile-*"}, QDir::Dirs)) {
        const auto path = parent.filePath(entry);
        if (attribute(path + "/name") == "lenovo-legion")
            return path;
    }
    return {};
}

QStringList availableModes()
{
    const auto path = profileDirectory();
    if (path.isEmpty() || attribute(path + "/profile").isEmpty())
        return {};
    const auto choices = attribute(path + "/choices").split(' ');
    QDir supplies("/sys/class/power_supply");
    bool mains = false;
    for (const auto &supply : supplies.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto base = supplies.filePath(supply);
        if (attribute(base + "/type") == "Mains" && attribute(base + "/online") == "1")
            mains = true;
    }
    QStringList result;
    for (const auto mode : {"low-power", "balanced", "performance", "custom"}) {
        if (choices.contains(mode) && (mains || QString(mode) == "low-power" || QString(mode) == "balanced"))
            result.append(mode);
    }
    return result;
}
}

class HardwareService final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.adharxhs.LegionConsole.Hardware1")

public slots:
    Q_SCRIPTABLE QString ConservationCapability() const
    {
        return charging_.capability();
    }

    Q_SCRIPTABLE QString SetConservationMode(bool enabled)
    {
        const auto capability = charging_.capability();
        if (capability != "available")
            return capability;
        return authorize(QStringLiteral("io.github.adharxhs.LegionConsole.set-conservation"),
                         [this, enabled] { return charging_.setConservationMode(enabled); });
    }

    Q_SCRIPTABLE QStringList ProfileChoices() const { return availableModes(); }

    Q_SCRIPTABLE QString SetPowerProfile(const QString &expected, const QString &mode)
    {
        if (!availableModes().contains(mode))
            return QStringLiteral("control-unavailable");
        return authorize(QStringLiteral("io.github.adharxhs.LegionConsole.set-power-profile"), [expected, mode] {
            const auto directory = profileDirectory();
            if (directory.isEmpty() || !availableModes().contains(mode))
                return QStringLiteral("control-unavailable");
            const auto path = directory + "/profile";
            if (attribute(path) != expected)
                return QStringLiteral("profile-changed");
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::ExistingOnly | QIODevice::Unbuffered))
                return QStringLiteral("write-rejected");
            const auto bytes = mode.toLatin1() + '\n';
            const auto count = file.write(bytes);
            file.close();
            const auto actual = attribute(path);
            if (count == bytes.size() && actual == mode)
                return QStringLiteral("confirmed");
            return actual == expected ? QStringLiteral("write-rejected") : QStringLiteral("unknown-outcome");
        });
    }

    Q_SCRIPTABLE QString FanCurveCapability() const
    {
        return QString::fromLatin1(legion::fanCurveCapability());
    }

    Q_SCRIPTABLE QString SetFanCurve(const QList<int> &fields)
    {
        constexpr int width = 5;
        if (fields.isEmpty() || fields.size() > 16 * width || fields.size() % width)
            return QStringLiteral("invalid-target");
        std::vector<legion::FanTarget> targets;
        for (qsizetype i = 0; i < fields.size(); i += width)
            targets.push_back({fields[i], fields[i+1], fields[i+2], fields[i+3], fields[i+4]});
        const auto capability = FanCurveCapability();
        if (capability != "available")
            return capability;
        return authorize(QStringLiteral("io.github.adharxhs.LegionConsole.set-fan-target"), [targets] {
            return QString::fromLatin1(legion::setFanTargets(targets));
        });
    }

    Q_SCRIPTABLE QString SetSharedFanCurve(int expectedTemperature, int temperature,
                                          const QList<int> &fields)
    {
        return applySharedFanCurve(expectedTemperature, temperature, fields, false);
    }

    Q_SCRIPTABLE QString SetSharedFanCurveSpaced(int expectedTemperature, int temperature,
                                                const QList<int> &fields)
    {
        return applySharedFanCurve(expectedTemperature, temperature, fields, true);
    }

    Q_SCRIPTABLE QString SetSharedFanCurveWithFirstTarget(int expectedTemperature, int temperature,
                                                        int expectedPwm, int rpm, const QList<int> &fields)
    {
        if (expectedPwm < 0 || expectedPwm > 255 || rpm < 0 || rpm > legion::loqStockFanCeilings[0] || rpm % 100)
            return QStringLiteral("invalid-target");
        return applySharedFanCurve(expectedTemperature, temperature, fields, true,
                                   legion::FanTarget{0, 0, expectedPwm, expectedTemperature, rpm});
    }

    Q_SCRIPTABLE QString RestorePreviousFanCurve()
    {
        const auto caller = calledFromDBus() ? message().service() : QString();
        if (!recovery_ || recovery_->caller != caller)
            return QStringLiteral("recovery-unavailable");
        return authorize(QStringLiteral("io.github.adharxhs.LegionConsole.set-fan-target"),
                         [this, caller] {
            if (!recovery_ || recovery_->caller != caller)
                return QStringLiteral("recovery-unavailable");
            auto recovery = std::exchange(recovery_, std::nullopt);
            return QString::fromLatin1(legion::restoreSharedFanTargets(recovery->before, recovery->after));
        });
    }

    Q_SCRIPTABLE QString SetFanTarget(int point, int fan, int currentPwm, int temperature, int rpm)
    {
        if (point < 1 || point > 8 || fan < 0 || fan > 1 || currentPwm < 0 || currentPwm > 255
            || temperature < 0 || temperature > 127 || rpm < 0 || rpm > 10000 || rpm % 100 != 0)
            return QStringLiteral("invalid-target");
        const auto capability = FanCurveCapability();
        if (capability != "available")
            return capability;
        const legion::FanTarget target{point, fan, currentPwm, temperature, rpm};
        return authorize(QStringLiteral("io.github.adharxhs.LegionConsole.set-fan-target"), [target] {
            return QString::fromLatin1(legion::setFanTarget(target));
        });
    }

private:
    QString applySharedFanCurve(int expectedTemperature, int temperature, const QList<int> &fields, bool spaced,
                                std::optional<legion::FanTarget> firstTarget = {})
    {
        constexpr int width = 3;
        if (fields.isEmpty() || fields.size() > 8 * width || fields.size() % width ||
            expectedTemperature < 0 || expectedTemperature > 127 || temperature < 0 || temperature > 127)
            return QStringLiteral("invalid-target");
        std::vector<legion::FanTarget> targets;
        for (qsizetype i = 0; i < fields.size(); i += width)
            targets.push_back({int(i / width + 1), 0, fields[i], fields[i + 1], fields[i + 2]});
        const auto caller = calledFromDBus() ? message().service() : QString();
        return authorize(QStringLiteral("io.github.adharxhs.LegionConsole.set-fan-target"),
                         [this, expectedTemperature, temperature, targets, spaced, firstTarget, caller] {
            recovery_.reset();
            std::vector<legion::FanCurvePoint> before;
            const auto result = legion::setSharedFanCurve(expectedTemperature, temperature, targets, "/", spaced,
                                                          firstTarget, &before);
            if (result == "partial-application" && firstTarget) {
                auto after = legion::readFanCurve();
                if (legion::canRestoreSharedFanTargets(before, after)) {
                    recovery_ = FanRecovery{caller, std::move(before), std::move(after)};
                    return QStringLiteral("partial-recovery-available");
                }
            }
            return QString::fromLatin1(result);
        });
    }

    QString authorize(const QString &action, std::function<QString()> operation)
    {
        if (!calledFromDBus() || !message().service().startsWith(':'))
            return QStringLiteral("denied");
        if (authorizing_)
            return QStringLiteral("busy");

        const auto request = message();
        const auto bus = connection();
        setDelayedReply(true);
        authorizing_ = true;

        auto *authorization = new QProcess(this);
        authorization->setProgram(QStringLiteral("/usr/bin/pkcheck"));
        auto arguments = QStringList{QStringLiteral("--action-id"),
            action, QStringLiteral("--system-bus-name"), request.service()};
        if (request.isInteractiveAuthorizationAllowed())
            arguments.append(QStringLiteral("--allow-user-interaction"));
        authorization->setArguments(arguments);
        authorization->setStandardOutputFile(QProcess::nullDevice());
        authorization->setStandardErrorFile(QProcess::nullDevice());

        auto *timeout = new QTimer(authorization);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, authorization, &QProcess::kill);
        const auto reply = [this, authorization, timeout, request, bus](const QString &status) {
            timeout->stop();
            authorizing_ = false;
            authorization->deleteLater();
            bus.send(request.createReply(QVariantList{status}));
        };
        connect(authorization, &QProcess::errorOccurred, authorization, [reply](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                reply(QStringLiteral("authorization-unavailable"));
        });
        connect(authorization, &QProcess::finished, authorization,
                [timeout, request, bus, operation = std::move(operation), reply](int code, QProcess::ExitStatus exit) {
            if (!timeout->isActive()) {
                reply(QStringLiteral("authorization-timeout"));
            } else if (exit != QProcess::NormalExit) {
                reply(QStringLiteral("authorization-unavailable"));
            } else if (code == 0) {
                const auto connected = bus.interface()->isServiceRegistered(request.service());
                reply(connected.isValid() && connected.value()
                          ? operation() : QStringLiteral("denied"));
            } else if (code == 1 || code == 2 || code == 3) {
                reply(QStringLiteral("denied"));
            } else {
                reply(QStringLiteral("authorization-unavailable"));
            }
        });
        timeout->start(90000);
        authorization->start();
        return {};
    }

    struct FanRecovery {
        QString caller;
        std::vector<legion::FanCurvePoint> before;
        std::vector<legion::FanCurvePoint> after;
    };
    std::optional<FanRecovery> recovery_;
    legion::Charging charging_;
    bool authorizing_ = false;
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    auto bus = QDBusConnection::systemBus();
    HardwareService service;
    if (!bus.isConnected() || !bus.registerObject(legion::chargingBus::path, &service,
                                                  QDBusConnection::ExportScriptableSlots)
        || !bus.registerService(legion::chargingBus::name)) {
        qCritical("Could not register the Legion Console hardware service");
        return 1;
    }
    return app.exec();
}

#include "service.moc"
