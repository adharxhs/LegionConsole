#pragma once

#include <QPen>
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
