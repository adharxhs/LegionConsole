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
#include <QCryptographicHash>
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
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSessionManager>
#include <QShortcut>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QSettings>
#include <QSysInfo>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <chrono>
#include <optional>
#include <utility>

namespace {

constexpr auto telemetryInterval = std::chrono::seconds(1);
constexpr auto backgroundInterval = std::chrono::seconds(5);
constexpr auto processInterval = std::chrono::seconds(2);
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
    QString fanCondition;
    QStringList profileChoices;
};

struct DashboardSample {
    legion::Snapshot telemetry;
    std::optional<PowerStatus> power;
    unsigned powerRevision = 0;
    legion::Indicators indicators;
    legion::SystemSample system;
    qint64 sampledAt = 0;
    bool processesSampled = false;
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
            return {QObject::tr("Balanced"), simulatedConservation, QStringLiteral("available"), {}, {"low-power", "balanced", "performance", "custom"}};
        return {QObject::tr("Unavailable"), std::nullopt, QStringLiteral("control-unavailable")};
    }

    const auto readProfileAttribute = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.read(256)).trimmed() : QString();
    };
    const QDir profiles(QStringLiteral("/sys/devices/platform/legion/platform-profile"));
    QString profile;
    for (const auto &entry : profiles.entryList({"platform-profile-*"}, QDir::Dirs)) {
        const auto path = profiles.filePath(entry);
        if (readProfileAttribute(path + "/name") == "lenovo-legion") {
            profile = readProfileAttribute(path + "/profile");
            break;
        }
    }
    if (profile.isEmpty())
        profile = readProfileAttribute(QStringLiteral("/sys/firmware/acpi/platform_profile"));
    const auto conservation = legion::Charging().conservationMode();
    const QDBusReply<QString> support = QDBusConnection::systemBus().call(
        hardwareCall(QStringLiteral("ConservationCapability")), QDBus::Block, 900);
    const QDBusReply<QStringList> choices = QDBusConnection::systemBus().call(
        hardwareCall(QStringLiteral("ProfileChoices")), QDBus::Block, 900);
    return {profile.isEmpty() ? QObject::tr("Unavailable") : profile, conservation,
            support.isValid() ? support.value() : QStringLiteral("service-unavailable"),
            QString::fromLatin1(legion::fanCurveCapability()), choices.value()};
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
    const QCommandLineOption background("background", "Collect readings without showing a window.");
    parser.addOptions({simulate, exitAfter, background});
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
    const auto activationName = QStringLiteral("legion-console-")
        + QString::fromLatin1(QCryptographicHash::hash(dataDirectory.toUtf8(),
                                                     QCryptographicHash::Sha256).toHex().left(32));
    QLockFile instanceLock(QDir(dataDirectory).filePath("instance.lock"));
    instanceLock.setStaleLockTime(0);
    if (!instanceLock.tryLock()) {
        if (instanceLock.error() == QLockFile::LockFailedError) {
            if (parser.isSet(background) || app.isSessionRestored())
                return 0;
            // A login launch can acquire the lock before its activation socket is ready.
            for (int attempt = 0; attempt < 20; ++attempt) {
                QLocalSocket socket;
                socket.connectToServer(activationName, QIODevice::ReadOnly);
                if (socket.state() == QLocalSocket::ConnectedState || socket.waitForConnected(50))
                    return 0;
                QThread::msleep(50);
            }
            qWarning("Legion Console is already running but could not open its window");
            return 1;
        }
        qCritical("Could not lock the Legion Console data directory");
        return 1;
    }

    QLocalServer activationServer;
    activationServer.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(activationName);
    const bool canActivate = activationServer.listen(activationName);
    if (!canActivate) {
        qWarning() << "Could not listen for Legion Console launcher activation:"
                   << activationServer.errorString();
        if (parser.isSet(background) || app.isSessionRestored())
            return 1;
    }
    app.setQuitOnLastWindowClosed(!canActivate);
    QObject::connect(&app, &QGuiApplication::saveStateRequest, &app, [](QSessionManager &manager) {
        manager.setRestartHint(QSessionManager::RestartNever);
    });

    QSettings settings(QDir(dataDirectory).filePath("settings.ini"), QSettings::IniFormat);
    LiveHistory monitorHistory(8000);
    LiveHistory processHistory;
    QMainWindow window;
    window.setWindowTitle(app.applicationName());
    window.setMinimumSize(650, 480);

    const auto source = simulated ? QObject::tr("Simulation · %1").arg(mode) : QString();
    auto *dashboard = new Dashboard(source);
    auto *navigation = new ConsoleNavigation;
    window.setCentralWidget(navigation);
    navigation->addPage(dashboard, QObject::tr("Overview"), "overview", false);
    auto *cpu = new CpuPage(monitorHistory);
    auto *memory = new MemoryPage(monitorHistory);
    auto *graphics = new GraphicsPage(monitorHistory);
    auto *processes = new ProcessPage(processHistory, simulated);
    auto *network = new NetworkMonitorPage(monitorHistory, simulated);
    auto *storage = new StoragePage(monitorHistory, simulated);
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
    powerLayout->addWidget(batteryPage, 1);
    powerLayout->addWidget(performance, 1);
    powerPage->setWidget(powerContent);
    const auto powerIndex = navigation->addPage(powerPage, QObject::tr("Battery & Power"), "power");
    auto *fans = new FanPage(simulated, navigation);
    if (!simulated)
        fans->setSettings(settings);
    const auto fansIndex = navigation->addPage(fans, QObject::tr("Fans"), "fans");
    QObject::connect(dashboard->powerShortcut(), &QPushButton::clicked, navigation,
                     [navigation, powerIndex] { navigation->showPage(powerIndex); });
    QObject::connect(dashboard->fansShortcut(), &QPushButton::clicked, navigation,
                     [navigation, fansIndex] { navigation->showPage(fansIndex); });
    navigation->addPage(makeDisplayPage(simulated), QObject::tr("Display & Lighting"), "display");
    navigation->addPage(makeAudioPage(simulated), QObject::tr("Audio"), "audio");
    auto *history = new HistoryPage(simulated, navigation, &monitorHistory);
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

    auto *accentChoice = new QComboBox;
    accentChoice->addItem(QObject::tr("Lime green"), "lime");
    accentChoice->addItem(QObject::tr("Glacier blue"), "glacier");
    accentChoice->addItem(QObject::tr("Lilac"), "lilac");
    accentChoice->addItem(QObject::tr("Coral"), "coral");
    accentChoice->setAccessibleName(QObject::tr("Accent palette"));
    accentChoice->setCurrentIndex(qMax(0, accentChoice->findData(settings.value("appearance/accent", "lime"))));
    settingsForm->addRow(QObject::tr("Accent palette"), accentChoice);
    applyConsoleTheme(window, accentChoice->currentData().toString());
    QObject::connect(accentChoice, &QComboBox::currentIndexChanged, preferences, [&] {
        const auto choice = accentChoice->currentData().toString();
        settings.setValue("appearance/accent", choice);
        applyConsoleTheme(window, choice);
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
    qint64 lastTelemetry = 0;
    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    std::chrono::steady_clock::time_point nextProcessPoll;
    std::optional<DashboardSample> latest;
    QFutureWatcher<DashboardSample> watcher;
    bool polling = false;
    bool simulatedConservation = true;
    bool requestInProgress = false;
    bool refreshPower = true;
    std::chrono::steady_clock::time_point lastPowerPoll;
    unsigned powerRevision = 0;
    PowerStatus power;
    QString simulatedProfile = "balanced";
    bool profilePending = false;
    const auto syncModes = [&] {
        fans->setCustomAvailable(power.profileChoices.contains("custom"), profilePending);
        for (auto *button : dashboard->modeButtons) {
            const auto id = button->property("profileId").toString();
            button->setChecked(id == power.profile);
            button->setEnabled(!profilePending && power.profileChoices.contains(id));
            button->setToolTip(power.profileChoices.contains(id) ? QString() :
                QObject::tr("Unavailable for the current driver, model or power source."));
        }
    };
    const auto updateAction = [&] {
        const bool available = power.capability == "available" && power.conservation.has_value();
        for (int i = 0; i < 2; ++i) {
            auto *button = dashboard->conservationButtons()[i];
            const bool requested = i == 0;
            const bool current = power.conservation == requested;
            button->setChecked(current);
            button->setText(requested ? (current ? QObject::tr("Enabled") : QObject::tr("Enable"))
                                      : (current ? QObject::tr("Disabled") : QObject::tr("Disable")));
            button->setEnabled(available && !requestInProgress);
            button->setToolTip(available ? QString() : conservationMessage(power.capability));
        }
    };
    const auto applyVisibleReadings = [&](const DashboardSample &sample) {
        if (dashboard->isVisible())
            dashboard->updateReadings(sample.telemetry, sample.indicators);
        if (cpu->isVisible())
            cpu->updateReadings(sample.telemetry, sample.indicators, sample.system);
        if (memory->isVisible())
            memory->updateReadings(sample.indicators, sample.system);
        if (network->isVisible())
            network->updateReadings(sample.system);
        if (storage->isVisible())
            storage->updateReadings(sample.system);
        if (batteryPage->isVisible())
            batteryPage->updateReadings(sample.telemetry, sample.indicators.battery);
        if (performance->isVisible())
            performance->updateReadings(sample.indicators);
        if (graphics->isVisible())
            graphics->updateReadings(sample.indicators);
    };
    QObject::connect(&watcher, &QFutureWatcherBase::finished, dashboard, [&] {
        auto sample = watcher.result();
        auto readings = recordMonitorHistory(monitorHistory, sample.sampledAt, sample.telemetry, sample.indicators, sample.system);
        readings.emplace(QStringLiteral("fan/1"), availableValue(sample.telemetry[legion::FanSpeed]));
        readings.emplace(QStringLiteral("fan/2"), availableValue(sample.telemetry[legion::SecondFanSpeed]));
        history->record(sample.telemetry, std::move(readings), sample.sampledAt);
        if (sample.processesSampled) {
            recordProcessHistory(processHistory, sample.sampledAt, sample.system);
            processes->updateReadings(sample.system);
        }
        if (sample.power && sample.powerRevision == powerRevision) {
            power = *sample.power;
            if (simulated && !power.profileChoices.isEmpty()) power.profile = simulatedProfile;
            syncModes();
            fans->updateContext(power.profile, power.fanCondition);
            dashboard->updatePower(power.profile, conservationText(power.conservation));
            if (power.capability != "available")
                dashboard->showConservationResult(conservationMessage(power.capability));
            updateAction();
        }
        if (!profilePending)
            fans->recordReadings(sample.sampledAt, sample.telemetry);
        polling = false;
        const auto &curveCeilings = fans->curveCeilings();
        for (std::size_t fan = 0; fan < curveCeilings.size(); ++fan)
            if (!sample.indicators.fanMax[fan] && curveCeilings[fan])
                sample.indicators.fanMax[fan] = *curveCeilings[fan];
        latest = std::move(sample);
        applyVisibleReadings(*latest);
    });
    const auto refresh = [&] {
        const auto interval = window.isVisible() && !window.isMinimized() ? telemetryInterval : backgroundInterval;
        if (timer.intervalAsDuration() != interval)
            timer.setInterval(interval);
        if (!polling) {
            polling = true;
            const auto now = std::chrono::steady_clock::now();
            const bool readPower = std::exchange(refreshPower, false) || now - lastPowerPoll >= powerInterval;
            if (readPower)
                lastPowerPoll = now;
            const bool simulatedMode = simulatedConservation;
            const auto revision = powerRevision;
            auto processSampling = legion::ProcessSampling::Paused;
            if (processes->isVisible() && !window.isMinimized()) {
                if (now >= nextProcessPoll) {
                    processSampling = legion::ProcessSampling::Active;
                    nextProcessPoll = now + processInterval;
                } else {
                    processSampling = legion::ProcessSampling::Deferred;
                }
            } else {
                nextProcessPoll = {};
            }
            watcher.setFuture(QtConcurrent::run([&, readPower, simulatedMode, revision, processSampling] {
                const auto currentTick = tick++;
                DashboardSample sample;
                sample.powerRevision = revision;
                sample.processesSampled = processSampling == legion::ProcessSampling::Active;
                sample.sampledAt = QDateTime::currentMSecsSinceEpoch();
                if (simulated) {
                    sample.telemetry = legion::simulate(currentTick, scenario);
                    sample.indicators = legion::simulateIndicators(currentTick, scenario);
                    sample.system = legion::simulateSystem(currentTick, scenario);
                } else {
                    if (lastTelemetry && (sample.sampledAt < lastTelemetry || sample.sampledAt - lastTelemetry > 8000))
                        linuxTelemetry = legion::LinuxTelemetry{};
                    lastTelemetry = sample.sampledAt;
                    sample.system = systemMonitor.sample(processSampling);
                    sampleWifiMetadata(sample.system);
                    sample.telemetry = linuxTelemetry.sample(&sample.indicators);
                    legion::sampleActiveNvidia(sample.indicators, sample.processesSampled ? &sample.system.processes : nullptr);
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
    const auto changeConservation = [&](bool enabled) {
        updateAction();
        if (power.conservation == enabled) return;
        if (requestInProgress || power.capability != "available" || !power.conservation)
            return;
        requestInProgress = true;
        updateAction();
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
    };
    for (int i = 0; i < 2; ++i) {
        QObject::connect(dashboard->conservationButtons()[i], &QPushButton::clicked, dashboard,
                         [&, i] { changeConservation(i == 0); });
    }
    const auto changeProfile = [&](const QString &mode) {
        syncModes();
        if (profilePending || power.profile == mode || !power.profileChoices.contains(mode))
            return;
        if (simulated) {
            power.profile = simulatedProfile = mode;
            syncModes();
            fans->updateContext(mode, power.fanCondition);
            dashboard->updatePower(mode, conservationText(power.conservation));
            return;
        }
        profilePending = true;
        syncModes();
        auto request = hardwareCall("SetPowerProfile");
        request.setArguments({power.profile, mode});
        request.setInteractiveAuthorizationAllowed(true);
        auto *pending = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, 95000), dashboard);
        QObject::connect(pending, &QDBusPendingCallWatcher::finished, dashboard, [&, pending] {
            const QDBusPendingReply<QString> reply = *pending;
            const auto result = reply.isError() ? QObject::tr("Power mode could not be confirmed.")
                : reply.value() == "confirmed" ? QObject::tr("Power mode confirmed.")
                : QObject::tr("Power mode change: %1").arg(reply.value());
            dashboard->showConservationResult(result);
            if (reply.isError() || reply.value() != "confirmed")
                fans->showProfileResult(result);
            pending->deleteLater();
            profilePending = false;
            ++powerRevision;
            refreshPower = true;
            refresh();
        });
    };
    for (auto *button : dashboard->modeButtons) {
        QObject::connect(button, &QPushButton::clicked, dashboard, [&, button] {
            changeProfile(button->property("profileId").toString());
        });
    }
    QObject::connect(fans->customModeButton(), &QPushButton::clicked, fans, [&] {
        changeProfile(QStringLiteral("custom"));
    });
    QObject::connect(&timer, &QTimer::timeout, dashboard, refresh);
    auto *pages = navigation->findChild<QStackedWidget *>();
    QObject::connect(pages, &QStackedWidget::currentChanged, &window, [&] {
        if (latest)
            applyVisibleReadings(*latest);
        if (processes->isVisible()) {
            nextProcessPoll = {};
            refresh();
        }
    });
    window.resize(1120, 760);
    if (!simulated)
        window.restoreGeometry(settings.value("window/geometry").toByteArray());
    bool windowOpened = false;
    QObject::connect(&app, &QApplication::aboutToQuit, &window, [&] {
        if (!simulated && windowOpened)
            settings.setValue("window/geometry", window.saveGeometry());
    });
    const auto showWindow = [&] {
        windowOpened = true;
        if (window.isMinimized())
            window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
        window.show();
        window.raise();
        window.activateWindow();
        if (latest)
            applyVisibleReadings(*latest);
        refresh();
    };
    QObject::connect(&activationServer, &QLocalServer::newConnection, &window, [&] {
        while (auto *connection = activationServer.nextPendingConnection())
            connection->deleteLater();
        showWindow();
    });
    auto *quit = new QShortcut(QKeySequence::Quit, &window);
    QObject::connect(quit, &QShortcut::activated, &app, &QApplication::quit);

    if (!parser.isSet(background) && !app.isSessionRestored())
        showWindow();
    refresh();
    timer.start();
    const int result = app.exec();
    timer.stop();
    watcher.waitForFinished();
    return result;
}
