#pragma once

#include <QPen>
#include <QPainter>

#include <algorithm>
#include <QApplication>
#include <QPalette>

#include <array>
#include <cmath>

inline QPen telemetrySeriesPen(std::size_t index)
{
    struct Style {
        const char *color;
        Qt::PenStyle pattern;
    };
    constexpr std::array styles{
        Style{"#60a5fa", Qt::SolidLine},
        Style{"#fbbf61", Qt::DashLine},
        Style{"#32d9b9", Qt::DotLine},
        Style{"#ff82a7", Qt::DashDotLine},
        Style{"#c1a4fd", Qt::DashDotDotLine},
        Style{"#a7d96b", Qt::CustomDashLine}
    };
    const auto &style = styles.at(index % styles.size());
    const auto color = index == 0 ? QApplication::palette().highlight().color()
        : index < styles.size() ? QColor(style.color)
        : QColor::fromHsvF(std::fmod(index * .61803398875, 1.0), .48, .94);
    QPen pen(color, 2, style.pattern, Qt::FlatCap);
    if (style.pattern == Qt::CustomDashLine)
        pen.setDashPattern({7, 2, 2, 2});
    return pen;
}

// Reserve both ends before fitting intermediate tick labels into the available space.
inline void drawHorizontalTickLabels(QPainter &painter, const QRectF &area, int widgetWidth,
                                     const QList<QPair<double, QString>> &ticks)
{
    const auto metrics = painter.fontMetrics();
    const auto labelRect = [&](const auto &tick) {
        const int width = metrics.horizontalAdvance(tick.second) + 4;
        const auto left = std::clamp(tick.first - width / 2.0, 0.0, double(qMax(0, widgetWidth - width)));
        return QRectF(left, area.bottom() + 4, width, metrics.height());
    };
    if (ticks.isEmpty())
        return;
    auto previous = labelRect(ticks.front());
    painter.drawText(previous, Qt::AlignCenter, ticks.front().second);
    if (ticks.size() == 1)
        return;
    const auto last = labelRect(ticks.back());
    if (last.left() < previous.right() + 4)
        return;
    for (qsizetype index = 1; index < ticks.size() - 1; ++index) {
        const auto label = labelRect(ticks[index]);
        if (label.left() < previous.right() + 4 || label.right() + 4 > last.left())
            continue;
        painter.drawText(label, Qt::AlignCenter, ticks[index].second);
        previous = label;
    }
    painter.drawText(last, Qt::AlignCenter, ticks.back().second);
}

inline double roundedGraphCeiling(double maximum)
{
    if (maximum <= 0)
        return 1;
    const auto magnitude = std::pow(10.0, std::floor(std::log10(maximum)));
    for (double multiple : {1.0, 2.0, 4.0, 5.0, 8.0, 10.0})
        if (maximum <= multiple * magnitude)
            return multiple * magnitude;
    return maximum;
}
