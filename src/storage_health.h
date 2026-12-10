#pragma once

#include <QStringList>
#include <QtTypes>

#include <optional>

namespace legion {

struct DriveHealth {
    enum class State { Unavailable, NoWarning, Warning };
    State state = State::Unavailable;
    QStringList warnings;
    qint64 sampledAt = 0;
    std::optional<double> temperatureC;
    std::optional<quint64> wearPercent, sparePercent, bytesWritten, bytesRead;
    std::optional<quint64> powerOnHours, mediaErrors, errorLogEntries, badSectors;
    bool refreshFailed = false;
};

DriveHealth readDriveHealth(const QString &deviceName);
DriveHealth simulateDriveHealth(const QString &deviceName);

}
