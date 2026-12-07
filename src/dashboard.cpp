#include "dashboard.h"
#include "live_graph.h"
#include "meter_dial.h"
#include "reading_bar.h"
#include "ui_format.h"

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
#include <cmath>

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
        return formatNumber(value.value) + unit;
    case Missing:
        return QObject::tr("Unavailable");
    case Unsupported:
        return QObject::tr("Unsupported");
    case Stale:
        return QObject::tr("%1%2 (stale)").arg(formatNumber(value.value), unit);
    }
    return {};
}

}

class Gauge final : public QWidget {
public:
    explicit Gauge(const QString &name, bool compact = false, bool prominent = false)
    {
        name_ = label(name, "secondary");
        value_ = reading(name, prominent ? "monitorHeadline" : "metricValue");
        dial_ = new MeterDial;
        if (prominent)
            dial_->setObjectName("utilizationDial");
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
            dial_->setMinimumHeight(prominent ? 96 : 64);
            value_->setAlignment(Qt::AlignCenter);
            if (prominent) {
                auto *instrument = new QGridLayout;
                dial_->setMinimumHeight(100);
                instrument->addWidget(dial_, 0, 0);
                instrument->addWidget(value_, 0, 0, Qt::AlignCenter);
                layout->addLayout(instrument);
            } else {
                layout->addWidget(dial_);
                layout->addWidget(value_);
            }
        }
    }

    void setValue(const QString &text, std::optional<double> fraction)
    {
        value_->setText(text);
        dial_->setFraction(fraction);
        if (dial_->objectName() == "utilizationDial")
            fitHeadline();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        if (dial_->objectName() != "utilizationDial")
            return;
        const int height = std::clamp(qRound(width() * .52), 104, 202);
        if (dial_->height() != height)
            dial_->setFixedHeight(height);
        fitHeadline();
    }

private:
    void fitHeadline()
    {
        const int diameter = std::min(width() - 10, int((dial_->height() - 8) / .82));
        const int space = std::max(28, int(diameter * .82));
        auto font = value_->font();
        font.setBold(true);
        font.setPixelSize(std::clamp(diameter / 4, 14, 54));
        const QFontMetrics metrics(font);
        const int needed = std::max(metrics.horizontalAdvance(QStringLiteral("100.00%")),
                                    metrics.horizontalAdvance(value_->text()));
        if (needed > space)
            font.setPixelSize(std::max(10, font.pixelSize() * space / needed));
        const auto style = QStringLiteral("font-size: %1px; font-weight: 700;").arg(font.pixelSize());
        if (value_->styleSheet() != style)
            value_->setStyleSheet(style);
    }

private:
    QLabel *name_;
    QLabel *value_;
    MeterDial *dial_;
};


namespace {

std::optional<double> fraction(legion::Reading reading, std::optional<double> maximum = 100)
{
    if (reading.status != legion::Status::Available || !maximum || *maximum <= 0)
        return std::nullopt;
    return reading.value / *maximum;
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
    const auto foreground = QColor::fromHsvF(hue / 360, .52, .99);
    const auto background = QColor::fromHsvF(hue / 360, .55, .22);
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

    auto *title = label(tr("Overview"), "heading");
    title->setWordWrap(true);
    layout->addWidget(title);
    if (!source.isEmpty())
        layout->addWidget(label(source, "telemetrySource"), 0, Qt::AlignLeft);

    panelsLayout_ = new QGridLayout;
    panelsLayout_->setSpacing(14);
    layout->addLayout(panelsLayout_, 1);

    auto *resources = new QWidget;
    resourceMeters_ = new QBoxLayout(QBoxLayout::LeftToRight, resources);
    resourceMeters_->setContentsMargins(0, 0, 0, 0);
    resourceMeters_->setSpacing(14);
    auto *cpuCard = panel();
    cpu_ = new Gauge(tr("Overall CPU usage"), false, true);
    cpuCard->addWidget(cpu_);
    cpuTemperature_ = reading(tr("CPU temperature"), "reading");
    cpuCard->addWidget(cpuTemperature_, 0, Qt::AlignCenter);
    cpuClock_ = new ReadingBar(tr("CPU clock"), tr("MHz"), true);
    cpuCard->addWidget(cpuClock_);
    cpuCard->setAlignment(Qt::AlignTop);
    resourceMeters_->addWidget(cpuCard->parentWidget(), 1);
    auto *ramCard = panel();
    ram_ = new Gauge(tr("RAM usage"), false, true);
    ramCard->addWidget(ram_);
    ramCapacity_ = new ReadingBar(tr("RAM used / total"), tr("GiB"), true);
    ramCard->addWidget(ramCapacity_);
    swap_ = new ReadingBar(tr("Swap"), tr("GiB"), true);
    ramCard->addWidget(swap_);
    ramCard->setAlignment(Qt::AlignTop);
    resourceMeters_->addWidget(ramCard->parentWidget(), 1);
    panels_[static_cast<std::size_t>(OverviewPanel::Processor)] = resources;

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
    auto *fanRow = new QHBoxLayout;
    for (std::size_t i = 0; i < fans_.size(); ++i) {
        fans_[i] = new Gauge(tr("Fan %1").arg(i + 1));
        fanRow->addWidget(fans_[i], 1);
        if (i == 2)
            fans_[i]->hide();
    }
    thermal->addLayout(fanRow);
    thermal->addStretch();
    panels_[static_cast<std::size_t>(OverviewPanel::Thermals)] = thermal->parentWidget();

    auto *graphics = panel();

    graphicsEmpty_ = label(tr("Waiting for GPU discovery"), "secondary");
    graphics->addWidget(graphicsEmpty_);
    graphicsDevices_ = new QGridLayout;
    graphicsDevices_->setSpacing(8);
    graphics->addLayout(graphicsDevices_);
    graphics->addStretch();
    panels_[static_cast<std::size_t>(OverviewPanel::Graphics)] = graphics->parentWidget();

    auto *power = panel();
    powerShortcut_ = addPanelHeading(*power, tr("Power"), tr("Power profiles →"));
    modeLayout_ = new QGridLayout;
    const std::array names{tr("Quiet"), tr("Balanced"), tr("Performance"), tr("Custom")};
    const std::array ids{"low-power", "balanced", "performance", "custom"};
    for (int i = 0; i < 4; ++i) {
        auto *button = new QPushButton(names[i]);
        button->setProperty("modeControl", true);
        button->setProperty("profileId", ids[i]);
        button->setCheckable(true);
        button->setEnabled(false);
        modeButtons[i] = button;
        modeLayout_->addWidget(button, i / 2, i % 2);
    }
    power->addLayout(modeLayout_);
    powerBody_ = new QBoxLayout(QBoxLayout::LeftToRight);
    auto *powerDetails = new QVBoxLayout;
    auto *powerSummary = new QHBoxLayout;
    battery_ = addTile(*powerSummary, tr("Battery charge"), "metricValue");
    profile_ = addTile(*powerSummary, tr("Power profile"), "metricValue");
    powerDetails->addLayout(powerSummary);
    batteryDetail_ = label({}, "secondary");
    batteryDetail_->setWordWrap(true);
    powerDetails->addWidget(batteryDetail_);
    powerBody_->addLayout(powerDetails, 3);
    auto *conservation = new QVBoxLayout;
    conservation->addWidget(label(tr("Battery conservation"), "reading"));
    auto *choices = new QHBoxLayout;
    for (int i = 0; i < 2; ++i) {
        auto *button = new QPushButton(i == 0 ? tr("Enable") : tr("Disable"));
        button->setProperty("modeControl", true);
        button->setCheckable(true);
        button->setEnabled(false);
        conservationActions_[i] = button;
        choices->addWidget(button);
    }
    choices->addStretch();
    conservation->addLayout(choices);
    conservation->setAlignment(Qt::AlignTop);
    conservationResult_ = label(QString(), "secondary");
    conservationResult_->setWordWrap(true);
    conservationResult_->hide();
    conservation->addWidget(conservationResult_);
    powerBody_->addLayout(conservation, 2);
    power->addLayout(powerBody_);
    panels_[static_cast<std::size_t>(OverviewPanel::Power)] = power->parentWidget();
    arrangePanels(2);
}

void Dashboard::updateReadings(const legion::Snapshot &snapshot, const legion::Indicators &indicators)
{
    using enum legion::Status;
    const auto cpu = snapshot[legion::CpuUsage];
    cpu_->setValue(format(cpu, "%"), cpu.status == Available ? std::optional(cpu.value / 100) : std::nullopt);
    std::optional<double> ram;
    if (indicators.ramGiB && indicators.ramGiB->total > 0)
        ram = indicators.ramGiB->used / indicators.ramGiB->total;
    ram_->setValue(ram ? formatNumber(*ram * 100) + "%" : tr("Unavailable"), ram);
    cpuClock_->setValue(indicators.cpuClockMHz);
    ramCapacity_->setValue(indicators.ramGiB);
    swap_->setValue(indicators.swapGiB, indicators.swapGiB && indicators.swapGiB->total == 0
                                            ? tr("Disabled") : tr("Unavailable"));
    setTemperature(*cpuTemperature_, snapshot[legion::CpuTemperature]);

    battery_->setText(format(snapshot[legion::Battery], "%"));
    QStringList batteryDetails;
    if (!indicators.battery.status.empty())
        batteryDetails.append(QString::fromStdString(indicators.battery.status));
    if (indicators.battery.externalPower)
        batteryDetails.append(*indicators.battery.externalPower ? tr("On AC power") : tr("On battery power"));
    if (snapshot[legion::BatteryTemperature].status == Available)
        batteryDetails.append(format(snapshot[legion::BatteryTemperature], tr(" °C")));
    batteryDetail_->setText(batteryDetails.join(QStringLiteral("  ·  ")));
    batteryDetail_->setVisible(!batteryDetails.isEmpty());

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
    bool graphicsChanged = gpus_.size() != indicators.gpus.size();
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
            container->setObjectName("graphicsDevice");
            auto *group = new QVBoxLayout(container);
            group->setContentsMargins(0, 0, 0, 0);
            group->setSpacing(8);
            auto *heading = label(name, "reading");
            heading->setWordWrap(true);

            auto *usage = new Gauge(tr("GPU usage"), false, true);
            group->addWidget(usage);
            auto *temperature = reading(tr("GPU temperature"), "reading");
            group->addWidget(temperature, 0, Qt::AlignCenter);
            auto *vram = new ReadingBar(tr("GPU memory"), tr("GiB"), true);
            group->addWidget(vram);
            auto *clock = new ReadingBar(tr("GPU clock"), tr("MHz"), true);
            group->addWidget(clock);
            group->addWidget(heading);
            group->addStretch();
            gpus_.push_back({container, heading, usage, temperature, vram, clock});
        }
        auto &view = gpus_[i];
        if (view.name->text() != name) {
            view.name->setText(name);
            graphicsChanged = true;
        }
        view.name->setToolTip(address);
        view.usage->setValue(gpu.runtime == "suspended" ? tr("Suspended") : format(gpu.usage, "%"), fraction(gpu.usage));
        setTemperature(*view.temperature, gpu.temperature);
        view.vram->setValue(gpu.vram ? gpu.vram : gpu.sharedMemory);
        view.clock->setValue(gpu.clockMHz, displayMetric(gpu.currentClockMHz, tr("MHz")));
    }
    if (graphicsChanged)
        arrangeGraphics();
}

void Dashboard::arrangeGraphics()
{
    const int columns = gpus_.size() > 1 && width() >= 920 ? 2 : 1;
    graphicsDevices_->setColumnStretch(0, 1);
    graphicsDevices_->setColumnStretch(1, columns == 2 ? 1 : 0);
    const int labelWidth = qMax(1, (width() - 120) / 4 - 20);
    for (std::size_t i = 0; i < gpus_.size(); ++i) {
        auto &view = gpus_[i];
        int headingHeight = 0;
        if (columns == 2) {
            const auto rowStart = i - i % 2;
            for (auto j = rowStart; j < std::min(rowStart + 2, gpus_.size()); ++j)
                headingHeight = qMax(headingHeight, gpus_[j].name->heightForWidth(labelWidth));
        }
        view.name->setMinimumHeight(headingHeight);
        view.name->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        graphicsDevices_->removeWidget(view.container);
        graphicsDevices_->addWidget(view.container, int(i) / columns, int(i) % columns);
    }
}

void Dashboard::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int columns = event->size().width() >= 800 ? 2 : 1;
    if (columns != panelColumns_)
        arrangePanels(columns);
    const int modeColumns = columns == 2 ? 4 : 2;
    for (int i = 0; i < 4; ++i)
        modeLayout_->addWidget(modeButtons[i], i / modeColumns, i % modeColumns);
    resourceMeters_->setDirection(event->size().width() < 410 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    powerBody_->setDirection(columns == 2 ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    if (event->size().width() != event->oldSize().width())
        arrangeGraphics();
}

void Dashboard::arrangePanels(int columns)
{
    panelColumns_ = columns;
    for (auto *panel : panels_)
        panelsLayout_->removeWidget(panel);
    for (int column = 0; column < 2; ++column)
        panelsLayout_->setColumnStretch(column, column < columns ? (column == 0 ? 2 : 1) : 0);
    const auto widget = [&](OverviewPanel panel) { return panels_[static_cast<std::size_t>(panel)]; };
    panelsLayout_->setRowStretch(0, 2);
    panelsLayout_->setRowStretch(1, 0);
    panelsLayout_->setRowStretch(2, 0);
    panelsLayout_->setRowStretch(3, 0);
    panelsLayout_->addWidget(widget(OverviewPanel::Processor), 0, 0);
    panelsLayout_->addWidget(widget(OverviewPanel::Graphics), columns == 2 ? 0 : 1, columns - 1);
    panelsLayout_->addWidget(widget(OverviewPanel::Thermals), columns == 2 ? 1 : 2, 0, 1, columns);
    panelsLayout_->addWidget(widget(OverviewPanel::Power), columns == 2 ? 2 : 3, 0, 1, columns);
}

void Dashboard::updatePower(const QString &profile, const QString &conservation)
{
    profile_->setText(profile.isEmpty() ? tr("Unavailable") : profile);
    Q_UNUSED(conservation)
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

void applyConsoleTheme(QWidget &window, const QString &choice)
{
    const QColor accent(choice == "glacier" ? "#79c8ff" : choice == "lilac" ? "#c4a0ff"
                        : choice == "coral" ? "#ff967f" : "#c4f744");
    const auto tint = [&accent](const QColor &surface, double strength) {
        return QColor::fromRgbF(surface.redF()   * (1 - strength) + accent.redF()   * strength,
                                surface.greenF() * (1 - strength) + accent.greenF() * strength,
                                surface.blueF()  * (1 - strength) + accent.blueF()  * strength);
    };
    auto palette = QApplication::palette();
    palette.setColor(QPalette::Window, QColor("#0b0c0d"));
    palette.setColor(QPalette::WindowText, QColor("#f3f5f3"));
    palette.setColor(QPalette::Base, QColor("#141517"));
    palette.setColor(QPalette::AlternateBase, tint(QColor("#1c1e20"), .035));
    palette.setColor(QPalette::Text, palette.color(QPalette::WindowText));
    palette.setColor(QPalette::Button, QColor("#282b2c"));
    palette.setColor(QPalette::ButtonText, palette.color(QPalette::WindowText));
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::HighlightedText, QColor("#081223"));
    palette.setColor(QPalette::Link, QColor::fromHsvF(std::fmod(accent.hsvHueF() + .33, 1.0), .35, .91));
    palette.setColor(QPalette::Mid, QColor("#333638"));
    palette.setColor(QPalette::Shadow, QColor("#65758b"));
    palette.setColor(QPalette::PlaceholderText, QColor("#a7adae"));
    palette.setColor(QPalette::ToolTipBase, palette.color(QPalette::Base));
    palette.setColor(QPalette::ToolTipText, palette.color(QPalette::Text));
    const QColor disabledText("#8896a9");
    for (const auto role : {QPalette::ButtonText, QPalette::Text, QPalette::WindowText})
        palette.setColor(QPalette::Disabled, role, disabledText);
    QString style = QStringLiteral(R"(
        QWidget { color: @text; }
        QMainWindow, QScrollArea > QWidget > QWidget { background: @window; }
        QFrame#consoleSidebar, QListWidget#consoleNavigation { background: @base; }
        QFrame#consoleSidebar { border-right: 1px solid @mid; }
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
            color: @text; background: @accentSurface; border-left: 4px solid @accent;
        }
        QListWidget#consoleNavigation::item:focus { border: 1px solid @text; }

        QFrame#panel { background: @base; border: 1px solid @mid; border-radius: 12px; }
        QLabel#heading, QLabel#pageHeading { font-size: 24pt; font-weight: 700; }
        QLabel#pageHeading { padding: 18px 24px 0; }
        QLabel#panelTitle { font-size: 13pt; font-weight: 600; }
        QLabel#secondary, QLabel#graphInspectionTime { color: @muted; }
        QLabel#reading { font-weight: 600; }
        QLabel#metricValue { font-size: 13pt; font-weight: 700; }
        QLabel#monitorHeadline { font-size: 27pt; font-weight: 700; }
        QLabel#graphLegend { color: @muted; }
        QTreeWidget, QTableWidget { background: @base; alternate-background-color: @alternate; }
        QHeaderView::section { background: @accentSurface; color: @text; padding: 5px; border: 0; }
        QToolButton {
            background: @alternate; border: 1px solid @mid; border-radius: 6px; padding: 5px 6px;
        }
        QToolButton:hover { background: @button; }
        QToolButton:focus, QToolButton:checked { border: 1px solid @accent; }
        QToolButton:checked { background: @button; }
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
        QPushButton[modeControl="true"]:checked, QPushButton[primaryAction="true"]:enabled {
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
        QPushButton#historySeries:checked { background: @accentSurface; color: @text; border-color: @mid; }
        QPushButton#historySeries:hover { background: @button; }
        QPushButton#historySeries:focus { border-color: @accent; }

        QPlainTextEdit, QLineEdit, QComboBox, QSpinBox {
            background: @base;
            color: @text;
            border: 1px solid @mid;
            border-radius: 7px;
            padding: 6px 9px;
        }
        QPlainTextEdit:focus, QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: @accent; }
        QComboBox { padding-right: 24px; }
        QComboBox::drop-down { width: 23px; border-left: 1px solid @mid; }
        QComboBox::down-arrow { image: url(:/icons/chevron.svg); width: 12px; height: 12px; }
        QComboBox QAbstractItemView { background: @base; selection-background-color: @accent;
                                     selection-color: @highlightedText; padding: 4px; }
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
        QSlider::groove:vertical { width: 6px; background: @mid; border-radius: 3px; }
        QSlider::add-page:vertical { background: @accent; border-radius: 3px; }
        QSlider::handle:vertical {
            height: 16px; margin: 0 -6px; border: 2px solid @accent;
            border-radius: 9px; background: @base;
        }
        QSlider::handle:vertical:hover { background: @accentSurface; }
        QSlider:focus::handle:vertical { border-color: @text; }
        QSlider::add-page:vertical:disabled { background: @edge; }
        QSlider::handle:vertical:disabled { border-color: @edge; }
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
    style.replace(QStringLiteral("@accentSurface"), tint(palette.color(QPalette::Base), .15).name());
    style.replace(QStringLiteral("@accentHover"), accent.lighter(112).name());
    style.replace(QStringLiteral("@accentPressed"), accent.darker(112).name());
    style.replace(QStringLiteral("@accentText"), accent.name());
    style.replace(QStringLiteral("@accent"), palette.color(QPalette::Highlight).name());
    style.replace(QStringLiteral("@disabled"), palette.color(QPalette::Disabled, QPalette::ButtonText).name());
    QApplication::setPalette(palette);
    window.setPalette(palette);
    window.setStyleSheet(style);
}
