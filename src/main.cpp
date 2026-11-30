#include "telemetry.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QString format(legion::Reading reading, const QString &unit)
{
    using enum legion::Status;
    switch (reading.status) {
    case Available:
        return QString::number(reading.value) + unit;
    case Missing:
        return QObject::tr("Unavailable");
    case Unsupported:
        return QObject::tr("Unsupported");
    case Stale:
        return QObject::tr("%1%2 (stale)").arg(reading.value).arg(unit);
    }
    return {};
}

}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("Legion Control Center");
    app.setApplicationVersion("0.1.0");

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Read-only telemetry simulator"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption simulate("simulate", "Simulator scenario: normal, limited, or timeout.",
                                      "scenario", "normal");
    const QCommandLineOption exitAfter("exit-after-ms", "Close after this many milliseconds.",
                                       "milliseconds");
    parser.addOptions({simulate, exitAfter});
    parser.process(app);

    const auto mode = parser.value(simulate);
    legion::Scenario scenario = legion::Scenario::Normal;
    if (mode == "limited")
        scenario = legion::Scenario::Limited;
    else if (mode == "timeout")
        scenario = legion::Scenario::Timeout;
    else if (mode != "normal")
        parser.showHelp(2);

    if (parser.isSet(exitAfter)) {
        bool ok = false;
        const int milliseconds = parser.value(exitAfter).toInt(&ok);
        if (!ok || milliseconds < 1)
            parser.showHelp(2);
        QTimer::singleShot(milliseconds, &app, &QApplication::quit);
    }

    QMainWindow window;
    window.setWindowTitle(app.applicationName());
    auto *dashboard = new QWidget;
    window.setCentralWidget(dashboard);
    auto *layout = new QVBoxLayout(dashboard);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(16);

    auto *heading = new QLabel(QObject::tr("System overview"));
    auto titleFont = heading->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.5);
    titleFont.setBold(true);
    heading->setFont(titleFont);
    layout->addWidget(heading);
    layout->addWidget(new QLabel(QObject::tr("Simulated telemetry · %1 scenario").arg(mode)));

    const std::array<QString, legion::MetricCount> names{
        QObject::tr("CPU usage"), QObject::tr("Integrated GPU usage"),
        QObject::tr("Discrete GPU usage"), QObject::tr("CPU temperature"),
        QObject::tr("Fan speed"), QObject::tr("Battery charge")
    };
    const std::array<QString, legion::MetricCount> units{"%", "%", "%", " °C", " RPM", "%"};
    std::array<QLabel *, legion::MetricCount> values{};
    auto *form = new QFormLayout;
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = new QLabel;
        values[i]->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        values[i]->setAccessibleName(names[i]);
        form->addRow(names[i], values[i]);
    }
    layout->addLayout(form);
    layout->addStretch();

    unsigned tick = 0;
    const auto refresh = [&] {
        const auto snapshot = legion::simulate(tick++, scenario);
        for (std::size_t i = 0; i < values.size(); ++i)
            values[i]->setText(format(snapshot[i], units[i]));
    };
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, dashboard, refresh);
    refresh();
    timer.start(1000);
    window.resize(560, 360);
    window.show();
    return app.exec();
}
