#include "dashboard.h"
#include "history.h"
#include "linux_telemetry.h"
#include "telemetry.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QIcon>
#include <QLockFile>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSettings>
#include <QSysInfo>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <optional>

namespace {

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
    QString conservation;
};

struct DashboardSample {
    legion::Snapshot telemetry;
    std::optional<PowerStatus> power;
    legion::Indicators indicators;
};

QByteArray queryLegion(const QString &cli, const QString &argument)
{
    QProcess process;
    process.setProgram(cli);
    process.setArguments({argument});
    process.start();
    if (!process.waitForStarted(250) || !process.waitForFinished(750)) {
        process.kill();
        process.waitForFinished(250);
        return {};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return {};
    return process.readAllStandardOutput().trimmed();
}

PowerStatus readPowerStatus(bool simulated, legion::Scenario scenario)
{
    const auto unavailable = QObject::tr("Unavailable");
    const auto enabled = QObject::tr("Enabled");
    const auto disabled = QObject::tr("Disabled");
    if (simulated) {
        if (scenario == legion::Scenario::Normal || scenario == legion::Scenario::DiscreteOnly)
            return {QObject::tr("Balanced"), enabled};
        return {unavailable, unavailable};
    }

    QFile profileFile(QStringLiteral("/sys/firmware/acpi/platform_profile"));
    QString profile;
    if (profileFile.open(QIODevice::ReadOnly))
        profile = QString::fromUtf8(profileFile.read(4096)).trimmed();

    auto conservation = unavailable;
    const auto cli = QStandardPaths::findExecutable(QStringLiteral("legion_cli"));
    const QRegularExpression advertised(QStringLiteral(R"((?:^|[,{\s])batteryconservation-status(?:$|[,}\s]))"));
    if (!cli.isEmpty() && advertised.match(QString::fromUtf8(queryLegion(cli, "--help"))).hasMatch()) {
        const auto value = queryLegion(cli, "batteryconservation-status");
        if (value == "True")
            conservation = enabled;
        else if (value == "False")
            conservation = disabled;
    }
    return {profile.isEmpty() ? unavailable : profile, conservation};
}


}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("Legion Console");
    app.setApplicationVersion("0.1.0");
    app.setDesktopFileName("io.github.adharxhs.LegionConsole");
    app.setWindowIcon(QIcon::fromTheme(app.desktopFileName()));

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Read-only Lenovo Legion and LOQ telemetry"));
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
    QMainWindow window;
    window.setWindowTitle(app.applicationName());
    applyConsoleTheme(window);
    auto *dashboard = new Dashboard(simulated
        ? QObject::tr("Simulation · %1").arg(mode)
        : QObject::tr("Live telemetry · Read only"));
    auto *tabs = new QTabWidget;
    window.setCentralWidget(tabs);
    tabs->addTab(dashboard, QObject::tr("Overview"));
    auto *history = new HistoryPage(simulated, tabs);
    tabs->addTab(history, QObject::tr("History"));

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
    tabs->addTab(diagnosticPage, QObject::tr("Diagnostics"));
    legion::LinuxTelemetry linuxTelemetry;
    unsigned tick = 0;
    QFutureWatcher<DashboardSample> watcher;
    bool polling = false;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, dashboard, [&] {
        const auto sample = watcher.result();
        history->record(sample.telemetry);
        if (sample.power)
            dashboard->updatePower(sample.power->profile, sample.power->conservation);
        polling = false;
        dashboard->updateReadings(sample.telemetry, sample.indicators);
    });
    const auto refresh = [&] {
        if (!polling) {
            polling = true;
            watcher.setFuture(QtConcurrent::run([&] {
                const auto currentTick = tick++;
                DashboardSample sample;
                if (simulated) {
                    sample.telemetry = legion::simulate(currentTick, scenario);
                    sample.indicators = legion::simulateIndicators(currentTick, scenario);
                } else {
                    sample.telemetry = linuxTelemetry.sample(&sample.indicators);
                }
                if (currentTick % 10 == 0)
                    sample.power = readPowerStatus(simulated, scenario);
                return sample;
            }));
        }
    };
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, dashboard, refresh);
    refresh();
    timer.start(1000);
    window.resize(940, 760);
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
