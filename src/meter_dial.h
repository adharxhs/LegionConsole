#pragma once

#include <QLabel>
#include <QPainter>
#include <QResizeEvent>
#include <QWidget>

#include <algorithm>
#include <optional>

class MeterDial final : public QWidget {
public:
    explicit MeterDial(int minimumHeight = 88, int maximumHeight = 176)
        : minimumHeight_(minimumHeight), maximumHeight_(maximumHeight)
    {
        setFixedHeight(minimumHeight_);
        value_.setText(QStringLiteral("—"));
        value_.setAlignment(Qt::AlignCenter);
        value_.setTextFormat(Qt::PlainText);
        value_.setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    QLabel *valueLabel() { return &value_; }

    void setReading(const QString &text, std::optional<double> value)
    {
        value_.setText(text);
        value_.setAccessibleDescription(text);
        fitValue();
        setFraction(value);
    }

    void setFraction(std::optional<double> value)
    {
        fraction_ = value;
        update();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        const int desired = std::clamp(qRound(width() * .48), minimumHeight_, maximumHeight_);
        if (minimumHeight() != desired)
            setFixedHeight(desired);
        fitValue();
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto arc = arcRect();
        if (arc.isEmpty())
            return;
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
    QRectF arcRect() const
    {
        const double diameter = std::max(0.0, std::min(width() - 10.0, (height() - 8.0) / .78));
        return {(width() - diameter) / 2, (height() - diameter * .75) / 2, diameter, diameter};
    }

    void fitValue()
    {
        const auto arc = arcRect();
        const int limit = qMax(1, qRound(arc.width() * .72));
        auto font = value_.font();
        font.setBold(true);
        font.setPixelSize(std::clamp(qRound(arc.width() * .23), 11, 42));
        const int natural = QFontMetrics(font).horizontalAdvance(value_.text());
        if (natural > limit)
            font.setPixelSize(qMax(8, font.pixelSize() * limit / natural));
        value_.setFont(font);
        const int lineHeight = QFontMetrics(font).height();
        const int y = qRound(arc.y() + arc.height() * .60 - lineHeight / 2.0);
        value_.setGeometry((width() - limit) / 2, y, limit, lineHeight);
    }

    int minimumHeight_;
    int maximumHeight_;
    QLabel value_{this};
    std::optional<double> fraction_;
};
