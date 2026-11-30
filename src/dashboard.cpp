#include "dashboard.h"

#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <deque>

namespace {

QLabel *label(const QString &text, const char *style)
{
    auto *widget = new QLabel(text);
    widget->setObjectName(QLatin1String(style));
    widget->setTextFormat(Qt::PlainText);
    return widget;
}

QLabel *reading(const QString &name, const char *style = "reading")
{
    auto *widget = label(QObject::tr("Waiting"), style);
    widget->setAccessibleName(name);
    widget->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    return widget;
}

QVBoxLayout *panel()
{
    auto *frame = new QFrame;
    frame->setObjectName("panel");
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(10);
    return layout;
}

void addRow(QVBoxLayout &panel, const QString &name, QLabel *value)
{
    auto *row = new QHBoxLayout;
    row->addWidget(label(name, "secondary"));
    row->addStretch();
    row->addWidget(value);
    panel.addLayout(row);
}

QString format(legion::Reading value, const QString &unit)
{
    using enum legion::Status;
    switch (value.status) {
    case Available:
        return QString::number(value.value, 'g', 4) + unit;
    case Missing:
        return QObject::tr("Unavailable");
    case Unsupported:
        return QObject::tr("Unsupported");
    case Stale:
        return QObject::tr("%1%2 (stale)").arg(value.value, 0, 'g', 4).arg(unit);
    }
    return {};
}

}

class CpuActivityChart final : public QWidget {
public:
    CpuActivityChart()
    {
        setMinimumHeight(112);
        setAccessibleName(tr("Recent CPU usage chart"));
    }

    void append(legion::Reading value)
    {
        if (samples_.size() == capacity)
            samples_.pop_front();
        samples_.push_back(value);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF area = QRectF(rect()).adjusted(3, 5, -42, -6);
        const QColor accent("#6bdccd");
        const auto scale = [&](double value) { return area.bottom() - value * area.height() / 100; };

        for (int value : {0, 50, 100}) {
            const auto y = scale(value);
            painter.setPen(QColor("#314049"));
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(QColor("#a3b5c0"));
            painter.drawText(QRectF(area.right() + 8, y - 9, 35, 18),
                             Qt::AlignVCenter | Qt::AlignRight, QString::number(value) + "%");
        }

        painter.setPen(QPen(accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPointF previous;
        bool connected = false;
        for (std::size_t index = 0; index < samples_.size(); ++index) {
            const auto sample = samples_[index];
            if (sample.status != legion::Status::Available) {
                connected = false;
                continue;
            }
            const auto x = area.left() + area.width() * (capacity - samples_.size() + index) / (capacity - 1);
            const QPointF point(x, scale(std::clamp(sample.value, 0.0, 100.0)));
            if (connected)
                painter.drawLine(previous, point);
            else
                painter.drawPoint(point);
            previous = point;
            connected = true;
        }
    }

private:
    static constexpr std::size_t capacity = 60;
    std::deque<legion::Reading> samples_;
};

Dashboard::Dashboard(const QString &source, QWidget *parent)
    : QWidget(parent)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll);

    auto *content = new QWidget;
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(24, 22, 24, 24);
    layout->setSpacing(16);
    scroll->setWidget(content);

    auto *header = new QVBoxLayout;
    header->setSpacing(4);
    header->addWidget(label(tr("System monitor"), "heading"));
    header->addWidget(label(source, "secondary"));
    layout->addLayout(header);

    auto *grid = new QGridLayout;
    grid->setSpacing(14);
    grid->setColumnStretch(0, 3);
    grid->setColumnStretch(1, 2);
    layout->addLayout(grid);

    auto *activity = panel();
    activity->addWidget(label(tr("CPU activity"), "panelTitle"));
    values_[legion::CpuUsage] = reading(tr("CPU usage"), "heroReading");
    activity->addWidget(values_[legion::CpuUsage]);
    activity_ = new CpuActivityChart;
    activity->addWidget(activity_, 1);
    grid->addWidget(activity->parentWidget(), 0, 0);

    auto *power = panel();
    power->addWidget(label(tr("Power"), "panelTitle"));
    power->addWidget(label(tr("Battery charge"), "secondary"));
    values_[legion::Battery] = reading(tr("Battery charge"), "batteryReading");
    power->addWidget(values_[legion::Battery]);
    power->addStretch();
    profile_ = reading(tr("Power profile"));
    conservation_ = reading(tr("Battery conservation"));
    addRow(*power, tr("Power profile"), profile_);
    addRow(*power, tr("Conservation"), conservation_);
    grid->addWidget(power->parentWidget(), 0, 1);

    auto *thermals = panel();
    thermals->addWidget(label(tr("Thermals"), "panelTitle"));
    values_[legion::CpuTemperature] = reading(tr("CPU temperature"), "thermalReading");
    addRow(*thermals, tr("CPU temperature"), values_[legion::CpuTemperature]);
    constexpr std::array fans{legion::FanSpeed, legion::SecondFanSpeed, legion::ThirdFanSpeed};
    for (std::size_t index = 0; index < fans.size(); ++index) {
        const auto name = tr("Fan %1").arg(index + 1);
        values_[fans[index]] = reading(name);
        addRow(*thermals, name, values_[fans[index]]);
    }
    grid->addWidget(thermals->parentWidget(), 1, 0);

    auto *graphics = panel();
    graphics->addWidget(label(tr("Graphics usage"), "panelTitle"));
    values_[legion::IntegratedGpuUsage] = reading(tr("Integrated GPU usage"));
    values_[legion::GpuUsage] = reading(tr("Discrete GPU usage"));
    addRow(*graphics, tr("Integrated GPU"), values_[legion::IntegratedGpuUsage]);
    addRow(*graphics, tr("Discrete GPU"), values_[legion::GpuUsage]);
    graphics->addStretch();
    grid->addWidget(graphics->parentWidget(), 1, 1);
    layout->addStretch();
}

void Dashboard::updateReadings(const legion::Snapshot &snapshot)
{
    const std::array<QString, legion::MetricCount> units{"%", "%", "%", " °C", " RPM", "%", " RPM", " RPM"};
    for (std::size_t i = 0; i < values_.size(); ++i)
        values_[i]->setText(format(snapshot[i], units[i]));
    activity_->append(snapshot[legion::CpuUsage]);
}

void Dashboard::updatePower(const QString &profile, const QString &conservation)
{
    profile_->setText(profile);
    conservation_->setText(conservation);
}

void applyConsoleTheme(QWidget &window)
{
    QPalette palette = window.palette();
    palette.setColor(QPalette::Window, QColor("#10181f"));
    palette.setColor(QPalette::WindowText, QColor("#e9f1f5"));
    palette.setColor(QPalette::Base, QColor("#151f27"));
    palette.setColor(QPalette::Text, QColor("#e9f1f5"));
    palette.setColor(QPalette::Button, QColor("#1c2a34"));
    palette.setColor(QPalette::ButtonText, QColor("#e9f1f5"));
    palette.setColor(QPalette::Highlight, QColor("#6bdccd"));
    palette.setColor(QPalette::HighlightedText, QColor("#10181f"));
    window.setPalette(palette);

    window.setStyleSheet(R"(
        QWidget { color: #e9f1f5; }
        QMainWindow, QTabWidget::pane, QScrollArea > QWidget > QWidget { background: #10181f; }
        QTabWidget::pane { border: 0; border-top: 1px solid #314049; }
        QTabBar { qproperty-drawBase: 0; }
        QTabBar::tab {
            color: #aabcc8; background: #10181f; border-bottom: 2px solid transparent;
            padding: 12px 19px;
        }
        QTabBar::tab:selected { color: #86e5d8; border-bottom-color: #6bdccd; }
        QTabBar::tab:!selected:hover { background: #1b2832; color: #e9f1f5; }
        QTabBar::tab:focus { background: #223541; }
        QFrame#panel { background: #1a252e; border: 1px solid #314049; border-radius: 12px; }
        QLabel#heading { font-size: 26pt; font-weight: 700; }
        QLabel#panelTitle { font-size: 13pt; font-weight: 650; }
        QLabel#secondary { color: #aabcc8; }
        QLabel#reading { font-weight: 600; }
        QLabel#heroReading, QLabel#batteryReading { font-size: 29pt; font-weight: 700; }
        QLabel#heroReading { color: #86e5d8; }
        QLabel#thermalReading { color: #ffbc98; font-weight: 700; }
        QPlainTextEdit, QComboBox, QPushButton {
            background: #1c2a34; border: 1px solid #435765; border-radius: 6px; padding: 8px 12px;
        }
        QPushButton:hover { background: #273b48; }
        QPushButton:focus, QComboBox:focus, QPlainTextEdit:focus { border-color: #6bdccd; }
        QPushButton:disabled, QComboBox:disabled { color: #8798a4; }
    )");
}
