#include "desktop_controls.h"

#include <QtTest>

class DesktopControlsTest : public QObject {
    Q_OBJECT

private slots:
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
