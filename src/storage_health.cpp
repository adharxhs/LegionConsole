#include "storage_health.h"

#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QRegularExpression>
#include <QVariantMap>

#include <cmath>

namespace {

const QString service = QStringLiteral("org.freedesktop.UDisks2");
const QString properties = QStringLiteral("org.freedesktop.DBus.Properties");
const QString ata = QStringLiteral("org.freedesktop.UDisks2.Drive.Ata");

QDBusMessage call(const QString &path, const QString &interface, const QString &method,
                  const QVariantList &arguments = {})
{
    auto request = QDBusMessage::createMethodCall(service, path, interface, method);
    request.setArguments(arguments);
    return QDBusConnection::systemBus().call(request, QDBus::Block, 1800);
}

std::optional<quint64> counter(const QVariantMap &values, const QString &key)
{
    const auto value = values.value(key);
    // UDisks uses signed negative sentinels for unavailable ATA measurements.
    if (value.metaType().id() == QMetaType::LongLong && value.toLongLong() < 0)
        return {};
    bool valid = false;
    const auto result = value.toULongLong(&valid);
    return valid ? std::optional{result} : std::nullopt;
}

}

namespace legion {

DriveHealth readDriveHealth(const QString &deviceName)
{
    static const QRegularExpression namePattern(QStringLiteral("\\A[A-Za-z0-9_]+\\z"));
    if (!namePattern.match(deviceName).hasMatch())
        return {};

    const QDBusReply<QDBusVariant> drive = call(
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/") + deviceName, properties,
        "Get", {service + ".Block", QStringLiteral("Drive")});
    if (!drive.isValid())
        return {};
    const auto path = drive.value().variant().value<QDBusObjectPath>().path();
    if (path.isEmpty() || path == "/")
        return {};

    const QString nvmeInterface = QStringLiteral("org.freedesktop.UDisks2.NVMe.Controller");
    auto interface = nvmeInterface;
    QDBusReply<QVariantMap> reply = call(path, properties, "GetAll", {interface});
    if (!reply.isValid() || !reply.value().contains("SmartUpdated")) {
        interface = ata;
        reply = call(path, properties, "GetAll", {interface});
        if (!reply.isValid() || !reply.value().value("SmartEnabled").toBool())
            return {};
    }

    DriveHealth health;
    auto values = reply.value();
    QVariantMap options{{"auth.no_user_interaction", true}};
    if (interface == ata)
        options.insert("nowakeup", true);
    const auto update = call(path, interface, "SmartUpdate", {options});
    health.refreshFailed = update.type() != QDBusMessage::ReplyMessage;
    if (!health.refreshFailed) {
        const QDBusReply<QVariantMap> updated = call(path, properties, "GetAll", {interface});
        if (updated.isValid())
            values = updated.value();
        else
            health.refreshFailed = true;
    }
    health.sampledAt = values.value("SmartUpdated").toLongLong();
    if (health.sampledAt <= 0)
        return health;

    const auto kelvin = values.value("SmartTemperature").toDouble();
    if (std::isfinite(kelvin) && kelvin > 0)
        health.temperatureC = kelvin - 273.15;
    if (interface == nvmeInterface) {
        if (values.contains("SmartCriticalWarning")) {
            health.warnings = values.value("SmartCriticalWarning").toStringList();
            health.state = health.warnings.isEmpty() ? DriveHealth::State::NoWarning : DriveHealth::State::Warning;
        }
        health.powerOnHours = counter(values, "SmartPowerOnHours");
        const QDBusReply<QVariantMap> attributes = call(path, interface, "SmartGetAttributes", {QVariantMap{}});
        if (attributes.isValid()) {
            const auto counters = attributes.value();
            health.wearPercent = counter(counters, "percent_used");
            health.sparePercent = counter(counters, "avail_spare");
            health.bytesWritten = counter(counters, "total_data_written");
            health.bytesRead = counter(counters, "total_data_read");
            health.mediaErrors = counter(counters, "media_errors");
            health.errorLogEntries = counter(counters, "num_err_log_entries");
        }
    } else {
        if (values.contains("SmartFailing"))
            health.state = values.value("SmartFailing").toBool() ? DriveHealth::State::Warning : DriveHealth::State::NoWarning;
        if (const auto seconds = counter(values, "SmartPowerOnSeconds"))
            health.powerOnHours = *seconds / 3600;
        health.badSectors = counter(values, "SmartNumBadSectors");
    }
    return health;
}

DriveHealth simulateDriveHealth(const QString &deviceName)
{
    if (deviceName != "nvme0n1")
        return {};
    DriveHealth health;
    health.state = DriveHealth::State::NoWarning;
    health.sampledAt = QDateTime::currentSecsSinceEpoch();
    health.temperatureC = 53;
    health.wearPercent = 48;
    health.sparePercent = 100;
    health.bytesWritten = 108'120'000'000'000;
    health.bytesRead = 184'400'000'000'000;
    health.powerOnHours = 1833;
    health.mediaErrors = 0;
    health.errorLogEntries = 0;
    return health;
}

}
