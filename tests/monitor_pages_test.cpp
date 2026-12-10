#include "console_navigation.h"
#include "dashboard.h"
#include "linux_telemetry.h"
#include "monitor_pages.h"
#include "network_page.h"
#include "nvidia_telemetry.h"
#include "process_page.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDateTime>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QProgressBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QTableWidget>
#include <QTest>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>

namespace {
QLabel *labelContaining(const QWidget &page, const QString &value)
{
    const auto labels = page.findChildren<QLabel *>();
    const auto found = std::ranges::find_if(labels, [&value](const auto *label) { return label->text().contains(value); });
    return found == labels.end() ? nullptr : *found;
}

QPushButton *buttonText(const QWidget &page, const QString &text)
{
    const auto buttons = page.findChildren<QPushButton *>();
    const auto found = std::ranges::find_if(buttons, [&text](const auto *button) { return button->text() == text; });
    return found == buttons.end() ? nullptr : *found;
}

void capture(QWidget &window, const QString &name)
{
    const auto destination = qEnvironmentVariable("LEGION_MONITOR_TEST_CAPTURES");
    if (!destination.isEmpty() && QDir().mkpath(destination))
        window.grab().save(QDir(destination).filePath(name + ".png"));
}
}

class MonitorPagesTest : public QObject {
    Q_OBJECT

    static void verifyCpuLayout(CpuPage &cpu)
    {
        const auto *coreCell = cpu.findChild<QToolButton *>("coreUsageCell");
        const auto *overall = cpu.findChild<QWidget *>("utilizationDial");
        const auto *historyPlot = cpu.findChild<QWidget *>("livePlot");
        QVERIFY(coreCell && overall && historyPlot);
        const auto *meterPanel = overall->parentWidget();
        const auto *corePanel = coreCell->parentWidget();
        const auto *historyPanel = historyPlot->parentWidget()->parentWidget();
        const auto meterTop = meterPanel->mapTo(&cpu, QPoint{});
        const auto coreTop = corePanel->mapTo(&cpu, QPoint{});
        const auto historyTop = historyPanel->mapTo(&cpu, QPoint{});
        QCOMPARE(coreTop.y(), meterTop.y());
        QCOMPARE(corePanel->height(), meterPanel->height());
        QVERIFY(coreTop.x() >= meterTop.x() + meterPanel->width());
        QCOMPARE(historyTop.x(), meterTop.x());
        QVERIFY(historyTop.y() >= coreTop.y() + corePanel->height());
        QCOMPARE(historyPanel->width(), coreTop.x() - meterTop.x() + corePanel->width());
    }

private slots:
    void switchesAccentAndDefaultsToLime()
    {
        QWidget window;
        for (const auto &[key, color] : std::array<std::pair<QString, QColor>, 5>{{
                 {"glacier", QColor("#79c8ff")}, {"lilac", QColor("#c4a0ff")}, {"coral", QColor("#ff967f")},
                 {"lime", QColor("#c4f744")}, {"", QColor("#c4f744")}}}) {
            applyConsoleTheme(window, key);
            QCOMPARE(window.palette().highlight().color(), color);
            QCOMPARE(QApplication::palette().highlight().color(), color);
        }
    }

    void resizesAndRendersEveryMonitoringTab_data()
    {
        QTest::addColumn<bool>("physical");
        QTest::addColumn<bool>("discreteOnly");
        QTest::newRow("hybrid") << false << false;
        QTest::newRow("discrete-only") << false << true;
        if (qEnvironmentVariableIsSet("LEGION_MONITOR_TEST_LIVE"))
            QTest::newRow("physical") << true << false;
    }

    void resizesAndRendersEveryMonitoringTab()
    {
        QFETCH(bool, physical);
        QFETCH(bool, discreteOnly);
        LiveHistory history;
        QMainWindow window;
        window.setMinimumSize(650, 480);
        auto *navigation = new ConsoleNavigation;
        window.setCentralWidget(navigation);
        auto *overview = new Dashboard({});
        auto *cpu = new CpuPage(history);
        auto *memory = new MemoryPage(history);
        auto *gpu = new GraphicsPage(history);
        auto *processes = new ProcessPage(history, !physical);
        auto *network = new NetworkMonitorPage(history, !physical);
        auto *storage = new StoragePage(history, !physical);
        const std::array<std::pair<QWidget *, QString>, 7> pages{{std::pair<QWidget *, QString>{overview, "Overview"}, {cpu, "CPU"}, {memory, "Memory"},
                               {gpu, "GPU"}, {processes, "Processes"}, {network, "Network"}, {storage, "Storage"}}};
        const std::array icons{"overview", "cpu", "memory", "graphics", "processes", "network", "storage"};
        for (std::size_t i = 0; i < pages.size(); ++i) {
            const auto &[page, name] = pages[i];
            navigation->addPage(page, name, QString::fromLatin1(icons[i]), name != "Overview");
        }
        auto lightHostPalette = QApplication::palette();
        lightHostPalette.setColor(QPalette::Window, Qt::white);
        lightHostPalette.setColor(QPalette::ToolTipBase, Qt::white);
        QApplication::setPalette(lightHostPalette);
        applyConsoleTheme(window);
        QCOMPARE(window.palette().color(QPalette::Window), QColor("#0b0c0d"));
        QCOMPARE(QApplication::palette().color(QPalette::ToolTipBase), QColor("#141517"));
        window.resize(window.minimumSize());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        legion::LinuxTelemetry linuxTelemetry;
        legion::SystemMonitor systemMonitor;
        const auto scenario = discreteOnly ? legion::Scenario::DiscreteOnly : legion::Scenario::Normal;
        legion::SystemSample current;
        legion::Indicators indicators;
        legion::Snapshot snapshot;
        const auto end = QDateTime::currentMSecsSinceEpoch();
        for (unsigned index = 0; index < 12; ++index) {
            if (physical) {
                current = systemMonitor.sample();
                sampleWifiMetadata(current);
                snapshot = linuxTelemetry.sample(&indicators);
                if (index == 0)
                    QTest::qWait(120);
                if (index == 11)
                    legion::sampleActiveNvidia(indicators, &current.processes);
            } else {
                current = legion::simulateSystem(index, scenario);
                indicators = legion::simulateIndicators(index, scenario);
                snapshot = legion::simulate(index, scenario);
            }
            recordMonitorHistory(history, end - (11 - index) * 1000, snapshot, indicators, current);
        }
        if (physical) {
            QVERIFY(snapshot[legion::CpuUsage].status == legion::Status::Available);
            QVERIFY(indicators.ramGiB);
            QVERIFY(!current.processes.empty());
            QVERIFY(!current.drives.empty());
            QVERIFY(std::ranges::any_of(current.drives, [](const auto &drive) { return drive.readBytes.has_value(); }));
            QVERIFY(std::ranges::any_of(current.networks, [](const auto &net) { return net.download.has_value(); }));
            qInfo() << "Physical sample" << indicators.cores.size() << "logical CPUs,"
                    << current.processes.size() << "processes," << current.drives.size()
                    << "drives," << current.volumes.size() << "mounts," << current.networks.size() << "interfaces";
            for (const auto &net : current.networks)
                qInfo() << "Interface" << QString::fromStdString(net.name) << "available link Mbps"
                        << net.linkMbps.has_value() << "available signal" << (net.signalDbm || net.signalPercent);
            for (const auto &device : indicators.gpus)
                qInfo() << "GPU" << QString::fromStdString(device.runtime) << "available utilization"
                        << (device.usage.status == legion::Status::Available);
            qInfo() << "Battery temperature available" << (snapshot[legion::BatteryTemperature].status == legion::Status::Available);
        }

        if (!physical)
            indicators.battery.status = "Charging with battery conservation enabled until the upper threshold is reached";
        overview->updateReadings(snapshot, indicators);
        if (!physical)
            overview->updatePower("Balanced", "Enabled");
        cpu->updateReadings(snapshot, indicators, current);
        memory->updateReadings(indicators, current);
        gpu->updateReadings(indicators);
        processes->updateReadings(current);
        network->updateReadings(current);
        storage->updateReadings(current);
        QCoreApplication::processEvents();
        const auto *overviewScroll = overview->findChild<QScrollArea *>();
        QVERIFY(overviewScroll);
        QCOMPARE(overviewScroll->horizontalScrollBar()->maximum(), 0);
        QVERIFY(overview->findChildren<QWidget *>("livePlot").isEmpty());
        QVERIFY(!overview->findChild<QComboBox *>());
        const auto overviewValues = overview->findChildren<QLabel *>("monitorHeadline");
        QCOMPARE(overviewValues.size(), 2 + qsizetype(indicators.gpus.size()));
        QCOMPARE(overview->findChildren<QWidget *>("utilizationDial").size(), overviewValues.size());
        QCOMPARE(cpu->findChildren<QWidget *>("utilizationDial").size(), 1);
        QCOMPARE(memory->findChildren<QWidget *>("utilizationDial").size(), 2);
        const auto ramBar = [](const QWidget &page) {
            const auto bars = page.findChildren<QProgressBar *>();
            return std::ranges::any_of(bars, [](const auto *bar) {
                return bar->accessibleName() == "RAM used / total" && bar->value() > 0;
            });
        };
        QVERIFY(ramBar(*overview));
        QVERIFY(ramBar(*memory));
        QCOMPARE(cpu->findChildren<QToolButton *>("coreUsageCell").size(), qsizetype(indicators.cores.size()));
        QCOMPARE(cpu->findChildren<QLabel *>("graphLegend").size(), qsizetype(indicators.cores.size()) + 2);
        if (!physical) {
            const auto bars = gpu->findChildren<QProgressBar *>();
            const auto reported = std::ranges::count_if(indicators.gpus, [](const auto &device) {
                return device.vram && device.vram->total > 0;
            });
            QCOMPARE(std::ranges::count_if(bars, [gpu](const auto *bar) {
                return bar->accessibleName() == "VRAM used / total" && bar->isVisibleTo(gpu);
            }), reported);
        }
        for (const auto *label : overviewValues) {
            QVERIFY(!label->text().isEmpty());
        }
        QVERIFY(overview->findChildren<QToolButton *>().empty());
        if (!physical) {
            const auto *longName = labelContaining(*overview, "High Performance Adapter");
            QVERIFY(longName && longName->wordWrap());
            const auto *longStatus = labelContaining(*overview, "upper threshold is reached");
            QVERIFY(longStatus && longStatus->wordWrap());
            QCOMPARE(gpu->findChildren<QWidget *>("livePlot").size(), discreteOnly ? 1 : 2);
        }

        for (std::size_t i = 0; i < pages.size(); ++i) {
            navigation->showPage(int(i));
            QCoreApplication::processEvents();
            auto *page = pages[i].first;
            QTRY_VERIFY2(page->isVisible(), qPrintable(pages[i].second));
            if (auto *area = qobject_cast<QScrollArea *>(page))
                QVERIFY2(area->horizontalScrollBar()->maximum() == 0, qPrintable(pages[i].second));
            if (page == cpu)
                verifyCpuLayout(*cpu);
            capture(window, QStringLiteral("%1-narrow-%2").arg(QString::fromLatin1(QTest::currentDataTag()), pages[i].second));
        }
        window.showMaximized();
        QTRY_VERIFY(window.isMaximized());
        QTest::qWait(100);
        for (std::size_t i = 0; i < pages.size(); ++i) {
            navigation->showPage(int(i));
            QCoreApplication::processEvents();
            QVERIFY(pages[i].first->isVisible());
            for (const auto *value : pages[i].first->findChildren<QLabel *>("monitorHeadline")) {
                if (!value->isVisible())
                    continue;
                const auto *dial = value->parentWidget();
                QVERIFY(dial->rect().contains(value->geometry()));
                QVERIFY(value->geometry().center().y() > dial->height() / 2);
                QVERIFY(value->fontMetrics().horizontalAdvance(value->text()) <= value->width());
            }
            if (pages[i].first == cpu)
                verifyCpuLayout(*cpu);
            capture(window, QStringLiteral("%1-max-%2").arg(QString::fromLatin1(QTest::currentDataTag()), pages[i].second));
        }
        window.showNormal();
        QTRY_VERIFY(!window.isMaximized());
        window.resize(window.minimumSize());
        QTRY_COMPARE(window.size(), window.minimumSize());
        if (!physical && qEnvironmentVariableIsSet("LEGION_MONITOR_TEST_CAPTURES")) {
            window.resize(1120, 760);
            QTRY_COMPARE(window.size(), QSize(1120, 760));
            for (int i = 0; i < 2; ++i) {
                navigation->showPage(i);
                QCoreApplication::processEvents();
                capture(window, QStringLiteral("%1-normal-%2").arg(QString::fromLatin1(QTest::currentDataTag()), pages[i].second));
            }
        }
        navigation->showPage(1);
        auto *core = cpu->findChild<QToolButton *>();
        QVERIFY(core);
        core->click();
        QVERIFY(labelContaining(*cpu, "CPU 0 history"));
        const auto cpuPlots = cpu->findChildren<QWidget *>("livePlot");
        QCOMPARE(cpuPlots.size(), 2);
        capture(*cpuPlots.back(), QStringLiteral("Selected-CPU-axes"));
    }

    void checksHealthOnlyOnRequestForTheSelectedDrive()
    {
        LiveHistory history;
        StoragePage page(history, true);
        page.resize(650, 480);
        page.updateReadings(legion::simulateSystem(7, legion::Scenario::Normal));
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *button = page.findChild<QPushButton *>("checkDriveHealth");
        auto *panel = page.findChild<QWidget *>("driveHealthResults");
        QVERIFY(button && button->isEnabled());
        QVERIFY(panel && !panel->isVisible());
        auto selectors = page.findChildren<QComboBox *>();
        auto it = std::ranges::find_if(selectors, [](const auto *box) {
            return box->accessibleName() == "Physical drive";
        });
        QVERIFY(it != selectors.end());
        auto *selector = *it;
        QCOMPARE(selector->currentData().toString(), QString("nvme"));
        button->click();
        QTRY_VERIFY(panel->isVisible());
        QVERIFY(labelContaining(*panel, "48.0%"));
        QVERIFY(labelContaining(*panel, "108.12 TB"));

        selector->setCurrentIndex(selector->findData("usb"));
        QVERIFY(!panel->isVisible());
        button->click();
        QTRY_VERIFY(panel->isVisible());
        QVERIFY(labelContaining(*panel, "No SMART data"));

        selector->setCurrentIndex(selector->findData("nvme"));
        QVERIFY(!panel->isVisible());
    }

    void checksHealthOnLiveDrive()
    {
        if (!qEnvironmentVariableIsSet("LEGION_STORAGE_HEALTH_TEST_LIVE"))
            QSKIP("Live SMART check is opt-in");
        LiveHistory history;
        StoragePage page(history);
        page.resize(720, 560);
        legion::SystemMonitor monitor;
        page.updateReadings(monitor.sample());
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *button = page.findChild<QPushButton *>("checkDriveHealth");
        auto *panel = page.findChild<QWidget *>("driveHealthResults");
        QVERIFY(button && button->isEnabled());
        QVERIFY(panel && !panel->isVisible());
        button->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(), 12000);
        QVERIFY(labelContaining(*panel, "SMART reading from") ||
                labelContaining(*panel, "Latest available SMART reading"));
        QVERIFY(!labelContaining(*panel, "No SMART data"));
        for (const auto *label : panel->findChildren<QLabel *>()) {
            if (label->accessibleName() == "Endurance used" ||
                label->accessibleName() == "Lifetime host writes")
                qInfo().noquote() << label->accessibleName() << label->text();
        }
        capture(page, QStringLiteral("physical-drive-health"));
    }

    void preservesProcessSelectionAndScroll()
    {
        LiveHistory history;
        ProcessPage page(history, true);
        page.resize(650, 480);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto sample = legion::simulateSystem(4, legion::Scenario::Normal);
        for (int i = 0; i < 80; ++i) {
            auto process = sample.processes.front();
            process.id.pid = 1500 + i;
            sample.processes.push_back(std::move(process));
        }
        page.updateReadings(sample);
        auto *table = page.findChild<QTreeWidget *>();
        QVERIFY(table);
        QTRY_VERIFY(table->verticalScrollBar()->maximum() > 0);
        table->sortItems(1, Qt::AscendingOrder);
        table->setCurrentItem(table->topLevelItem(35));
        table->verticalScrollBar()->setValue(table->verticalScrollBar()->maximum() / 2);
        const auto position = table->verticalScrollBar()->value();
        const auto pid = table->currentItem()->text(1);
        sample.processes.back().cpuPercent = 99;
        page.updateReadings(sample);
        QCoreApplication::processEvents();
        QCOMPARE(table->currentItem()->text(1), pid);
        QCOMPARE(table->verticalScrollBar()->value(), position);
    }

    void deselectsProcessOnSecondClick()
    {
        LiveHistory history;
        ProcessPage page(history, true);
        page.resize(760, 700);
        const auto sample = legion::simulateSystem(7, legion::Scenario::Normal);
        const auto snapshot = legion::simulate(7, legion::Scenario::Normal);
        recordMonitorHistory(history, QDateTime::currentMSecsSinceEpoch(), snapshot, {}, sample);
        page.updateReadings(sample);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *tree = page.findChild<QTreeWidget *>();
        auto *terminate = buttonText(page, "End process");
        QVERIFY(tree && terminate && !terminate->isEnabled());
        auto *item = tree->topLevelItem(0);
        const QPoint cell(65, tree->visualItemRect(item).center().y());
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, cell);
        QCOMPARE(tree->selectedItems().value(0), item);
        QVERIFY(terminate->isEnabled());
        const auto plots = page.findChildren<QWidget *>("livePlot");
        QCOMPARE(plots.size(), 2);
        capture(*plots[0], QStringLiteral("Process-CPU-axes"));
        capture(*plots[1], QStringLiteral("Process-RAM-axes"));
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, cell);
        QVERIFY(tree->selectedItems().isEmpty());
        QVERIFY(!terminate->isEnabled());
        QVERIFY(labelContaining(page, "Select a process"));
        for (const auto *plot : page.findChildren<QWidget *>("livePlot"))
            QVERIFY(!plot->isVisible());
    }

    void searchesSortsAndProtectsProcessActions()
    {
        LiveHistory history;
        ProcessPage page(history, true);
        page.resize(650, 600);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto sample = legion::simulateSystem(7, legion::Scenario::Normal);
        page.updateReadings(sample);
        auto *tree = page.findChild<QTreeWidget *>();
        auto *filter = page.findChild<QLineEdit *>();
        auto *hierarchy = page.findChild<QCheckBox *>();
        QVERIFY(tree && filter && hierarchy);
        QCOMPARE(tree->topLevelItemCount(), 3);
        tree->sortItems(1, Qt::DescendingOrder);
        QCOMPARE(tree->topLevelItem(0)->text(1), QString("1380"));
        filter->setText("browser");
        QCOMPARE(tree->topLevelItem(0)->isHidden(), true);
        filter->clear();
        hierarchy->setChecked(true);
        QCOMPARE(tree->topLevelItemCount(), 1);
        auto *child = tree->topLevelItem(0)->child(0);
        QCOMPARE(child->text(1), QString("1380"));
        tree->setCurrentItem(child);
        page.updateReadings(sample);
        QCOMPARE(tree->currentItem()->text(1), QString("1380"));

        auto *terminate = buttonText(page, "End process");
        auto *force = buttonText(page, "Force stop…");
        QVERIFY(terminate && terminate->isEnabled() && force && force->isEnabled());
        QTimer::singleShot(0, [] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (dialog)
                dialog->reject();
        });
        force->click();
        QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
        terminate->click();
        QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
        auto *browser = tree->topLevelItem(0)->child(0);
        QCOMPARE(browser->text(1), QString("1120"));
        tree->setCurrentItem(browser);
        ++sample.processes[1].id.startTicks;
        page.updateReadings(sample);
        QVERIFY(!terminate->isEnabled());
    }
};

QTEST_MAIN(MonitorPagesTest)
#include "monitor_pages_test.moc"
