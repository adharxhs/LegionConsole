#include "linux_telemetry.h"

#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

class LinuxTelemetryTest : public QObject {
    Q_OBJECT

private slots:
    void samplesAndRecoversFromMissingInputs()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto write = [&](const QString &path, const QByteArray &value) {
            const auto fullPath = root.filePath(path);
            QVERIFY(QDir().mkpath(QFileInfo(fullPath).absolutePath()));
            QFile file(fullPath);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(value), value.size());
        };
        write("proc/stat", "cpu 100 0 0 100 0 0 0 0\n");
        write("sys/class/power_supply/BAT1/type", "Battery\n");
        write("sys/class/power_supply/BAT1/capacity", "0\n");
        write("sys/class/hwmon/hwmon2/name", "legion_hwmon\n");
        write("sys/class/hwmon/hwmon2/fan1_input", "1600\n");
        write("sys/class/hwmon/hwmon2/fan2_input", "2100\n");
        write("sys/class/hwmon/hwmon3/name", "k10temp\n");
        write("sys/class/hwmon/hwmon3/temp1_input", "48000\n");

        legion::LinuxTelemetry backend(root.path().toStdString());
        const auto first = backend.sample();
        QCOMPARE(first[legion::CpuUsage].status, legion::Status::Missing);
        QCOMPARE(first[legion::Battery].status, legion::Status::Available);
        QCOMPARE(first[legion::Battery].value, 0.0);
        QCOMPARE(first[legion::FanSpeed].value, 1600.0);
        QCOMPARE(first[legion::SecondFanSpeed].value, 2100.0);
        QCOMPARE(first[legion::ThirdFanSpeed].status, legion::Status::Unsupported);
        QCOMPARE(first[legion::CpuTemperature].value, 48.0);
        QCOMPARE(first[legion::GpuUsage].status, legion::Status::Unsupported);

        write("proc/stat", "cpu 120 0 0 180 0 0 0 0\n");
        QCOMPARE(backend.sample()[legion::CpuUsage].value, 20.0);
        QVERIFY(QFile::remove(root.filePath("proc/stat")));
        QCOMPARE(backend.sample()[legion::CpuUsage].status, legion::Status::Missing);
        write("proc/stat", "cpu 140 0 0 260 0 0 0 0\n");
        QCOMPARE(backend.sample()[legion::CpuUsage].status, legion::Status::Missing);
    }
};

QTEST_GUILESS_MAIN(LinuxTelemetryTest)
#include "linux_telemetry_test.moc"
