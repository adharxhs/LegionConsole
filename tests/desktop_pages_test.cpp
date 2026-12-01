#include "console_navigation.h"
#include "desktop_pages.h"
#include "fan_page.h"
#include "network_page.h"

#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QtTest>

class DesktopPagesTest : public QObject {
    Q_OBJECT

private slots:
    void loadsFanCurveBeforeOpeningPage()
    {
        FanPage page(true);
        auto *table = page.findChild<QTableWidget *>();
        QVERIFY(table);
        QTRY_COMPARE(table->rowCount(), 7);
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
        auto *brightness = lighting->findChild<QSpinBox *>();
        QVERIFY(brightness && brightness->isEnabled());
        QCOMPARE(brightness->maximum(), 2);
        brightness->setValue(2);
        auto *apply = control(lighting, "Apply Keyboard backlight level");
        QVERIFY(apply && apply->isEnabled());
        apply->click();
        navigation->setCurrentRow(0);
        navigation->setCurrentRow(2);
        QCOMPARE(brightness->value(), 2);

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
