#include "dashboard.h"

#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QColor>
#include <QApplication>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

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

class Gauge final : public QWidget {
public:
    explicit Gauge(const QString &name, bool compact = false)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(2);
        name_ = label(name, "secondary");
        name_->setAlignment(Qt::AlignCenter);
        layout->addWidget(name_);
        dial_ = new Dial;
        dial_->setMinimumHeight(compact ? 47 : 74);
        layout->addWidget(dial_);
        value_ = reading(name);
        value_->setAlignment(Qt::AlignCenter);
        layout->addWidget(value_);
    }

    void setName(const QString &name)
    {
        name_->setText(name);
        value_->setAccessibleName(name);
    }

    void setValue(const QString &text, std::optional<double> fraction)
    {
        value_->setText(text);
        dial_->fraction = fraction;
        dial_->update();
    }

private:
    class Dial final : public QWidget {
    public:
        std::optional<double> fraction;

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);
            const double diameter = qMin(width() - 10.0, height() * 1.12);
            if (diameter <= 0)
                return;
            const QRectF arc((width() - diameter) / 2, 6, diameter, diameter);
            constexpr int start = 210 * 16;
            constexpr int span = -240 * 16;
            painter.setPen(QPen(window()->palette().color(QPalette::Mid), 5, Qt::SolidLine, Qt::RoundCap));
            painter.drawArc(arc, start, span);
            if (fraction && *fraction > 0) {
                painter.setPen(QPen(window()->palette().color(QPalette::Highlight), 5, Qt::SolidLine, Qt::RoundCap));
                painter.drawArc(arc, start, int(span * std::clamp(*fraction, 0.0, 1.0)));
            }
        }
    };

    QLabel *name_;
    QLabel *value_;
    Dial *dial_;
};

class ReadingBar final : public QWidget {
public:
    explicit ReadingBar(const QString &name, const QString &unit)
        : unit_(unit)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        value_ = reading(name);
        addRow(*layout, name, value_);
        bar_ = new QProgressBar;
        bar_->setAccessibleName(name);
        bar_->setRange(0, 1000);
        bar_->setTextVisible(false);
        bar_->setFixedHeight(6);
        layout->addWidget(bar_);
    }

    void setValue(std::optional<legion::Capacity> value, const QString &empty = tr("Unavailable"))
    {
        if (!value || value->total <= 0) {
            value_->setText(empty);
            bar_->setValue(0);
            return;
        }
        value_->setText(QStringLiteral("%1 / %2 %3").arg(value->used, 0, 'g', 4)
                        .arg(value->total, 0, 'g', 4).arg(unit_));
        bar_->setValue(qRound(1000 * std::clamp(value->used / value->total, 0.0, 1.0)));
    }

private:
    QString unit_;
    QLabel *value_;
    QProgressBar *bar_;
};

namespace {

std::optional<double> fraction(legion::Reading reading, std::optional<double> maximum = 100)
{
    if (reading.status != legion::Status::Available || !maximum || *maximum <= 0)
        return std::nullopt;
    return reading.value / *maximum;
}

void updateCoreCell(QLabel &cell, unsigned index, legion::Reading usage)
{
    const auto name = QObject::tr("CPU %1").arg(index);
    const auto detail = format(usage, "%");
    const bool available = usage.status == legion::Status::Available;
    const auto percent = available ? QString::number(qRound(usage.value)) + '%' : QStringLiteral("—");
    cell.setText(QStringLiteral("%1\n%2").arg(name, percent));
    cell.setAccessibleName(name);
    cell.setAccessibleDescription(detail);
    cell.setToolTip(QObject::tr("%1 · %2").arg(name, detail));

    const auto palette = cell.window()->palette();
    const auto base = palette.color(QPalette::Window);
    const auto accent = palette.color(QPalette::Highlight);
    const double intensity = available ? 0.08 + std::clamp(usage.value, 0.0, 100.0) * 0.0024 : 0;
    const auto blend = [intensity](int background, int highlight) {
        return qRound(background + (highlight - background) * intensity);
    };
    const QColor fill(blend(base.red(), accent.red()), blend(base.green(), accent.green()),
                      blend(base.blue(), accent.blue()));
    const auto style = QStringLiteral("background: %1; color: %2; border-radius: 2px; padding: 4px 3px;")
        .arg(fill.name(), palette.color(QPalette::Text).name());
    if (cell.styleSheet() != style)
        cell.setStyleSheet(style);
}

void setTemperature(QLabel &label, legion::Reading value)
{
    label.setText(format(value, QObject::tr(" °C")));
    if (value.status != legion::Status::Available) {
        label.setStyleSheet({});
        return;
    }
    const double heat = std::clamp((value.value - 40) / 55, 0.0, 1.0);
    // Transition from blue to amber to red across the common laptop temperature range.
    const double hue = heat < .65 ? 205 - heat / .65 * 173 : 32 * (1 - heat) / .35;
    const bool dark = label.window()->palette().color(QPalette::Window).lightness() < 128;
    const auto foreground = QColor::fromHsvF(hue / 360, dark ? .52 : .9, dark ? .99 : .33);
    const auto background = QColor::fromHsvF(hue / 360, dark ? .55 : .20, dark ? .22 : .96);
    label.setStyleSheet(QStringLiteral("color: %1; background: %2; border-radius: 3px; padding: 5px 9px;")
                        .arg(foreground.name(), background.name()));
}

}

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
    layout->setContentsMargins(24, 18, 24, 24);
    layout->setSpacing(14);
    scroll->setWidget(content);

    auto *header = new QHBoxLayout;
    header->addWidget(label(tr("System monitor"), "heading"));
    header->addStretch();
    header->addWidget(label(source, "secondary"));
    layout->addLayout(header);

    auto *columns = new QHBoxLayout;
    auto *left = new QVBoxLayout;
    auto *right = new QVBoxLayout;
    for (auto *column : {left, right})
        column->setSpacing(14);
    columns->setSpacing(14);
    columns->addLayout(left, 5);
    columns->addLayout(right, 6);
    layout->addLayout(columns);

    auto *compute = panel();
    compute->addWidget(label(tr("Processor & memory"), "panelTitle"));
    auto *summary = new QHBoxLayout;
    cpu_ = new Gauge(tr("CPU usage"), true);
    ram_ = new Gauge(tr("RAM usage"), true);
    summary->addWidget(cpu_, 1);
    summary->addWidget(ram_, 1);
    compute->addLayout(summary);
    compute->addWidget(label(tr("Logical CPU usage"), "secondary"));
    coresLayout_ = new QGridLayout;
    coresLayout_->setSpacing(4);
    compute->addLayout(coresLayout_);
    clock_ = new ReadingBar(tr("Average CPU clock"), tr("MHz"));
    swap_ = new ReadingBar(tr("Swap"), tr("GiB"));
    compute->addWidget(clock_);
    compute->addWidget(swap_);
    left->addWidget(compute->parentWidget());
    panels_[static_cast<std::size_t>(OverviewPanel::Processor)] = compute->parentWidget();

    auto *thermal = panel();
    thermal->addWidget(label(tr("Thermals"), "panelTitle"));
    cpuTemperature_ = reading(tr("CPU temperature"));
    gpuTemperature_ = reading(tr("GPU sensor temperature"));
    addRow(*thermal, tr("CPU temperature"), cpuTemperature_);
    addRow(*thermal, tr("GPU sensor temperature"), gpuTemperature_);
    auto *fanRow = new QHBoxLayout;
    for (std::size_t i = 0; i < fans_.size(); ++i) {
        fans_[i] = new Gauge(tr("Fan %1").arg(i + 1));
        fanRow->addWidget(fans_[i], 1);
        if (i == 2)
            fans_[i]->hide();
    }
    thermal->addLayout(fanRow);
    right->addWidget(thermal->parentWidget());
    panels_[static_cast<std::size_t>(OverviewPanel::Thermals)] = thermal->parentWidget();

    graphicsLayout_ = panel();
    graphicsLayout_->addWidget(label(tr("Graphics"), "panelTitle"));
    graphicsEmpty_ = label(tr("Waiting for GPU discovery"), "secondary");
    graphicsLayout_->addWidget(graphicsEmpty_);
    right->addWidget(graphicsLayout_->parentWidget());
    panels_[static_cast<std::size_t>(OverviewPanel::Graphics)] = graphicsLayout_->parentWidget();

    auto *power = panel();
    power->addWidget(label(tr("Power"), "panelTitle"));
    battery_ = reading(tr("Battery charge"));
    profile_ = reading(tr("Power profile"));
    conservation_ = reading(tr("Conservation"));
    addRow(*power, tr("Battery charge"), battery_);
    addRow(*power, tr("Power profile"), profile_);
    addRow(*power, tr("Conservation"), conservation_);
    conservationAction_ = new QPushButton(tr("Change conservation mode"));
    conservationAction_->setEnabled(false);
    power->addWidget(conservationAction_, 0, Qt::AlignLeft);
    conservationResult_ = label(QString(), "secondary");
    conservationResult_->setWordWrap(true);
    conservationResult_->hide();
    power->addWidget(conservationResult_);
    left->addWidget(power->parentWidget());
    panels_[static_cast<std::size_t>(OverviewPanel::Power)] = power->parentWidget();
    left->addStretch();
    right->addStretch();
    layout->addStretch();
}

void Dashboard::updateReadings(const legion::Snapshot &snapshot, const legion::Indicators &indicators)
{
    using enum legion::Status;
    const auto cpu = snapshot[legion::CpuUsage];
    cpu_->setValue(format(cpu, "%"), fraction(cpu));
    if (const auto ram = indicators.ramGiB; ram && ram->total > 0) {
        ram_->setValue(tr("%1 / %2 GiB").arg(ram->used, 0, 'g', 3).arg(ram->total, 0, 'g', 3),
                       ram->used / ram->total);
    } else {
        ram_->setValue(tr("Unavailable"), {});
    }

    const bool coreCountChanged = cores_.size() != indicators.cores.size();
    while (cores_.size() > indicators.cores.size()) {
        delete cores_.back();
        cores_.pop_back();
    }
    for (std::size_t i = 0; i < indicators.cores.size(); ++i) {
        const auto &[index, usage] = indicators.cores[i];
        if (i == cores_.size()) {
            auto *cell = label(QString(), "coreCell");
            cell->setAlignment(Qt::AlignCenter);
            coresLayout_->addWidget(cell, int(i) / coreColumns_, int(i) % coreColumns_);
            cores_.push_back(cell);
        }
        updateCoreCell(*cores_[i], index, usage);
    }

    if (coreCountChanged)
        arrangeCoreCells();

    clock_->setValue(indicators.cpuClockMHz);
    const bool swapDisabled = indicators.swapGiB && indicators.swapGiB->total == 0;
    swap_->setValue(indicators.swapGiB, swapDisabled ? tr("Disabled") : tr("Unavailable"));
    setTemperature(*cpuTemperature_, snapshot[legion::CpuTemperature]);
    setTemperature(*gpuTemperature_, indicators.gpuTemperature);
    battery_->setText(format(snapshot[legion::Battery], "%"));

    constexpr std::array fanMetrics{legion::FanSpeed, legion::SecondFanSpeed, legion::ThirdFanSpeed};
    for (std::size_t i = 0; i < fans_.size(); ++i) {
        const auto speed = snapshot[fanMetrics[i]];
        fans_[i]->setValue(format(speed, tr(" RPM")), fraction(speed, indicators.fanMax[i]));
        if (speed.status != Missing || i < 2)
            fans_[i]->setVisible(speed.status != Unsupported);
    }

    graphicsEmpty_->setVisible(indicators.gpus.empty());
    graphicsEmpty_->setText(tr("No GPU telemetry devices detected"));
    while (gpus_.size() > indicators.gpus.size()) {
        delete gpus_.back().container;
        gpus_.pop_back();
    }
    for (std::size_t i = 0; i < indicators.gpus.size(); ++i) {
        const auto &gpu = indicators.gpus[i];
        const auto address = QString::fromStdString(gpu.address);
        if (i == gpus_.size()) {
            auto *container = new QWidget;
            auto *row = new QHBoxLayout(container);
            row->setContentsMargins(0, 0, 0, 0);
            auto *usage = new Gauge(address);
            auto *bars = new QVBoxLayout;
            auto *clock = new ReadingBar(tr("GPU clock"), tr("MHz"));
            auto *vram = new ReadingBar(tr("VRAM"), tr("GiB"));
            bars->addWidget(clock);
            bars->addWidget(vram);
            row->addWidget(usage, 1);
            row->addLayout(bars, 2);
            graphicsLayout_->addWidget(container);
            gpus_.push_back({container, usage, clock, vram});
        }
        auto &view = gpus_[i];
        view.usage->setName(address);
        view.usage->setValue(format(gpu.usage, "%"), fraction(gpu.usage));
        view.clock->setValue(gpu.clockMHz);
        view.vram->setValue(gpu.vram);
    }
}

void Dashboard::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int columns = event->size().width() < 620 ? 4 : event->size().width() < 780 ? 6 : 8;
    if (columns != coreColumns_) {
        coreColumns_ = columns;
        arrangeCoreCells();
    }
}

void Dashboard::arrangeCoreCells()
{
    for (int column = 0; column < 8; ++column)
        coresLayout_->setColumnStretch(column, column < coreColumns_ ? 1 : 0);
    for (std::size_t i = 0; i < cores_.size(); ++i) {
        coresLayout_->removeWidget(cores_[i]);
        coresLayout_->addWidget(cores_[i], int(i) / coreColumns_, int(i) % coreColumns_);
    }
}

void Dashboard::updatePower(const QString &profile, const QString &conservation)
{
    profile_->setText(profile.isEmpty() ? tr("Unavailable") : profile);
    conservation_->setText(conservation);
}

QPushButton *Dashboard::conservationButton() const
{
    return conservationAction_;
}

void Dashboard::showConservationResult(const QString &text)
{
    conservationResult_->setText(text);
    conservationResult_->setVisible(!text.isEmpty());
}

void Dashboard::setPanelVisible(OverviewPanel panel, bool visible)
{
    panels_[static_cast<std::size_t>(panel)]->setVisible(visible);
}

void applyConsoleTheme(QWidget &window, ConsoleAppearance appearance)
{
    window.setStyleSheet({});
    QPalette palette = QApplication::palette();
    if (appearance == ConsoleAppearance::System) {
        window.setPalette(palette);
        return;
    }

    const bool light = appearance == ConsoleAppearance::Light;
    const auto color = [light](const char *day, const char *night) {
        return QColor(light ? day : night);
    };
    palette.setColor(QPalette::Window, color("#f1efe9", "#191918"));
    palette.setColor(QPalette::WindowText, color("#272620", "#f1eee6"));
    palette.setColor(QPalette::Base, color("#fcfaf5", "#20201f"));
    palette.setColor(QPalette::AlternateBase, color("#eae6dc", "#292927"));
    palette.setColor(QPalette::Text, palette.color(QPalette::WindowText));
    palette.setColor(QPalette::Button, color("#e9e4d8", "#30302c"));
    palette.setColor(QPalette::ButtonText, palette.color(QPalette::WindowText));
    palette.setColor(QPalette::Highlight, color("#835507", "#e4ae5c"));
    palette.setColor(QPalette::HighlightedText, color("#ffffff", "#1c1810"));
    palette.setColor(QPalette::Mid, color("#c8c1b4", "#44433e"));
    palette.setColor(QPalette::Shadow, color("#a39b8c", "#68665c"));
    palette.setColor(QPalette::PlaceholderText, color("#625b4e", "#b8b2a5"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, color("#777267", "#8e8a80"));
    QString style = QStringLiteral(R"(
        QWidget { color: @text; }
        QMainWindow, QScrollArea > QWidget > QWidget { background: @window; }
        QFrame#consoleSidebar, QListWidget#consoleNavigation { background: @base; }
        QFrame#consoleSidebar { border-right: 1px solid @mid; }
        QLabel#consoleBrand { font-size: 13pt; font-weight: 700; padding-left: 8px; }
        QListWidget#consoleNavigation { outline: 0; }
        QListWidget#consoleNavigation::item {
            padding: 0 8px;
            border: 1px solid transparent;
            border-left: 3px solid transparent;
        }
        QListWidget#consoleNavigation::item:hover:!selected { background: @alternate; }
        QListWidget#consoleNavigation::item:selected {
            color: @accent;
            background: @alternate;
            border-left-color: @accent;
        }
        QListWidget#consoleNavigation::item:focus { border-bottom-color: @edge; }

        QFrame#panel { background: @base; border: 1px solid @mid; border-radius: 4px; }
        QLabel#heading { font-size: 21pt; font-weight: 700; }
        QLabel#panelTitle { font-size: 13pt; font-weight: 700; }
        QLabel#secondary { color: @muted; }
        QLabel#reading { font-weight: 600; }

        QPushButton {
            background: @button;
            color: @text;
            border: 1px solid @edge;
            border-radius: 2px;
            padding: 7px 13px;
            font-weight: 600;
        }
        QPushButton:hover, QPushButton:focus { border-color: @accent; }
        QPushButton:pressed, QPushButton:default {
            color: @highlightedText;
            background: @accent;
            border-color: @accent;
        }
        QPushButton:disabled { background: @base; color: @disabled; border-color: @mid; }

        QPlainTextEdit, QComboBox, QSpinBox {
            background: @base;
            color: @text;
            border: 1px solid @mid;
            border-radius: 2px;
            padding: 6px 9px;
        }
        QPlainTextEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: @accent; }
        QTableWidget {
            background: @base;
            alternate-background-color: @alternate;
            border: 1px solid @mid;
            gridline-color: @mid;
        }
        QHeaderView::section { background: @button; color: @text; padding: 6px; border: 0; }
        QProgressBar { border: 0; background: @mid; }
        QProgressBar::chunk { background: @accent; }
        QSlider::groove:horizontal { height: 4px; background: @mid; }
        QSlider::sub-page:horizontal { background: @accent; }
        QSlider::handle:horizontal { width: 12px; margin: -5px 0; background: @accent; }
        QSlider::handle:horizontal:disabled { background: @edge; }
        QSlider:focus { outline: 1px solid @accent; }
    )");
    const std::pair<const char *, QPalette::ColorRole> colors[]{
        {"@window", QPalette::Window}, {"@text", QPalette::Text}, {"@base", QPalette::Base},
        {"@alternate", QPalette::AlternateBase}, {"@button", QPalette::Button}, {"@mid", QPalette::Mid},
        {"@edge", QPalette::Shadow}, {"@muted", QPalette::PlaceholderText},
        {"@highlightedText", QPalette::HighlightedText}, {"@accent", QPalette::Highlight}
    };
    for (const auto &[token, role] : colors)
        style.replace(QLatin1String(token), palette.color(role).name());
    style.replace(QStringLiteral("@disabled"), palette.color(QPalette::Disabled, QPalette::ButtonText).name());
    window.setStyleSheet(style);
    window.setPalette(palette);
}
