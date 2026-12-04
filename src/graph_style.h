#pragma once

#include <QPalette>
#include <QPen>

#include <array>

inline QPen telemetrySeriesPen(const QPalette &palette, std::size_t index)
{
    struct Style {
        const char *dark;
        const char *light;
        Qt::PenStyle pattern;
    };
    constexpr std::array styles{
        Style{"#60a5fa", "#416786", Qt::SolidLine},
        Style{"#fbbf61", "#8d592f", Qt::DashLine},
        Style{"#32d9b9", "#367267", Qt::DotLine},
        Style{"#ff82a7", "#97546a", Qt::DashDotLine},
        Style{"#c1a4fd", "#705e8c", Qt::DashDotDotLine},
        Style{"#a7d96b", "#61703f", Qt::CustomDashLine}
    };
    const auto &style = styles.at(index % styles.size());
    const bool dark = palette.color(QPalette::Window).lightness() < 128;
    QPen pen(QColor(dark ? style.dark : style.light), 2, style.pattern, Qt::FlatCap);
    if (style.pattern == Qt::CustomDashLine)
        pen.setDashPattern({7, 2, 2, 2});
    return pen;
}
