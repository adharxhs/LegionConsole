#include "monitor_pages.h"
#include "network_page.h"
#include "reading_bar.h"
#include "ui_format.h"

#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <numeric>
#include <set>
#include <utility>

namespace {
constexpr double GiB = 1024.0 * 1024 * 1024;
constexpr double MiB = 1024.0 * 1024;

QString text(const std::string &value) { return QString::fromStdString(value); }

legion::Value divide(legion::Value value, double scale)
{
    return value ? legion::Value{*value / scale} : legion::Value{};
}

QLabel *label(const QString &value, const char *name = "secondary")
{
    auto *widget = new QLabel(value);
    widget->setTextFormat(Qt::PlainText);
    widget->setWordWrap(true);
    widget->setObjectName(name);
    return widget;
}

QVBoxLayout *card(QVBoxLayout &body, const QString &title = {}, int stretch = 1)
{
    auto *frame = new QFrame;
    frame->setObjectName("panel");
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(8);
    if (!title.isEmpty())
        layout->addWidget(label(title, "panelTitle"));
    body.insertWidget(qMax(0, body.count() - 1), frame, stretch);
    return layout;
}

template<std::size_t N>
std::array<QLabel *, N> details(QVBoxLayout &parent, const std::array<QString, N> &names)
{
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    std::array<QLabel *, N> values{};
    for (std::size_t i = 0; i < N; ++i) {
        auto *tile = new QVBoxLayout;
        tile->setSpacing(2);
        tile->addWidget(label(names[i]));
        values[i] = label(QObject::tr("Waiting"), "reading");
        values[i]->setAccessibleName(names[i]);
        tile->addWidget(values[i]);
        grid->addLayout(tile, int(i / 2), int(i % 2));
    }
    for (int row = 0; row < int((N + 1) / 2); ++row)
        grid->setRowStretch(row, 1);
    parent.addLayout(grid, 1);
    return values;
}

QComboBox *deviceSelector(QVBoxLayout &layout, const QString &title)
{
    auto *row = new QHBoxLayout;
    auto *name = label(title, "panelTitle");
    auto *selector = new QComboBox;
    selector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    selector->setMinimumContentsLength(8);
    selector->setAccessibleName(title);
    selector->setEnabled(false);
    name->setBuddy(selector);
    row->addWidget(name);
    row->addWidget(selector, 1);
    layout.addLayout(row);
    return selector;
}

template<class Device>
void updateChoices(QComboBox &box, const std::vector<Device> &devices)
{
    const auto selected = box.currentData();
    const QSignalBlocker pause(&box);
    bool changed = box.count() != int(devices.size());
    for (int i = 0; !changed && i < box.count(); ++i)
        changed = box.itemData(i) != text(devices[i].key) || box.itemText(i) != text(devices[i].name);
    if (changed) {
        box.clear();
        for (const auto &device : devices)
            box.addItem(text(device.name), text(device.key));
        const int index = box.findData(selected);
        if (index >= 0)
            box.setCurrentIndex(index);
    }
    box.setEnabled(!devices.empty());
}

QString interfaceState(const std::string &state)
{
    if (state == "up")
        return QObject::tr("Up");
    if (state == "down")
        return QObject::tr("Down");
    if (state == "dormant")
        return QObject::tr("Dormant");
    if (state == "lowerlayerdown")
        return QObject::tr("No carrier");
    return QObject::tr("Unknown");
}
}

QString monitorKey(const char *category, const std::string &device, const char *metric)
{
    return QLatin1String(category) + '/' + text(device) + '/' + QLatin1String(metric);
}

QString processKey(legion::ProcessId id)
{
    return QStringLiteral("pid/%1/%2").arg(id.pid).arg(id.startTicks);
}

void recordMonitorHistory(LiveHistory &history, qint64 time, const legion::Snapshot &snapshot,
                          const legion::Indicators &indicators, const legion::SystemSample &system)
{
    LiveHistory::Readings readings{
        {"cpu/total", availableValue(snapshot[legion::CpuUsage])},
        {"cpu/temp", availableValue(snapshot[legion::CpuTemperature])},
        {"ram/percent", percentOf(indicators.ramGiB)},
        {"ram/used", indicators.ramGiB ? legion::Value{indicators.ramGiB->used} : legion::Value{}},
        {"swap/percent", percentOf(indicators.swapGiB)}
    };
    for (const auto &[id, usage] : indicators.cores)
        readings.emplace(QStringLiteral("cpu/%1").arg(id), availableValue(usage));
    for (const auto &gpu : indicators.gpus) {
        readings.emplace(monitorKey("gpu", gpu.address, "usage"), availableValue(gpu.usage));
        readings.emplace(monitorKey("gpu", gpu.address, "temperature"), availableValue(gpu.temperature));
    }
    for (const auto &net : system.networks) {
        readings.emplace(monitorKey("net", net.key, "rx"), divide(net.download, MiB));
        readings.emplace(monitorKey("net", net.key, "tx"), divide(net.upload, MiB));
    }
    double totalRead = 0, totalWrite = 0;
    bool completeRead = !system.drives.empty(), completeWrite = completeRead;
    for (const auto &drive : system.drives) {
        readings.emplace(monitorKey("disk", drive.key, "read"), divide(drive.readBytes, MiB));
        readings.emplace(monitorKey("disk", drive.key, "write"), divide(drive.writeBytes, MiB));
        readings.emplace(monitorKey("disk", drive.key, "reads"), drive.reads);
        readings.emplace(monitorKey("disk", drive.key, "writes"), drive.writes);
        readings.emplace(monitorKey("disk", drive.key, "active"), drive.activePercent);
        completeRead &= drive.readBytes.has_value();
        completeWrite &= drive.writeBytes.has_value();
        totalRead += drive.readBytes.value_or(0);
        totalWrite += drive.writeBytes.value_or(0);
    }
    readings.emplace("disk/total/read", completeRead ? legion::Value{totalRead / MiB} : legion::Value{});
    readings.emplace("disk/total/write", completeWrite ? legion::Value{totalWrite / MiB} : legion::Value{});
    for (const auto &process : system.processes) {
        const auto key = processKey(process.id);
        readings.emplace(key + "/cpu", process.cpuPercent);
        readings.emplace(key + "/ram", divide(process.memoryBytes, MiB));
    }
    history.record(time, readings);
}

MonitorPage::MonitorPage(QWidget *parent) : QScrollArea(parent)
{
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    auto *content = new QWidget;
    body_ = new QVBoxLayout(content);
    body_->setContentsMargins(24, 16, 24, 22);
    body_->setSpacing(12);
    body_->addSpacing(0);
    setWidget(content);
}

CpuPage::CpuPage(const LiveHistory &history)
{
    auto *meterCard = card(*body_, tr("CPU utilization"), 0);
    auto *threads = card(*body_, tr("Logical CPUs"), 2);
    coresPanel_ = threads->parentWidget();
    coresPanel_->setAccessibleName(tr("Logical CPU readings"));
    coresPanel_->setMinimumHeight(270);
    auto *overview = card(*body_);
    historyPanel_ = overview->parentWidget();
    body_->removeWidget(coresPanel_);
    body_->removeWidget(historyPanel_);
    cpuPanels_ = new QGridLayout;
    cpuPanels_->setSpacing(12);
    cpuPanels_->addWidget(coresPanel_, 0, 0);
    cpuPanels_->addWidget(historyPanel_, 1, 0);
    cpuPanels_->setRowStretch(0, 2);
    cpuPanels_->setRowStretch(1, 1);
    body_->insertLayout(body_->count() - 1, cpuPanels_, 1);
    total_ = new LiveGraph(history, tr("CPU utilization history"), {{tr("Overall CPU"), "%"}}, 100, true);
    total_->setKeys({"cpu/total"});
    overview->addWidget(total_, 1);
    summary_ = label(tr("Waiting for CPU readings"), "reading");
    meterCard->addWidget(total_->meterWidget());
    meterCard->addWidget(summary_);
    selection_ = label(tr("Choose a logical CPU to expand its history"));
    threads->addWidget(selection_);
    cores_ = new QGridLayout;
    cores_->setSpacing(6);
    threads->addLayout(cores_, 1);
    detail_ = new LiveGraph(history, tr("Selected logical CPU"), {{tr("Utilization"), "%"}}, 100);
    auto *coreHistory = card(*body_);
    coreHistory->addWidget(detail_, 1);
    detailPanel_ = coreHistory->parentWidget();
    detailPanel_->hide();
}

void CpuPage::updateReadings(const legion::Snapshot &snapshot, const legion::Indicators &indicators,
                             const legion::SystemSample &system)
{
    total_->refresh();
    legion::Value average;
    if (indicators.cpuClockMHz) {
        average = indicators.cpuClockMHz->used;
    } else if (!system.coreClockMHz.empty()) {
        const auto total = std::accumulate(system.coreClockMHz.begin(), system.coreClockMHz.end(), 0.0,
                                           [](double sum, const auto &pair) { return sum + pair.second; });
        average = total / system.coreClockMHz.size();
    }
    summary_->setText(tr("Average clock  %1     ·     Temperature  %2")
        .arg(displayMetric(average, "MHz"),
             displayMetric(availableValue(snapshot[legion::CpuTemperature]), "°C")));
    std::set<unsigned> present;
    bool rearrange = false;
    for (const auto &[id, usage] : indicators.cores) {
        present.insert(id);
        const auto [it, inserted] = buttons_.try_emplace(id, nullptr);
        if (inserted) {
            auto *button = new QToolButton;
            button->setCheckable(true);
            button->setObjectName("coreUsageCell");
            button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            button->setCursor(Qt::PointingHandCursor);
            it->second = button;
            connect(button, &QToolButton::clicked, this, [this, id](bool checked) {
                selected_ = checked ? std::optional{id} : std::nullopt;
                for (const auto &[core, control] : buttons_)
                    control->setChecked(selected_ == core);
                selection_->setText(checked ? tr("CPU %1 history").arg(id)
                                            : tr("Choose a logical CPU to expand its history"));
                detail_->setKeys(checked ? QStringList{QStringLiteral("cpu/%1").arg(id)} : QStringList{});
                detailPanel_->setVisible(checked);
            });
            rearrange = true;
        }
        auto &button = *it->second;
        const auto clock = system.coreClockMHz.find(id);
        const auto load = usage.status == legion::Status::Available ? displayMetric(usage.value, "%") : tr("—");
        const auto frequency = clock != system.coreClockMHz.end() ? displayMetric(clock->second, "MHz") : tr("— MHz");
        button.setText(tr("CPU %1   %2\n%3").arg(id).arg(load, frequency));
        const auto palette = window()->palette();
        const auto base = palette.color(QPalette::AlternateBase);
        const auto accent = palette.color(QPalette::Highlight);
        const double intensity = usage.status == legion::Status::Available
            ? std::clamp(usage.value, 0.0, 100.0) * 0.0038 : 0;
        const auto mix = [intensity](int low, int high) { return qRound(low + (high - low) * intensity); };
        const QColor fill(mix(base.red(), accent.red()), mix(base.green(), accent.green()), mix(base.blue(), accent.blue()));
        const auto style = QStringLiteral(
            "QToolButton#coreUsageCell { background: %1; border: 1px solid %2; border-radius: 6px; padding: 8px; font-size: 14px; }"
            "QToolButton#coreUsageCell:hover, QToolButton#coreUsageCell:checked { border-color: %3; }"
            "QToolButton#coreUsageCell:focus { border-color: %4; }")
            .arg(fill.name(), palette.color(QPalette::Mid).name(), accent.name(), palette.color(QPalette::Text).name());
        if (style != button.styleSheet())
            button.setStyleSheet(style);
        button.setAccessibleName(tr("CPU %1, %2, %3").arg(id).arg(load, frequency));
    }
    for (auto it = buttons_.begin(); it != buttons_.end();) {
        if (present.contains(it->first)) {
            ++it;
            continue;
        }
        delete it->second;
        it = buttons_.erase(it);
        rearrange = true;
    }
    if (selected_ && !present.contains(*selected_)) {
        selected_.reset();
        detail_->setKeys({});
        detailPanel_->hide();
    }
    if (!selected_)
        selection_->setText(present.empty() ? tr("No logical CPU readings")
                                           : tr("Choose a logical CPU to expand its history"));
    if (rearrange) {
        placeCpus(columns_);
        std::vector<LiveGraph::Series> series{{tr("Overall CPU"), "%"}};
        QStringList keys{"cpu/total"};
        for (const auto id : present) {
            series.push_back({tr("CPU %1").arg(id), "%"});
            keys << QStringLiteral("cpu/%1").arg(id);
        }
        total_->setSeries(std::move(series), std::move(keys));
    }
    detail_->refresh();
}

void CpuPage::resizeEvent(QResizeEvent *event)
{
    MonitorPage::resizeEvent(event);
    const bool wide = viewport()->width() >= 1050;
    if (cpuPanels_ && wide != wideCpuPanels_) {
        wideCpuPanels_ = wide;
        cpuPanels_->removeWidget(historyPanel_);
        cpuPanels_->addWidget(historyPanel_, wide ? 0 : 1, wide ? 1 : 0);
        cpuPanels_->setColumnStretch(0, wide ? 3 : 1);
        cpuPanels_->setColumnStretch(1, wide ? 2 : 0);
        cpuPanels_->setRowStretch(1, wide ? 0 : 1);
    }
    const int available = viewport()->width() - 90;
    const int columns = qBound(2, (wide ? available * 3 / 5 : available) / 135, 6);
    if (cores_ && columns_ != columns)
        placeCpus(columns);
}

void CpuPage::placeCpus(int columns)
{
    columns_ = columns;
    const auto count = int(buttons_.size());
    if (count >= 5 && count <= 8)
        columns = std::min(columns, 4);
    const int rows = qMax(1, (count + columns - 1) / columns);
    const int rowWidth = qMax(1, (count + rows - 1) / rows);
    for (int column = 0; column < 8; ++column)
        cores_->setColumnStretch(column, column < rowWidth ? 1 : 0);
    for (int row = 0; row < qMax(rows, cores_->rowCount()); ++row)
        cores_->setRowStretch(row, row < rows ? 1 : 0);
    int i = 0;
    for (const auto &[id, button] : buttons_) {
        cores_->removeWidget(button);
        cores_->addWidget(button, i / rowWidth, i % rowWidth);
        ++i;
    }
}

MemoryPage::MemoryPage(const LiveHistory &history)
{
    auto *meterCard = card(*body_, {}, 0);
    auto *meterRow = new QHBoxLayout;
    meterRow->setSpacing(18);
    meterCard->addLayout(meterRow);
    ram_ = new LiveGraph(history, tr("RAM history"), {{tr("Used RAM"), "%"}}, 100, true);
    ram_->setKeys({"ram/percent"});
    swap_ = new LiveGraph(history, tr("Swap history"), {{tr("Used swap"), "%"}}, 100, true);
    swap_->setKeys({"swap/percent"});
    auto *ramPanel = new QVBoxLayout;
    auto *swapPanel = new QVBoxLayout;
    meterRow->addLayout(ramPanel, 1);
    meterRow->addLayout(swapPanel, 1);
    ramPanel->addWidget(label(tr("RAM utilization"), "panelTitle"));
    ramPanel->addWidget(ram_->meterWidget());
    ramCapacity_ = new ReadingBar(tr("RAM used / total"), tr("GiB"), true);
    ramCapacity_->setStyleSheet(QStringLiteral("QLabel { font-size: 11pt; }"));
    ramPanel->addWidget(ramCapacity_);
    ramFacts_ = label({}, "memoryFacts");
    ramPanel->addWidget(ramFacts_);
    swapPanel->addWidget(label(tr("Swap utilization"), "panelTitle"));
    swapPanel->addWidget(swap_->meterWidget());
    swapCapacity_ = new ReadingBar(tr("Swap used / total"), tr("GiB"), true);
    swapCapacity_->setStyleSheet(QStringLiteral("QLabel { font-size: 11pt; }"));
    swapPanel->addWidget(swapCapacity_);
    swapFacts_ = label({}, "memoryFacts");
    swapPanel->addWidget(swapFacts_);
    historyLayout_ = new QGridLayout;
    historyLayout_->setSpacing(16);
    historyLayout_->addWidget(ram_, 0, 0);
    historyLayout_->addWidget(swap_, 1, 0);
    historyLayout_->setRowStretch(0, 1);
    historyLayout_->setRowStretch(1, 1);
    historyLayout_->setColumnStretch(0, 1);
    card(*body_, {}, 2)->addLayout(historyLayout_, 1);
}

void MemoryPage::resizeEvent(QResizeEvent *event)
{
    MonitorPage::resizeEvent(event);
    const bool wide = viewport()->width() >= 850;
    if (!historyLayout_ || wide == wideHistory_)
        return;
    wideHistory_ = wide;
    historyLayout_->removeWidget(swap_);
    historyLayout_->addWidget(swap_, wide ? 0 : 1, wide ? 1 : 0);
    historyLayout_->setColumnStretch(1, wide ? 1 : 0);
    historyLayout_->setRowStretch(1, wide ? 0 : 1);
}

void MemoryPage::updateReadings(const legion::Indicators &indicators, const legion::SystemSample &system)
{
    const auto ram = indicators.ramGiB;
    const auto swap = indicators.swapGiB;
    ramCapacity_->setValue(ram);
    swapCapacity_->setValue(swap, swap && swap->total == 0 ? tr("Swap is disabled") : tr("Unavailable"));
    ramFacts_->setText(tr("Available  %1 · Cache  %2")
        .arg(displayMetric(divide(system.availableMemory, GiB), "GiB"),
             displayMetric(divide(system.cachedMemory, GiB), "GiB")));
    swapFacts_->setText(swap && swap->total == 0 ? QString()
        : tr("Free  %1").arg(displayMetric(swap ? legion::Value{swap->total - swap->used} : legion::Value{}, "GiB")));
    ram_->refresh();
    swap_->refresh();
}

GraphicsPage::GraphicsPage(const LiveHistory &history) : history_(history)
{
    empty_ = label(tr("Waiting for GPU discovery"));
    body_->insertWidget(0, empty_);
}

void GraphicsPage::updateReadings(const legion::Indicators &indicators)
{
    std::set<std::string> present;
    empty_->setVisible(indicators.gpus.empty());
    empty_->setText(tr("No graphics devices detected"));
    for (const auto &gpu : indicators.gpus) {
        present.insert(gpu.address);
        const auto address = text(gpu.address);
        const auto [it, inserted] = cards_.try_emplace(gpu.address);
        auto &view = it->second;
        if (inserted) {
            auto *layout = card(*body_);
            view.widget = layout->parentWidget();
            view.title = label({}, "panelTitle");
            layout->addWidget(view.title);
            view.state = label({});
            layout->addWidget(view.state);
            view.load = new LiveGraph(history_, tr("GPU utilization history"),
                                      {{tr("Usage"), "%"}, {tr("Temperature"), "°C"}}, 100, true);
            view.load->setKeys({monitorKey("gpu", gpu.address, "usage"), monitorKey("gpu", gpu.address, "temperature")});
            layout->addWidget(view.load->meterWidget());
            view.vram = new ReadingBar(tr("VRAM used / total"), tr("GiB"), true);
            layout->addWidget(view.vram);
            view.details = details(*layout, std::array{tr("Shared memory"), tr("Graphics clock"),
                                                        tr("Temperature"), tr("Power draw")});
            layout->addWidget(view.load, 1);
        }
        view.title->setText(gpu.name.empty() ? address : text(gpu.name));
        const bool suspended = gpu.runtime == "suspended";
        view.state->setText(suspended ? tr("%1  ·  Suspended").arg(address) :
                           tr("%1  ·  Runtime state %2").arg(address, gpu.runtime.empty() ? tr("unavailable") : text(gpu.runtime)));
        view.vram->setValue(gpu.vram);
        view.vram->setVisible(gpu.vram && gpu.vram->total > 0);
        const std::array values{
            displayCapacity(gpu.sharedMemory, "GiB"),
            displayMetric(gpu.currentClockMHz, "MHz"),
            displayMetric(availableValue(gpu.temperature), "°C"),
            displayMetric(availableValue(gpu.watts), "W") + (gpu.packagePower ? tr(" (SoC)") : QString())
        };
        for (std::size_t i = 0; i < values.size(); ++i)
            view.details[i]->setText(values[i]);
        view.load->refresh();
    }
    for (auto it = cards_.begin(); it != cards_.end();) {
        if (present.contains(it->first)) {
            ++it;
            continue;
        }
        delete it->second.widget;
        it = cards_.erase(it);
    }
}

NetworkMonitorPage::NetworkMonitorPage(const LiveHistory &history, bool simulated)
{
    auto *interface = card(*body_);
    interfaces_ = deviceSelector(*interface, tr("Interface"));
    details_ = label(tr("Waiting for interface discovery"), "reading");
    interface->addWidget(details_);
    traffic_ = new LiveGraph(history, tr("Measured throughput"), {{tr("Download"), "MiB/s"}, {tr("Upload"), "MiB/s"}});
    interface->addWidget(traffic_, 1);
    auto *status = card(*body_, tr("Connection and Wi-Fi radio"));
    auto *controls = makeNetworkPage(simulated);
    controls->layout()->setContentsMargins(0, 0, 0, 0);
    status->addWidget(controls);
    connect(interfaces_, &QComboBox::currentIndexChanged, this, [this] { showInterface(); });
}

void NetworkMonitorPage::updateReadings(const legion::SystemSample &system)
{
    networks_ = system.networks;
    std::ranges::sort(networks_, [](const auto &left, const auto &right) {
        return std::pair{left.state != "up", left.name} < std::pair{right.state != "up", right.name};
    });
    updateChoices(*interfaces_, networks_);
    showInterface();
}

void NetworkMonitorPage::showInterface()
{
    const auto index = interfaces_->currentIndex();
    traffic_->setVisible(index >= 0);
    if (index < 0) {
        details_->setText(tr("No Wi-Fi or Ethernet interfaces detected"));
        traffic_->setKeys({});
        return;
    }
    const auto &net = networks_.at(index);
    auto description = tr("%1  ·  %2\nNegotiated link speed  %3")
        .arg(net.wireless ? tr("Wi-Fi") : tr("Ethernet"), interfaceState(net.state), displayMetric(net.linkMbps, "Mb/s"));
    if (!net.connection.empty())
        description += tr("\nConnected to %1").arg(text(net.connection));
    if (net.wireless)
        description += tr("\nSignal strength  %1").arg(net.signalDbm ? displayMetric(net.signalDbm, "dBm")
                                                                     : displayMetric(net.signalPercent, "%"));
    details_->setText(description);
    traffic_->setKeys({monitorKey("net", net.key, "rx"), monitorKey("net", net.key, "tx")});
    traffic_->refresh();
}

StoragePage::StoragePage(const LiveHistory &history, bool simulated) : simulated_(simulated)
{
    auto *drive = card(*body_, {}, 3);
    drives_ = deviceSelector(*drive, tr("Physical drive"));
    details_ = label(tr("Waiting for drive discovery"), "reading");
    auto *driveActions = new QHBoxLayout;
    driveActions->addWidget(details_, 1);
    checkHealth_ = new QPushButton(tr("Check Health"));
    checkHealth_->setObjectName("checkDriveHealth");
    checkHealth_->setEnabled(false);
    driveActions->addWidget(checkHealth_);
    drive->addLayout(driveActions);
    healthPanel_ = new QWidget;
    healthPanel_->setObjectName("driveHealthResults");
    auto *healthLayout = new QVBoxLayout(healthPanel_);
    healthLayout->setContentsMargins(0, 4, 0, 8);
    healthStatus_ = label({}, "panelTitle");
    healthStatus_->setObjectName("driveHealthStatus");
    healthLayout->addWidget(healthStatus_);
    healthTimestamp_ = label({});
    healthLayout->addWidget(healthTimestamp_);
    healthMetrics_ = new QWidget;
    auto *metricLayout = new QVBoxLayout(healthMetrics_);
    metricLayout->setContentsMargins(0, 0, 0, 0);
    healthValues_ = details(*metricLayout, std::array{tr("Endurance used"), tr("Available spare"),
        tr("Lifetime host writes"), tr("Lifetime host reads"), tr("Temperature"),
        tr("Power-on hours"), tr("Media errors / bad sectors"), tr("Error log entries")});
    healthLayout->addWidget(healthMetrics_);
    drive->addWidget(healthPanel_);
    healthPanel_->hide();
    connect(checkHealth_, &QPushButton::clicked, this, &StoragePage::checkDriveHealth);
    connect(&healthWatcher_, &QFutureWatcherBase::finished, this, [this] {
        const auto checkedDrive = std::exchange(requestedHealthDrive_, {});
        if (checkedDrive == selectedHealthDrive_)
            showDriveHealth(healthWatcher_.result());
        checkHealth_->setEnabled(!selectedHealthDrive_.isEmpty());
        checkHealth_->setText(tr("Check Health"));
    });
    traffic_ = new LiveGraph(history, tr("Drive throughput"), {{tr("Read"), "MiB/s"}, {tr("Write"), "MiB/s"}});
    operations_ = new LiveGraph(history, tr("I/O operations"), {{tr("Reads"), "ops/s"}, {tr("Writes"), "ops/s"}});
    active_ = new LiveGraph(history, tr("Active time"), {{tr("Busy"), "%"}}, 100);
    driveGraphs_ = new QGridLayout;
    driveGraphs_->setSpacing(14);
    drive->addLayout(driveGraphs_, 1);
    arrangeDriveGraphs(false);
    aggregate_ = new LiveGraph(history, tr("All physical drives"), {{tr("Read"), "MiB/s"}, {tr("Write"), "MiB/s"}});
    aggregate_->setKeys({"disk/total/read", "disk/total/write"});
    auto *aggregateCard = card(*body_);
    aggregatePanel_ = aggregateCard->parentWidget();
    aggregateCard->addWidget(aggregate_, 1);
    auto *mounts = card(*body_, tr("Mounted volumes"));
    volumes_ = new QTableWidget(0, 4);
    volumes_->setAccessibleName(tr("Mounted volume space"));
    volumes_->setHorizontalHeaderLabels({tr("Mount point"), tr("Used"), tr("Available"), tr("Total")});
    volumes_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    volumes_->verticalHeader()->hide();
    volumes_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    volumes_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    volumes_->horizontalHeader()->setDefaultSectionSize(96);
    volumes_->setMinimumHeight(160);
    volumes_->setAlternatingRowColors(true);
    mounts->addWidget(volumes_);
    connect(drives_, &QComboBox::currentIndexChanged, this, [this] { showDrive(); });
}

void StoragePage::resizeEvent(QResizeEvent *event)
{
    MonitorPage::resizeEvent(event);
    const bool wide = viewport()->width() >= 850;
    if (driveGraphs_ && wide != wideGraphs_)
        arrangeDriveGraphs(wide);
}

void StoragePage::arrangeDriveGraphs(bool wide)
{
    wideGraphs_ = wide;
    for (auto *graph : {traffic_, operations_, active_})
        driveGraphs_->removeWidget(graph);
    driveGraphs_->setColumnStretch(0, 1);
    driveGraphs_->setColumnStretch(1, wide ? 1 : 0);
    driveGraphs_->setRowStretch(0, 1);
    driveGraphs_->setRowStretch(1, 1);
    driveGraphs_->setRowStretch(2, wide ? 0 : 1);
    driveGraphs_->addWidget(traffic_, 0, 0);
    driveGraphs_->addWidget(operations_, wide ? 0 : 1, wide ? 1 : 0);
    driveGraphs_->addWidget(active_, wide ? 1 : 2, 0, 1, wide ? 2 : 1);
}

void StoragePage::updateReadings(const legion::SystemSample &system)
{
    devices_ = system.drives;
    std::ranges::sort(devices_, {}, &legion::DriveSample::name);
    updateChoices(*drives_, devices_);
    showDrive();
    aggregatePanel_->setVisible(!devices_.empty());
    aggregate_->refresh();

    volumes_->setRowCount(system.volumes.empty() ? 1 : int(system.volumes.size()));
    if (system.volumes.empty()) {
        volumes_->clearContents();
        volumes_->setItem(0, 0, new QTableWidgetItem(tr("No local volumes")));
    }
    for (std::size_t i = 0; i < system.volumes.size(); ++i) {
        const auto &volume = system.volumes[i];
        const std::array values{text(volume.path), displayMetric(divide(volume.used, GiB), "GiB"),
                                displayMetric(divide(volume.available, GiB), "GiB"),
                                displayMetric(divide(volume.total, GiB), "GiB")};
        for (std::size_t j = 0; j < values.size(); ++j) {
            auto *item = volumes_->item(int(i), int(j));
            if (!item) {
                item = new QTableWidgetItem;
                volumes_->setItem(int(i), int(j), item);
            }
            item->setText(values[j]);
            if (j == 0)
                item->setToolTip(text(volume.source));
        }
    }
}

void StoragePage::checkDriveHealth()
{
    const int index = drives_->currentIndex();
    if (index < 0 || !requestedHealthDrive_.isEmpty())
        return;

    requestedHealthDrive_ = selectedHealthDrive_;
    checkHealth_->setEnabled(false);
    checkHealth_->setText(tr("Checking…"));
    healthPanel_->hide();
    const auto name = text(devices_.at(index).name);
    const bool simulated = simulated_;
    healthWatcher_.setFuture(QtConcurrent::run([name, simulated] {
        return simulated ? legion::simulateDriveHealth(name) : legion::readDriveHealth(name);
    }));
}

void StoragePage::showDriveHealth(const legion::DriveHealth &health)
{
    const bool available = health.sampledAt > 0;
    const auto status = health.state == legion::DriveHealth::State::NoWarning
        ? tr("SMART reports no current warning")
        : health.state == legion::DriveHealth::State::Warning
            ? tr("SMART reports a drive warning") : tr("SMART health status unavailable");
    healthStatus_->setText(simulated_ && available ? tr("Simulated · %1").arg(status) : status);
    if (health.warnings.isEmpty())
        healthStatus_->setToolTip({});
    else
        healthStatus_->setToolTip(health.warnings.join(", "));

    const auto stamp = available
        ? formatClockTime(*window(), QDateTime::fromSecsSinceEpoch(health.sampledAt), true) : QString();
    healthTimestamp_->setText(available
        ? health.refreshFailed ? tr("Latest available SMART reading from %1. A fresh reading was unavailable.").arg(stamp)
                               : tr("SMART reading from %1").arg(stamp)
        : tr("No SMART data was available for this drive."));
    const auto count = [](std::optional<quint64> value) {
        return value ? QLocale().toString(*value) : tr("Unavailable");
    };
    const auto percentage = [](std::optional<quint64> value) {
        return value ? formatPercent(double(*value)) : tr("Unavailable");
    };
    const auto terabytes = [](std::optional<quint64> bytes) {
        return displayMetric(bytes ? legion::Value{*bytes / 1e12} : legion::Value{}, "TB");
    };
    const std::array values{percentage(health.wearPercent), percentage(health.sparePercent),
        terabytes(health.bytesWritten), terabytes(health.bytesRead),
        displayMetric(health.temperatureC, "°C"), count(health.powerOnHours),
        count(health.mediaErrors ? health.mediaErrors : health.badSectors), count(health.errorLogEntries)};
    for (std::size_t i = 0; i < healthValues_.size(); ++i)
        healthValues_[i]->setText(values[i]);
    healthMetrics_->setVisible(available);
    healthPanel_->show();
}

void StoragePage::showDrive()
{
    const auto index = drives_->currentIndex();
    const auto selected = index >= 0 ? text(devices_.at(index).key) : QString();
    if (selected != selectedHealthDrive_) {
        selectedHealthDrive_ = selected;
        healthPanel_->hide();
    }
    checkHealth_->setEnabled(index >= 0 && requestedHealthDrive_.isEmpty());
    for (auto *graph : {traffic_, operations_, active_})
        graph->setVisible(index >= 0);
    if (index < 0) {
        details_->setText(tr("No physical drives detected"));
        return;
    }
    const auto &drive = devices_.at(index);
    details_->setText(drive.model.empty() ? text(drive.name) : tr("%1  ·  %2").arg(text(drive.name), text(drive.model)));
    const auto key = [&](const char *metric) { return monitorKey("disk", drive.key, metric); };
    traffic_->setKeys({key("read"), key("write")});
    operations_->setKeys({key("reads"), key("writes")});
    active_->setKeys({key("active")});
    for (auto *graph : {traffic_, operations_, active_})
        graph->refresh();
}
