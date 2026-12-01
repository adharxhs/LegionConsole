#include "console_navigation.h"
#include "desktop_pages.h"
#include "fan_page.h"
#include "network_page.h"

#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QComboBox>
#include <QtTest>

class DesktopPagesTest : public QObject {
    Q_OBJECT

private slots:
    void loadsFanCurveBeforeOpeningPage()
    {
        FanPage page(true);
        auto *points = page.findChild<QComboBox *>();
        QVERIFY(points);
        QTRY_COMPARE(points->count(), 7);
        QCOMPARE(page.curveCeilings()[0], std::optional(4200));
        QCOMPARE(page.curveCeilings()[1], std::optional(4500));
        QVERIFY(page.findChildren<QPushButton *>().isEmpty());
    }

    void navigatesAndAppliesSimulatedControls()
    {
        ConsoleNavigation console;
        auto *audio = makeAudioPage(true);
        auto *display = makeDisplayPage(true);
        auto *lighting = makeLightingPage(true);
        auto *network = makeNetworkPage(true);
        console.addPage(audio, "Audio", {});
        console.addPage(display, "Display", {});
        console.addPage(lighting, "Lighting", {});
        console.addPage(network, "Network", {});
        console.show();

        auto *navigation = console.findChild<QListWidget *>();
        QVERIFY(navigation);
        QCOMPARE(navigation->currentRow(), 0);
        QVERIFY(audio->isVisible());
        QVERIFY(!display->isVisible());

        const auto control = [](QWidget *page, const QString &name) -> QPushButton * {
            for (auto *button : page->findChildren<QPushButton *>()) {
                if (button->accessibleName() == name)
                    return button;
            }
            return nullptr;
        };
        auto *toggle = control(audio, "Toggle Default microphone mute");
        QVERIFY(toggle && toggle->isEnabled());
        toggle->click();
        QCOMPARE(toggle->text(), "Unmute");
        toggle->click();
        QCOMPARE(toggle->text(), "Mute");

        navigation->setCurrentRow(1);
        QVERIFY(display->isVisible());
        QVERIFY(!audio->isVisible());
        auto *modes = display->findChild<QPlainTextEdit *>();
        QVERIFY(modes && modes->toPlainText().contains("144 Hz (current)"));

        navigation->setCurrentRow(2);
        QVERIFY(lighting->isVisible());
        QVERIFY(!lighting->findChild<QSpinBox *>());
        auto *high = control(lighting, "Keyboard backlight: High");
        auto *low = control(lighting, "Keyboard backlight: Low");
        auto *off = control(lighting, "Keyboard backlight: Off");
        QVERIFY(high && low && off && low->isChecked() && !high->isChecked());
        high->click();
        QVERIFY(high->isChecked() && !low->isChecked());
        navigation->setCurrentRow(0);
        navigation->setCurrentRow(2);
        QVERIFY(high->isChecked());

        navigation->setCurrentRow(3);
        QVERIFY(network->isVisible());
        for (auto *button : network->findChildren<QPushButton *>()) {
            if (button->text() == "Turn Wi-Fi off") {
                button->click();
                QCOMPARE(button->text(), "Turn Wi-Fi on");
                button->click();
                QCOMPARE(button->text(), "Turn Wi-Fi off");
                return;
            }
        }
        QFAIL("Wi-Fi control unavailable");
    }
};

QTEST_MAIN(DesktopPagesTest)
#include "desktop_pages_test.moc"
