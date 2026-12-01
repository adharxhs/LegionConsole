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
            painter.setPen(QPen(palette().color(QPalette::Mid), 5, Qt::SolidLine, Qt::RoundCap));
            painter.drawArc(arc, start, span);
            if (fraction && *fraction > 0) {
                painter.setPen(QPen(palette().color(QPalette::Highlight), 5, Qt::SolidLine, Qt::RoundCap));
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
    const auto style = QStringLiteral("background: %1; color: %2; border-radius: 5px; padding: 4px 3px;")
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
    const bool dark = label.palette().color(QPalette::Window).lightness() < 128;
    const auto foreground = QColor::fromHsvF(hue / 360, dark ? .52 : .9, dark ? .99 : .33);
    const auto background = QColor::fromHsvF(hue / 360, dark ? .55 : .20, dark ? .22 : .96);
    label.setStyleSheet(QStringLiteral("color: %1; background: %2; border-radius: 7px; padding: 5px 9px;")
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
    const QString navigationStyle = QStringLiteral(R"(
        QFrame#consoleSidebar { background: palette(base); border-right: 1px solid palette(mid); }
        QLabel#consoleBrand { font-size: 13pt; font-weight: 700; padding-left: 7px; }
        QListWidget#consoleNavigation { background: palette(base); outline: 0; }
        QListWidget#consoleNavigation::item { padding: 0 9px; border-radius: 7px; }
        QListWidget#consoleNavigation::item:hover:!selected { background: palette(alternate-base); }
        QListWidget#consoleNavigation::item:selected {
            color: palette(highlighted-text); background: palette(highlight);
        }
        QListWidget#consoleNavigation::item:focus { border: 1px solid palette(mid); }
    )");
    window.setStyleSheet(navigationStyle);
    window.setPalette(QApplication::palette());
    if (appearance == ConsoleAppearance::System)
        return;

    const bool light = appearance == ConsoleAppearance::Light;
    if (light) {
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Window, QColor("#f1f4f6"));
        palette.setColor(QPalette::WindowText, QColor("#14252d"));
        palette.setColor(QPalette::Base, QColor("#ffffff"));
        palette.setColor(QPalette::AlternateBase, QColor("#f2f5f6"));
        palette.setColor(QPalette::Text, QColor("#14252d"));
        palette.setColor(QPalette::Button, QColor("#e1e8ea"));
        palette.setColor(QPalette::ButtonText, QColor("#14252d"));
        palette.setColor(QPalette::Highlight, QColor("#00796f"));
        palette.setColor(QPalette::HighlightedText, Qt::white);
        palette.setColor(QPalette::Mid, QColor("#bbc9cd"));
        window.setPalette(palette);
        window.setStyleSheet(navigationStyle + QStringLiteral(R"(
            QFrame#panel { background: #ffffff; border: 1px solid #c5d1d5; border-radius: 12px; }
            QLabel#heading { font-size: 19pt; font-weight: 700; }
            QLabel#panelTitle { font-size: 13pt; font-weight: 650; }
            QLabel#secondary { color: #4b5e67; }
            QLabel#reading { font-weight: 600; }
            QProgressBar { border: 0; border-radius: 3px; background: #d4dfe1; }
            QProgressBar::chunk { border-radius: 3px; background: #00796f; }
        )"));
        return;
    }

    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::Window, QColor("#10181f"));
    palette.setColor(QPalette::WindowText, QColor("#e9f1f5"));
    palette.setColor(QPalette::Base, QColor("#151f27"));
    palette.setColor(QPalette::AlternateBase, QColor("#1a252e"));
    palette.setColor(QPalette::Text, QColor("#e9f1f5"));
    palette.setColor(QPalette::Button, QColor("#1c2a34"));
    palette.setColor(QPalette::ButtonText, QColor("#e9f1f5"));
    palette.setColor(QPalette::Highlight, QColor("#6bdccd"));
    palette.setColor(QPalette::Mid, QColor("#38454e"));
    palette.setColor(QPalette::HighlightedText, QColor("#10181f"));
    window.setPalette(palette);

    window.setStyleSheet(navigationStyle + QStringLiteral(R"(
        QWidget { color: #e9f1f5; }
        QMainWindow, QScrollArea > QWidget > QWidget { background: #10181f; }
        QFrame#consoleSidebar, QListWidget#consoleNavigation { background: #151f27; }
        QFrame#consoleSidebar { border-right-color: #314049; }
        QListWidget#consoleNavigation::item:hover:!selected { background: #223541; }
        QListWidget#consoleNavigation::item:selected { color: #10181f; background: #86e5d8; }
        QFrame#panel { background: #1a252e; border: 1px solid #314049; border-radius: 12px; }
        QLabel#heading { font-size: 19pt; font-weight: 700; }
        QLabel#panelTitle { font-size: 13pt; font-weight: 650; }
        QLabel#secondary { color: #aabcc8; }
        QLabel#reading { font-weight: 600; }
        QProgressBar { border: 0; border-radius: 3px; background: #38454e; }
        QProgressBar::chunk { border-radius: 3px; background: #81e0d3; }
        QTableWidget { border: 1px solid #314049; gridline-color: #314049; }
        QHeaderView::section { background: #1c2a34; color: #e9f1f5; padding: 6px; border: 0; }
        QPlainTextEdit, QComboBox, QPushButton {
            background: #1c2a34; border: 1px solid #435765; border-radius: 6px; padding: 8px 12px;
        }
        QPushButton:hover { background: #273b48; }
        QPushButton:focus, QComboBox:focus, QPlainTextEdit:focus { border-color: #6bdccd; }
        QPushButton:disabled, QComboBox:disabled { color: #8798a4; }
    )"));
}
