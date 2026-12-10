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

inline QString formatPercent(double value)
{
    return QString::number(value == 0 ? 0 : value, 'f', 1) + '%';
}

inline QString formatClockTime(const QObject &window, const QDateTime &time, bool date = false,
                               bool seconds = true)
{
    const bool use24Hour = window.property(Clock24HourProperty).toBool();
    const QLocale locale;
    const auto clock = time.time();
    const int hour = use24Hour ? clock.hour() : (clock.hour() + 11) % 12 + 1;
    QString value = date ? locale.toString(time.date(), "MMM d") + ", " : QString();
    value += QString::number(hour).rightJustified(use24Hour ? 2 : 1, '0');
    value += clock.toString(seconds ? ":mm:ss" : ":mm");
    if (!use24Hour) {
        const bool afternoon = clock.hour() >= 12;
        const QString period = afternoon ? locale.pmText() : locale.amText();
        value += " " + (period.isEmpty() ? (afternoon ? QStringLiteral("PM") : QStringLiteral("AM")) : period);
    }
    return value;
}

inline QString formatSeconds(qint64 seconds)
{
    return QObject::tr("%1 s").arg(QLocale().toString(seconds));
}
