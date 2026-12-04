#pragma once

#include <QDateTime>
#include <QLocale>
#include <QObject>
#include <QVariant>

inline constexpr char Clock24HourProperty[] = "clock24Hour";

inline QString formatNumber(double value)
{
    auto text = QString::number(value, 'f', 2);
    if (text.contains('.')) {
        while (text.endsWith('0'))
            text.chop(1);
        if (text.endsWith('.'))
            text.chop(1);
    }
    return text == "-0" ? QStringLiteral("0") : text;
}

inline QString formatClockTime(const QObject &window, const QDateTime &time, bool date = false,
                               bool seconds = true)
{
    const bool use24Hour = window.property(Clock24HourProperty).toBool();
    QString pattern = date ? QStringLiteral("MMM d, ") : QString();
    pattern += use24Hour ? QStringLiteral("HH:mm") : QStringLiteral("h:mm");
    if (seconds)
        pattern += QStringLiteral(":ss");
    if (!use24Hour)
        pattern += QStringLiteral(" AP");
    return QLocale().toString(time, pattern);
}

inline QString formatSeconds(qint64 seconds)
{
    return QObject::tr("%1 s").arg(QLocale().toString(seconds));
}
