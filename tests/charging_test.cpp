#include "control/charging.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

class ChargingTest : public QObject {
    Q_OBJECT

private slots:
    void validatesHardwareAndReadsBack()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        auto write = [&](const QString &path, const QByteArray &value) {
            const auto target = root.filePath(path);
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QFile file(target);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(value), value.size());
        };
        const auto file = QStringLiteral("sys/bus/platform/drivers/ideapad_acpi/VPC2004:00/conservation_mode");
        write(file, "0\n");
        const legion::Charging charging(root.path());
        QCOMPARE(charging.capability(), "unverified-device");
        QCOMPARE(charging.setConservationMode(true), "unverified-device");
        QCOMPARE(charging.conservationMode(), std::optional(false));

        write("sys/class/dmi/id/product_name", "83JC\n");
        write("sys/class/dmi/id/bios_version", "PQCN26WW\n");
        write("sys/module/legion_laptop/drivers/platform:legion/legion/rapidcharge", "0\n");
        QVERIFY(QDir().mkpath(root.filePath("sys/module/legion_laptop")));
        QCOMPARE(charging.capability(), "available");
        QCOMPARE(charging.setConservationMode(true), "confirmed");
        QCOMPARE(charging.conservationMode(), std::optional(true));
        QCOMPARE(charging.setConservationMode(false), "confirmed");

        const auto rapid = QStringLiteral("sys/module/legion_laptop/drivers/platform:legion/legion/rapidcharge");
        write(rapid, "1\n");
        QCOMPARE(charging.setConservationMode(true), "rapid-charge-active");
        QCOMPARE(charging.conservationMode(), std::optional(false));
        write(rapid, "unknown\n");
        QCOMPARE(charging.setConservationMode(true), "rapid-charge-unknown");

        QVERIFY(QFile::remove(root.filePath(file)));
        QCOMPARE(charging.capability(), "control-unavailable");
        QCOMPARE(charging.setConservationMode(false), "control-unavailable");
    }
};

QTEST_GUILESS_MAIN(ChargingTest)
#include "charging_test.moc"
