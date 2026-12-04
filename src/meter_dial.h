#pragma once

#include <QPainter>
#include <QWidget>

#include <algorithm>
#include <optional>

class MeterDial final : public QWidget {
public:
    void setFraction(std::optional<double> value)
    {
        fraction_ = value;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const double diameter = std::min(width() - 10.0, (height() - 8.0) / 0.82);
        if (diameter <= 0)
            return;
        const QRectF arc((width() - diameter) / 2, (height() - diameter * 0.75) / 2, diameter, diameter);
        constexpr int start = 210 * 16;
        constexpr int span = -240 * 16;
        const auto palette = window()->palette();
        painter.setPen(QPen(palette.color(QPalette::Mid), 5, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(arc, start, span);
        if (fraction_ && *fraction_ > 0) {
            painter.setPen(QPen(palette.color(QPalette::Highlight), 5, Qt::SolidLine, Qt::RoundCap));
            painter.drawArc(arc, start, qRound(span * std::clamp(*fraction_, 0.0, 1.0)));
        }
    }

private:
    std::optional<double> fraction_;
};
