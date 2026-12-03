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
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);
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

QPushButton *addPanelHeading(QVBoxLayout &panel, const QString &title, const QString &action)
{
    auto *row = new QHBoxLayout;
    row->addWidget(label(title, "panelTitle"));
    row->addStretch();
    auto *shortcut = new QPushButton(action);
    shortcut->setObjectName("panelShortcut");
    row->addWidget(shortcut);
    panel.addLayout(row);
    return shortcut;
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
        name_ = label(name, "secondary");
        value_ = reading(name, "metricValue");
        dial_ = new Dial;
        if (compact) {
            auto *row = new QHBoxLayout(this);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(6);
            dial_->setFixedSize(45, 40);
            row->addWidget(dial_);
            auto *text = new QVBoxLayout;
            text->setSpacing(0);
            text->addWidget(name_);
            text->addWidget(value_);
            row->addLayout(text, 1);
        } else {
            auto *layout = new QVBoxLayout(this);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(2);
            name_->setAlignment(Qt::AlignCenter);
            layout->addWidget(name_);
            dial_->setMinimumHeight(64);
            layout->addWidget(dial_);
            value_->setAlignment(Qt::AlignCenter);
            layout->addWidget(value_);
        }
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
    explicit ReadingBar(const QString &name, const QString &unit, bool stackedLabels = false)
        : unit_(unit)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        value_ = reading(name);
        if (stackedLabels) {
            layout->addWidget(label(name, "secondary"));
            value_->setWordWrap(true);
            layout->addWidget(value_);
        } else {
            addRow(*layout, name, value_);
        }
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
    const auto foreground = QColor::fromHsvF(hue / 360, dark ? .52 : .45, dark ? .99 : .31);
    const auto background = QColor::fromHsvF(hue / 360, dark ? .55 : .15, dark ? .22 : .86);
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
    header->addWidget(label(tr("System Overview"), "heading"));
    header->addStretch();
    if (!source.isEmpty())
        header->addWidget(label(source, "telemetrySource"));
    layout->addLayout(header);

    panelsLayout_ = new QGridLayout;
    panelsLayout_->setSpacing(14);
    layout->addLayout(panelsLayout_);

    auto *compute = panel();
    compute->addWidget(label(tr("CPU & memory"), "panelTitle"));
    auto *summary = new QHBoxLayout;
    cpu_ = new Gauge(tr("CPU usage"), true);
    ram_ = new Gauge(tr("RAM usage"), true);
    summary->addWidget(cpu_, 1);
    summary->addWidget(ram_, 1);
    compute->addLayout(summary);
    compute->addWidget(label(tr("CPU threads"), "secondary"));
    coresLayout_ = new QGridLayout;
    coresLayout_->setSpacing(4);
    compute->addLayout(coresLayout_);
    clock_ = new ReadingBar(tr("Average CPU clock"), tr("MHz"));
    swap_ = new ReadingBar(tr("Swap"), tr("GiB"));
    compute->addStretch();
    compute->addWidget(clock_);
    compute->addWidget(swap_);
    panels_[static_cast<std::size_t>(OverviewPanel::Processor)] = compute->parentWidget();

    auto *thermal = panel();
    fansShortcut_ = addPanelHeading(*thermal, tr("Thermals"), tr("Fan curve →"));
    const auto addTile = [](QHBoxLayout &tiles, const QString &name, const char *role) {
        auto *tile = new QFrame;
        tile->setObjectName("telemetryTile");
        auto *display = new QVBoxLayout(tile);
        display->setContentsMargins(10, 8, 10, 8);
        display->setSpacing(4);
        display->addWidget(label(name, "secondary"));
        auto *value = reading(name, role);
        value->setWordWrap(true);
        display->addWidget(value, 0, Qt::AlignLeft);
        tiles.addWidget(tile, 1);
        return value;
    };
    auto *temperatures = new QHBoxLayout;
    cpuTemperature_ = addTile(*temperatures, tr("CPU temperature"), "temperatureValue");
    gpuTemperature_ = addTile(*temperatures, tr("GPU temperature"), "temperatureValue");
    thermal->addLayout(temperatures);
    auto *fanRow = new QHBoxLayout;
    for (std::size_t i = 0; i < fans_.size(); ++i) {
        fans_[i] = new Gauge(tr("Fan %1").arg(i + 1));
        fanRow->addWidget(fans_[i], 1);
        if (i == 2)
            fans_[i]->hide();
    }
    thermal->addLayout(fanRow);
    panels_[static_cast<std::size_t>(OverviewPanel::Thermals)] = thermal->parentWidget();

    auto *graphics = panel();
    graphics->addWidget(label(tr("Graphics"), "panelTitle"));
    graphicsEmpty_ = label(tr("Waiting for GPU discovery"), "secondary");
    graphics->addWidget(graphicsEmpty_);
    graphicsDevices_ = new QGridLayout;
    graphicsDevices_->setSpacing(8);
    graphics->addLayout(graphicsDevices_, 1);
    panels_[static_cast<std::size_t>(OverviewPanel::Graphics)] = graphics->parentWidget();

    auto *power = panel();
    powerShortcut_ = addPanelHeading(*power, tr("Power"), tr("Power profiles →"));
    auto *powerSummary = new QHBoxLayout;
    battery_ = addTile(*powerSummary, tr("Battery charge"), "metricValue");
    profile_ = addTile(*powerSummary, tr("Power profile"), "metricValue");
    power->addLayout(powerSummary);
    power->addStretch();
    conservation_ = reading(tr("Conservation"));
    addRow(*power, tr("Conservation"), conservation_);
    conservationAction_ = new QPushButton(tr("Change conservation mode"));
    conservationAction_->setProperty("primaryAction", true);
    conservationAction_->setEnabled(false);
    power->addWidget(conservationAction_, 0, Qt::AlignLeft);
    conservationResult_ = label(QString(), "secondary");
    conservationResult_->setWordWrap(true);
    conservationResult_->hide();
    power->addWidget(conservationResult_);
    panels_[static_cast<std::size_t>(OverviewPanel::Power)] = power->parentWidget();
    arrangePanels(false);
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
        const auto ceiling = indicators.fanMax[i];
        fans_[i]->setValue(format(speed, tr(" RPM")), fraction(speed, ceiling));
        fans_[i]->setToolTip(ceiling ? tr("Gauge scale: 0–%1 RPM").arg(*ceiling)
                                    : tr("No calibrated RPM scale reported"));
        if (speed.status != Missing || i < 2)
            fans_[i]->setVisible(speed.status != Unsupported);
    }

    graphicsEmpty_->setVisible(indicators.gpus.empty());
    graphicsEmpty_->setText(tr("No GPU telemetry devices detected"));
    const bool gpuCountChanged = gpus_.size() != indicators.gpus.size();
    while (gpus_.size() > indicators.gpus.size()) {
        delete gpus_.back().container;
        gpus_.pop_back();
    }
    for (std::size_t i = 0; i < indicators.gpus.size(); ++i) {
        const auto &gpu = indicators.gpus[i];
        const auto address = QString::fromStdString(gpu.address);
        const auto name = gpu.name.empty() ? address : QString::fromStdString(gpu.name);
        if (i == gpus_.size()) {
            auto *container = new QFrame;
            container->setObjectName("telemetryTile");
            auto *group = new QVBoxLayout(container);
            group->setContentsMargins(10, 6, 10, 6);
            auto *heading = label(name, "reading");
            heading->setWordWrap(true);
            group->addWidget(heading);
            auto *metrics = new QBoxLayout(QBoxLayout::LeftToRight);
            metrics->setSpacing(8);
            group->addLayout(metrics, 1);
            auto *usage = new Gauge(tr("GPU usage"));
            auto *bars = new QVBoxLayout;
            auto *clock = new ReadingBar(tr("GPU clock"), tr("MHz"), true);
            auto *vram = new ReadingBar(tr("VRAM"), tr("GiB"), true);
            bars->addWidget(clock);
            bars->addWidget(vram);
            metrics->addWidget(usage, 1);
            metrics->addLayout(bars, 2);
            gpus_.push_back({container, metrics, heading, usage, clock, vram});
        }
        auto &view = gpus_[i];
        view.name->setText(name);
        view.name->setToolTip(address);
        view.usage->setValue(gpu.runtime == "suspended" ? tr("Suspended") : format(gpu.usage, "%"), fraction(gpu.usage));
        view.clock->setValue(gpu.clockMHz);
        view.vram->setValue(gpu.vram);
    }
    if (gpuCountChanged)
        arrangeGraphics();
}

void Dashboard::arrangeGraphics()
{
    const int columns = gpus_.size() > 1 ? 2 : 1;
    graphicsDevices_->setColumnStretch(0, 1);
    graphicsDevices_->setColumnStretch(1, columns == 2 ? 1 : 0);
    for (std::size_t i = 0; i < gpus_.size(); ++i) {
        auto &view = gpus_[i];
        graphicsDevices_->removeWidget(view.container);
        view.metrics->setDirection(columns == 2 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        graphicsDevices_->addWidget(view.container, int(i) / columns, int(i) % columns);
    }
}

void Dashboard::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const bool stacked = event->size().width() < 650;
    if (stacked != stacked_)
        arrangePanels(stacked);
    const int columns = event->size().width() < 620 ? 4 : event->size().width() < 780 ? 6 : 8;
    if (columns != coreColumns_) {
        coreColumns_ = columns;
        arrangeCoreCells();
    }
}

void Dashboard::arrangePanels(bool stacked)
{
    stacked_ = stacked;
    for (auto *panel : panels_)
        panelsLayout_->removeWidget(panel);
    panelsLayout_->setColumnStretch(0, 1);
    panelsLayout_->setColumnStretch(1, stacked ? 0 : 1);
    constexpr std::array order{OverviewPanel::Processor, OverviewPanel::Graphics,
                               OverviewPanel::Thermals, OverviewPanel::Power};
    const int columns = stacked ? 1 : 2;
    for (std::size_t i = 0; i < order.size(); ++i)
        panelsLayout_->addWidget(panels_[static_cast<std::size_t>(order[i])], int(i) / columns, int(i) % columns);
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
    palette.setColor(QPalette::Window, color("#dfe0d8", "#101216"));
    palette.setColor(QPalette::WindowText, color("#323934", "#e7edf5"));
    palette.setColor(QPalette::Base, color("#eaeae2", "#151a21"));
    palette.setColor(QPalette::AlternateBase, color("#e0e4db", "#1c222b"));
    palette.setColor(QPalette::Text, palette.color(QPalette::WindowText));
    palette.setColor(QPalette::Button, color("#d4dbd2", "#252d38"));
    palette.setColor(QPalette::ButtonText, palette.color(QPalette::WindowText));
    palette.setColor(QPalette::Highlight, color("#4c646c", "#3b82f6"));
    palette.setColor(QPalette::HighlightedText, color("#f0efe7", "#081223"));
    palette.setColor(QPalette::Link, color("#3c6154", "#2dd4bf"));
    palette.setColor(QPalette::Mid, color("#c2c8bf", "#2b3441"));
    palette.setColor(QPalette::Shadow, color("#7e8b83", "#65758b"));
    palette.setColor(QPalette::PlaceholderText, color("#535e55", "#94a3b8"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, color("#626c63", "#8896a9"));
    QString style = QStringLiteral(R"(
        QWidget { color: @text; }
        QMainWindow, QScrollArea > QWidget > QWidget { background: @window; }
        QFrame#consoleSidebar, QListWidget#consoleNavigation { background: @base; }
        QFrame#consoleSidebar { border-right: 1px solid @mid; }
        QLabel#consoleBrand { font-size: 12pt; font-weight: 700; }
        QLabel#telemetrySource { color: @status; }
        QLabel#telemetrySource {
            background: @alternate;
            border: 1px solid @mid;
            border-radius: 8px;
            padding: 4px 9px;
        }
        QListWidget#consoleNavigation { outline: 0; color: @muted; }
        QListWidget#consoleNavigation::item {
            padding: 0 10px;
            margin-bottom: 3px;
            border: 1px solid transparent;
            border-radius: 8px;
        }
        QListWidget#consoleNavigation::item:hover:!selected { background: @button; color: @text; }
        QListWidget#consoleNavigation::item:selected {
            color: @highlightedText;
            background: @accent;
        }
        QListWidget#consoleNavigation::item:focus { border: 1px solid @text; }

        QFrame#panel { background: @base; border: 1px solid @mid; border-radius: 12px; }
        QLabel#heading, QLabel#pageHeading { font-size: 21pt; font-weight: 700; }
        QLabel#pageHeading { padding: 18px 24px 0; }
        QLabel#panelTitle { font-size: 13pt; font-weight: 600; }
        QLabel#secondary { color: @muted; }
        QLabel#reading { font-weight: 600; }
        QLabel#metricValue { font-size: 13pt; font-weight: 700; }
        QLabel#temperatureValue { font-size: 16pt; font-weight: 700; }
        QFrame#telemetryTile { background: @alternate; border-radius: 8px; }

        QPushButton {
            background: @base;
            color: @text;
            border: 1px solid @mid;
            border-radius: 8px;
            min-height: 18px;
            padding: 7px 14px;
            font-weight: 600;
        }
        QPushButton:hover { background: @button; }
        QPushButton:focus { border-color: @accent; }
        QPushButton:pressed { background: @mid; }
        QPushButton[modeControl="true"]:checked:enabled, QPushButton[primaryAction="true"]:enabled {
            background: @accent;
            color: @highlightedText;
        }
        QPushButton[primaryAction="true"]:hover, QPushButton[modeControl="true"]:checked:enabled:hover {
            background: @accentHover;
        }
        QPushButton[primaryAction="true"]:focus, QPushButton[modeControl="true"]:checked:enabled:focus {
            border-color: @text;
        }
        QPushButton[primaryAction="true"]:pressed, QPushButton[modeControl="true"]:checked:enabled:pressed {
            background: @accentPressed;
        }
        QPushButton:disabled { background: @base; color: @disabled; border-color: @mid; }
        QPushButton#panelShortcut {
            background: transparent;
            color: @accentText;
            border-color: transparent;
            border-radius: 4px;
            padding: 0 4px;
        }
        QPushButton#panelShortcut:hover { background: @alternate; }
        QPushButton#panelShortcut:focus { border-color: @accent; }
        QPushButton#panelShortcut:pressed { background: @button; }
        QPushButton#historySeries { text-align: left; padding: 5px 8px; color: @muted; }
        QPushButton#historySeries:checked { background: @alternate; color: @text; border-color: @edge; }
        QPushButton#historySeries:hover { background: @button; }
        QPushButton#historySeries:focus { border-color: @accent; }

        QPlainTextEdit, QComboBox, QSpinBox {
            background: @base;
            color: @text;
            border: 1px solid @mid;
            border-radius: 7px;
            padding: 6px 9px;
        }
        QPlainTextEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: @accent; }
        QProgressBar { border: 0; background: @mid; border-radius: 3px; }
        QProgressBar::chunk { background: @accent; border-radius: 3px; }
        QScrollBar { background: @window; border: 0; }
        QScrollBar:vertical { width: 10px; }
        QScrollBar:horizontal { height: 10px; }
        QScrollBar::handle { background: @mid; border-radius: 4px; min-height: 24px; min-width: 24px; }
        QScrollBar::handle:hover { background: @edge; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        QSlider:horizontal { min-height: 30px; }
        QSlider::groove:horizontal { height: 6px; border-radius: 3px; background: @mid; }
        QSlider::sub-page:horizontal { border-radius: 3px; background: @accent; }
        QSlider::handle:horizontal {
            width: 16px;
            margin: -6px 0;
            border: 2px solid @accent;
            border-radius: 9px;
            background: @base;
        }
        QSlider::handle:horizontal:hover { background: @button; }
        QSlider::handle:horizontal:pressed { background: @alternate; }
        QSlider:focus::handle:horizontal { border-color: @text; }
        QSlider::sub-page:horizontal:disabled { background: @edge; }
        QSlider::handle:horizontal:disabled { border-color: @edge; background: @alternate; }
    )");
    const std::pair<const char *, QPalette::ColorRole> colors[]{
        {"@window", QPalette::Window}, {"@text", QPalette::Text}, {"@base", QPalette::Base},
        {"@alternate", QPalette::AlternateBase}, {"@button", QPalette::Button}, {"@mid", QPalette::Mid},
        {"@edge", QPalette::Shadow}, {"@muted", QPalette::PlaceholderText},
        {"@highlightedText", QPalette::HighlightedText}, {"@status", QPalette::Link},
    };
    for (const auto &[token, role] : colors)
        style.replace(QLatin1String(token), palette.color(role).name());
    style.replace(QStringLiteral("@accentHover"), color("#425b62", "#629bfa").name());
    style.replace(QStringLiteral("@accentPressed"), color("#384f56", "#5488db").name());
    style.replace(QStringLiteral("@accentText"), color("#425a61", "#79afff").name());
    style.replace(QStringLiteral("@accent"), palette.color(QPalette::Highlight).name());
    style.replace(QStringLiteral("@disabled"), palette.color(QPalette::Disabled, QPalette::ButtonText).name());
    window.setStyleSheet(style);
    window.setPalette(palette);
}
