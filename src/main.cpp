#include "battery_page.h"
#include "dashboard.h"
#include "console_navigation.h"
#include "desktop_pages.h"
#include "monitor_pages.h"
#include "network_page.h"
#include "process_page.h"
#include "control/charging.h"
#include "control/charging_bus.h"
#include "history.h"
#include "fan_page.h"
#include "linux_telemetry.h"
#include "nvidia_telemetry.h"
#include "performance_page.h"
#include "telemetry.h"
#include "ui_format.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QClipboard>
#include <QDir>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QIcon>
#include <QLockFile>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QSettings>
#include <QSysInfo>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <chrono>
#include <optional>
#include <utility>

namespace {

constexpr auto telemetryInterval = std::chrono::seconds(1);
constexpr auto powerInterval = std::chrono::seconds(10);

QString readIdentity(const QString &name)
{
    QFile file(QStringLiteral("/sys/class/dmi/id/") + name);
    if (!file.open(QIODevice::ReadOnly))
        return QObject::tr("Unavailable");
    const auto value = QString::fromUtf8(file.read(4096)).simplified();
    return value.isEmpty() ? QObject::tr("Unavailable") : value;
}

QString diagnostics(bool simulated)
{
    auto cli = QStandardPaths::findExecutable(QStringLiteral("legion_cli"));
    const auto home = QDir::homePath() + QLatin1Char('/');
    if (cli.startsWith(home))
        cli.replace(0, home.size(), QStringLiteral("~/"));
    return QStringList{
        QObject::tr("Legion Console %1").arg(QApplication::applicationVersion()),
        QObject::tr("Telemetry: %1").arg(simulated ? QObject::tr("Simulator") : QObject::tr("Live Linux")),
        QObject::tr("Platform: %1").arg(QApplication::platformName()),
        QObject::tr("OS: %1").arg(QSysInfo::prettyProductName()),
        QObject::tr("Kernel: %1").arg(QSysInfo::kernelVersion()),
        QObject::tr("Model: %1").arg(readIdentity(QStringLiteral("product_name"))),
        QObject::tr("BIOS: %1").arg(readIdentity(QStringLiteral("bios_version"))),
        QObject::tr("legion_laptop module: %1").arg(QFileInfo::exists("/sys/module/legion_laptop")
            ? QObject::tr("Detected") : QObject::tr("Not detected")),
        QObject::tr("legion_cli: %1").arg(cli.isEmpty() ? QObject::tr("Not found on PATH") : cli)
    }.join(QLatin1Char('\n'));
}

struct PowerStatus {
    QString profile;
    std::optional<bool> conservation;
    QString capability;
};

struct DashboardSample {
    legion::Snapshot telemetry;
    std::optional<PowerStatus> power;
    unsigned powerRevision = 0;
    legion::Indicators indicators;
    legion::SystemSample system;
    qint64 sampledAt = 0;
};

QDBusMessage hardwareCall(const QString &method)
{
    return QDBusMessage::createMethodCall(legion::chargingBus::name, legion::chargingBus::path,
                                          legion::chargingBus::interface, method);
}

QString conservationText(std::optional<bool> enabled)
{
    return !enabled ? QObject::tr("Unavailable") : *enabled ? QObject::tr("Enabled") : QObject::tr("Disabled");
}

QString conservationMessage(const QString &result)
{
    if (result == "confirmed")
        return QObject::tr("Battery conservation confirmed.");
    if (result == "denied")
        return QObject::tr("Authorization was denied or cancelled.");
    if (result == "unverified-device")
        return QObject::tr("Conservation changes are not verified for this model and BIOS.");
    if (result == "rapid-charge-active")
        return QObject::tr("Turn off rapid charging before enabling conservation.");
    if (result == "rapid-charge-unknown")
        return QObject::tr("Rapid charging status could not be verified.");
    if (result == "write-rejected")
        return QObject::tr("The hardware rejected the change.");
    if (result == "busy")
        return QObject::tr("A conservation change is already in progress.");
    if (result == "authorization-timeout")
        return QObject::tr("The authorization request timed out.");
    if (result == "authorization-unavailable")
        return QObject::tr("Polkit authorization is unavailable.");
    if (result == "unknown-outcome")
        return QObject::tr("The change could not be confirmed. Check the refreshed reading.");
    if (result == "service-unavailable")
        return QObject::tr("The Legion Console hardware service is unavailable.");
    return QObject::tr("The conservation control is unavailable.");
}

PowerStatus readPowerStatus(bool simulated, legion::Scenario scenario, bool simulatedConservation)
{
    if (simulated) {
        if (scenario == legion::Scenario::Normal || scenario == legion::Scenario::DiscreteOnly)
            return {QObject::tr("Balanced"), simulatedConservation, QStringLiteral("available")};
        return {QObject::tr("Unavailable"), std::nullopt, QStringLiteral("control-unavailable")};
    }

    QFile profileFile(QStringLiteral("/sys/firmware/acpi/platform_profile"));
    QString profile;
    if (profileFile.open(QIODevice::ReadOnly))
        profile = QString::fromUtf8(profileFile.read(4096)).trimmed();
    const auto conservation = legion::Charging().conservationMode();
    const QDBusReply<QString> support = QDBusConnection::systemBus().call(
        hardwareCall(QStringLiteral("ConservationCapability")), QDBus::Block, 900);
    return {profile.isEmpty() ? QObject::tr("Unavailable") : profile, conservation,
            support.isValid() ? support.value() : QStringLiteral("service-unavailable")};
}

}

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_UseStyleSheetPropagationInWidgetStyles);
    QApplication app(argc, argv);
    app.setApplicationName("Legion Console");
    app.setApplicationVersion(QStringLiteral(LEGION_CONSOLE_VERSION));
    app.setDesktopFileName("io.github.adharxhs.LegionConsole");
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/app.svg")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Linux system monitor and Lenovo Legion and LOQ controls"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption simulate("simulate", "Simulator scenario: normal, limited, timeout, or no-igpu.",
                                      "scenario", "normal");
    const QCommandLineOption exitAfter("exit-after-ms", "Close after this many milliseconds.",
                                       "milliseconds");
    parser.addOptions({simulate, exitAfter});
    parser.process(app);

    const bool simulated = parser.isSet(simulate);
    const auto mode = parser.value(simulate);
    legion::Scenario scenario = legion::Scenario::Normal;
    if (mode == "limited")
        scenario = legion::Scenario::Limited;
    else if (mode == "timeout")
        scenario = legion::Scenario::Timeout;
    else if (mode == "no-igpu")
        scenario = legion::Scenario::DiscreteOnly;
    else if (mode != "normal")
        parser.showHelp(2);

    if (parser.isSet(exitAfter)) {
        bool ok = false;
        const int milliseconds = parser.value(exitAfter).toInt(&ok);
        if (!ok || milliseconds < 1)
            parser.showHelp(2);
        QTimer::singleShot(milliseconds, &app, &QApplication::quit);
    }

    const auto dataDirectory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (dataDirectory.isEmpty() || !QDir().mkpath(dataDirectory)) {
        qCritical("Could not create the Legion Console data directory");
        return 1;
    }
    QLockFile instanceLock(QDir(dataDirectory).filePath("instance.lock"));
    instanceLock.setStaleLockTime(0);
    if (!instanceLock.tryLock()) {
        if (instanceLock.error() == QLockFile::LockFailedError) {
            qInfo("Legion Console is already running");
            return 0;
        }
        qCritical("Could not lock the Legion Console data directory");
        return 1;
    }

    QSettings settings(QDir(dataDirectory).filePath("settings.ini"), QSettings::IniFormat);
    LiveHistory monitorHistory;
    QMainWindow window;
    window.setWindowTitle(app.applicationName());
    window.setMinimumSize(650, 480);

    const auto source = simulated ? QObject::tr("Simulation · %1").arg(mode) : QString();
    auto *dashboard = new Dashboard(source, monitorHistory);
    auto *navigation = new ConsoleNavigation;
    window.setCentralWidget(navigation);
    navigation->addPage(dashboard, QObject::tr("Overview"), "overview", false);
    auto *cpu = new CpuPage(monitorHistory);
    auto *memory = new MemoryPage(monitorHistory);
    auto *graphics = new GraphicsPage(monitorHistory);
    auto *processes = new ProcessPage(monitorHistory, simulated);
    auto *network = new NetworkMonitorPage(monitorHistory, simulated);
    auto *storage = new StoragePage(monitorHistory);
    navigation->addPage(cpu, QObject::tr("CPU"), "cpu");
    navigation->addPage(memory, QObject::tr("Memory"), "memory");
    navigation->addPage(graphics, QObject::tr("GPU"), "graphics");
    navigation->addPage(processes, QObject::tr("Processes"), "processes");
    navigation->addPage(network, QObject::tr("Network"), "network");
    navigation->addPage(storage, QObject::tr("Storage"), "storage");
    auto *powerPage = new QScrollArea;
    powerPage->setWidgetResizable(true);
    powerPage->setFrameShape(QFrame::NoFrame);
    auto *powerContent = new QWidget;
    auto *powerLayout = new QVBoxLayout(powerContent);
    powerLayout->setContentsMargins(0, 20, 0, 24);
    powerLayout->setSpacing(14);
    auto *batteryPage = new BatteryPage;
    auto *performance = new PerformancePage;
    batteryPage->layout()->setContentsMargins(24, 0, 24, 0);
    performance->layout()->setContentsMargins(24, 0, 24, 0);
    powerLayout->addWidget(batteryPage);
    powerLayout->addWidget(performance);
    powerLayout->addStretch();
    powerPage->setWidget(powerContent);
    const auto powerIndex = navigation->addPage(powerPage, QObject::tr("Battery & Power"), "power");
    auto *fans = new FanPage(simulated, navigation);
    const auto fansIndex = navigation->addPage(fans, QObject::tr("Fans"), "fans");
    QObject::connect(dashboard->powerShortcut(), &QPushButton::clicked, navigation,
                     [navigation, powerIndex] { navigation->showPage(powerIndex); });
    QObject::connect(dashboard->fansShortcut(), &QPushButton::clicked, navigation,
                     [navigation, fansIndex] { navigation->showPage(fansIndex); });
    navigation->addPage(makeDisplayPage(simulated), QObject::tr("Display & Lighting"), "display");
    navigation->addPage(makeAudioPage(simulated), QObject::tr("Audio"), "audio");
    auto *history = new HistoryPage(simulated, navigation);
    navigation->addPage(history, QObject::tr("History"), "history");

    auto *diagnosticPage = new QWidget;
    auto *diagnosticLayout = new QVBoxLayout(diagnosticPage);
    diagnosticLayout->setContentsMargins(24, 20, 24, 24);
    auto *report = new QPlainTextEdit(diagnostics(simulated));
    report->setReadOnly(true);
    report->setAccessibleName(QObject::tr("Diagnostic report"));
    diagnosticLayout->addWidget(report);
    auto *copyReport = new QPushButton(QObject::tr("Copy diagnostic report"));
    diagnosticLayout->addWidget(copyReport, 0, Qt::AlignLeft);
    QObject::connect(copyReport, &QPushButton::clicked, report, [report] {
        QApplication::clipboard()->setText(report->toPlainText());
    });
    navigation->addPage(diagnosticPage, QObject::tr("Diagnostics"), "diagnostics");
    auto *preferences = new QWidget(navigation);
    auto *preferenceLayout = new QVBoxLayout(preferences);
    preferenceLayout->setContentsMargins(24, 20, 24, 24);
    auto *settingsCard = new QFrame;
    settingsCard->setObjectName("panel");
    auto *settingsForm = new QFormLayout(settingsCard);
    settingsForm->setContentsMargins(16, 14, 16, 14);
    settingsForm->setVerticalSpacing(12);
    preferenceLayout->addWidget(settingsCard);
    preferenceLayout->addStretch();
    auto *appearance = new QComboBox;
    appearance->addItem(QObject::tr("Follow system"), int(ConsoleAppearance::System));
    appearance->addItem(QObject::tr("Light"), int(ConsoleAppearance::Light));
    appearance->addItem(QObject::tr("Dark"), int(ConsoleAppearance::Dark));
    const int savedAppearance = settings.value("appearance/theme", int(ConsoleAppearance::Dark)).toInt();
    const int appearanceIndex = appearance->findData(savedAppearance);
    appearance->setCurrentIndex(appearanceIndex < 0 ? appearance->findData(int(ConsoleAppearance::Dark))
                                                   : appearanceIndex);
    settingsForm->addRow(QObject::tr("Appearance"), appearance);
    auto *clockFormat = new QComboBox;
    clockFormat->addItem(QObject::tr("12-hour (AM/PM)"), false);
    clockFormat->addItem(QObject::tr("24-hour"), true);
    constexpr auto clockSetting = "appearance/clock24Hour";
    const bool clock24Hour = settings.value(clockSetting, false).toBool();
    clockFormat->setCurrentIndex(clock24Hour ? 1 : 0);
    clockFormat->setAccessibleName(QObject::tr("Clock format"));
    settingsForm->addRow(QObject::tr("Clock format"), clockFormat);
    window.setProperty(Clock24HourProperty, clock24Hour);
    QObject::connect(clockFormat, &QComboBox::currentIndexChanged, preferences, [&] {
        const bool use24Hour = clockFormat->currentData().toBool();
        window.setProperty(Clock24HourProperty, use24Hour);
        settings.setValue(clockSetting, use24Hour);
    });

    std::optional<DashboardSample> latestSample;
    const auto applyAppearance = [&] {
        applyConsoleTheme(window, static_cast<ConsoleAppearance>(appearance->currentData().toInt()));
        if (latestSample)
            dashboard->updateReadings(latestSample->telemetry, latestSample->indicators);
    };
    applyAppearance();
    QObject::connect(appearance, &QComboBox::currentIndexChanged, preferences, [&] {
        applyAppearance();
        if (!simulated)
            settings.setValue("appearance/theme", appearance->currentData());
    });

    struct PanelPreference {
        OverviewPanel panel;
        const char *key;
        QString name;
    };
    const std::array panels{
        PanelPreference{OverviewPanel::Processor, "overview/processor", QObject::tr("Processor and memory")},
        PanelPreference{OverviewPanel::Thermals, "overview/thermals", QObject::tr("Thermals")},
        PanelPreference{OverviewPanel::Graphics, "overview/graphics", QObject::tr("Graphics")},
        PanelPreference{OverviewPanel::Power, "overview/power", QObject::tr("Power")}
    };
    auto *panelOptions = new QWidget(preferences);
    auto *panelLayout = new QVBoxLayout(panelOptions);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    for (const auto &panel : panels) {
        auto *visible = new QCheckBox(panel.name, panelOptions);
        visible->setChecked(settings.value(panel.key, true).toBool());
        dashboard->setPanelVisible(panel.panel, visible->isChecked());
        QObject::connect(visible, &QCheckBox::toggled, preferences, [&, panel](bool checked) {
            dashboard->setPanelVisible(panel.panel, checked);
            if (!simulated)
                settings.setValue(panel.key, checked);
        });
        panelLayout->addWidget(visible);
    }
    settingsForm->addRow(QObject::tr("Overview panels"), panelOptions);
    navigation->addPage(preferences, QObject::tr("Settings"), "settings");
    legion::LinuxTelemetry linuxTelemetry;
    legion::SystemMonitor systemMonitor;
    unsigned tick = 0;
    QFutureWatcher<DashboardSample> watcher;
    bool polling = false;
    bool simulatedConservation = true;
    bool requestInProgress = false;
    bool refreshPower = true;
    std::chrono::steady_clock::time_point lastPowerPoll;
    unsigned powerRevision = 0;
    PowerStatus power;
    auto *conservationButton = dashboard->conservationButton();
    const auto updateAction = [&] {
        const bool available = power.capability == "available" && power.conservation.has_value();
        conservationButton->setEnabled(available && !requestInProgress);
        conservationButton->setText(requestInProgress ? QObject::tr("Confirming…")
            : !available ? QObject::tr("Change conservation mode")
            : *power.conservation ? QObject::tr("Disable conservation") : QObject::tr("Enable conservation"));
        conservationButton->setToolTip(available ? QString()
            : conservationMessage(power.capability == "available" ? QString() : power.capability));
    };
    QObject::connect(&watcher, &QFutureWatcherBase::finished, dashboard, [&] {
        auto &sample = latestSample.emplace(watcher.result());
        history->record(sample.telemetry);
        recordMonitorHistory(monitorHistory, sample.sampledAt, sample.telemetry, sample.indicators, sample.system);
        dashboard->refreshGraphs();
        cpu->updateReadings(sample.telemetry, sample.indicators, sample.system);
        memory->updateReadings(sample.indicators, sample.system);
        processes->updateReadings(sample.system);
        network->updateReadings(sample.system);
        storage->updateReadings(sample.system);
        if (sample.power && sample.powerRevision == powerRevision) {
            power = *sample.power;
            fans->updateProfile(power.profile);
            dashboard->updatePower(power.profile, conservationText(power.conservation));
            if (power.capability != "available")
                dashboard->showConservationResult(conservationMessage(power.capability));
            updateAction();
        }
        polling = false;
        const auto &curveCeilings = fans->curveCeilings();
        for (std::size_t fan = 0; fan < curveCeilings.size(); ++fan)
            if (!sample.indicators.fanMax[fan] && curveCeilings[fan])
                sample.indicators.fanMax[fan] = *curveCeilings[fan];
        dashboard->updateReadings(sample.telemetry, sample.indicators);
        batteryPage->updateReadings(sample.telemetry, sample.indicators.battery);
        performance->updateReadings(sample.indicators);
        graphics->updateReadings(sample.indicators);
    });
    const auto refresh = [&] {
        if (!polling) {
            polling = true;
            const auto now = std::chrono::steady_clock::now();
            const bool readPower = std::exchange(refreshPower, false) || now - lastPowerPoll >= powerInterval;
            if (readPower)
                lastPowerPoll = now;
            const bool simulatedMode = simulatedConservation;
            const auto revision = powerRevision;
            const bool processGpu = processes->isVisible();
            watcher.setFuture(QtConcurrent::run([&, readPower, simulatedMode, revision, processGpu] {
                const auto currentTick = tick++;
                DashboardSample sample;
                sample.powerRevision = revision;
                sample.sampledAt = QDateTime::currentMSecsSinceEpoch();
                if (simulated) {
                    sample.telemetry = legion::simulate(currentTick, scenario);
                    sample.indicators = legion::simulateIndicators(currentTick, scenario);
                    sample.system = legion::simulateSystem(currentTick, scenario);
                } else {
                    sample.system = systemMonitor.sample();
                    sampleWifiMetadata(sample.system);
                    sample.telemetry = linuxTelemetry.sample(&sample.indicators);
                    legion::sampleActiveNvidia(sample.indicators, processGpu ? &sample.system.processes : nullptr);
                }
                legion::samplePrimaryGpu(sample.telemetry, sample.indicators);
                if (readPower)
                    sample.power = readPowerStatus(simulated, scenario, simulatedMode);
                return sample;
            }));
        }
    };
    const auto finishAction = [&](const QString &result) {
        requestInProgress = false;
        ++powerRevision;
        power.conservation.reset();
        dashboard->showConservationResult(conservationMessage(result));
        updateAction();
        refreshPower = true;
        refresh();
    };
    QObject::connect(conservationButton, &QPushButton::clicked, dashboard, [&] {
        if (requestInProgress || power.capability != "available" || !power.conservation)
            return;
        requestInProgress = true;
        updateAction();
        const bool enabled = !*power.conservation;
        if (simulated) {
            simulatedConservation = enabled;
            finishAction(QStringLiteral("confirmed"));
            return;
        }
        auto request = hardwareCall(QStringLiteral("SetConservationMode"));
        request.setArguments(QVariantList{enabled});
        request.setInteractiveAuthorizationAllowed(true);
        auto *pending = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, 95000), dashboard);
        QObject::connect(pending, &QDBusPendingCallWatcher::finished, dashboard, [&, pending] {
            const QDBusPendingReply<QString> reply = *pending;
            finishAction(reply.isError() ? QStringLiteral("unknown-outcome") : reply.value());
            pending->deleteLater();
        });
    });
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, dashboard, refresh);
    refresh();
    timer.start(telemetryInterval);
    window.resize(1120, 760);
    if (!simulated)
        window.restoreGeometry(settings.value("window/geometry").toByteArray());
    QObject::connect(&app, &QApplication::aboutToQuit, &window, [&] {
        if (!simulated)
            settings.setValue("window/geometry", window.saveGeometry());
    });
    window.show();
    const int result = app.exec();
    timer.stop();
    watcher.waitForFinished();
    return result;
}
