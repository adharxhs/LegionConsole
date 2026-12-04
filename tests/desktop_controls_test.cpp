#include "desktop_controls.h"
#include "nvidia_telemetry.h"

#include <QtTest>

class DesktopControlsTest : public QObject {
    Q_OBJECT

private slots:
    void attachesSampleToMatchingPciDevice()
    {
        using namespace legion;
        GpuIndicators gpu;
        gpu.address = "0000:01:00.0";
        QVERIFY(!parseNvidiaSample("00000000:02:00.0, Wrong GPU, 15, 100, 6144, 200, 2450, 41.5, 5", gpu));
        QCOMPARE(gpu.usage.status, Status::Unsupported);
        QVERIFY(parseNvidiaSample("00000000:01:00.0, RTX 4050, 0, 512, 6144, 210, 2500, 41.5, [N/A]", gpu));
        QCOMPARE(gpu.name, "RTX 4050");
        QCOMPARE(gpu.usage.status, Status::Available);
        QCOMPARE(gpu.usage.value, 0);
        QVERIFY(gpu.vram);
        QCOMPARE(gpu.vram->used, .5);
        QCOMPARE(gpu.temperature.value, 41.5);
        QCOMPARE(gpu.watts.status, Status::Missing);
    }

    void keepsUnsupportedNvidiaProcessReadingsMissing()
    {
        const auto values = legion::parseNvidiaProcessUsage(
            "# gpu pid type sm mem enc dec command\n"
            "0 431 G 0 12 - - window\n"
            "0 432 C - - - - unavailable\n"
            "1 434 C 87 2 0 0 worker\n"
            "0 434 C 13 2 0 0 worker\n"
            "1 437 C 102 2 0 0 invalid");
        QCOMPARE(values.size(), 2u);
        QCOMPARE(values.at(431), 0.0);
        QCOMPARE(values.at(434), 87.0);
    }

    void parsesVolumeWithoutConfusingMuteOrZero()
    {
        using legion::parseWirePlumberVolume;
        const auto zero = parseWirePlumberVolume("Volume: 0.00");
        QVERIFY(zero);
        QCOMPARE(zero->value, 0);
        QCOMPARE(zero->muted, std::optional(false));
        const auto boosted = parseWirePlumberVolume("Volume: 1.25 [MUTED]\n");
        QVERIFY(boosted);
        QCOMPARE(boosted->value, 125);
        QCOMPARE(boosted->maximum, 100);
        QCOMPARE(boosted->muted, std::optional(true));
        QVERIFY(!parseWirePlumberVolume("Volume: nan"));
        QVERIFY(!parseWirePlumberVolume("Volume: 0.90 [UNKNOWN]"));
        QVERIFY(!parseWirePlumberVolume("Error: default node is unavailable"));
    }
};

QTEST_GUILESS_MAIN(DesktopControlsTest)
#include "desktop_controls_test.moc"
