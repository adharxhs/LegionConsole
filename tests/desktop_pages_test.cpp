#include "console_navigation.h"
#include "desktop_pages.h"
#include "fan_page.h"
#include "network_page.h"

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QTimer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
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
        points->setCurrentIndex(2);
        auto *target = page.findChild<QSpinBox *>("fanTargetRpm");
        QVERIFY(target);
        QCOMPARE(target->value(), 1400);
        target->setValue(1500);
        auto *review = page.findChild<QPushButton *>("reviewFanTarget");
        QVERIFY(review && review->isEnabled());
        const auto answer = [&page](QMessageBox::StandardButton choice) {
            QTimer::singleShot(0, &page, [&page, choice] {
                auto *dialog = page.findChild<QMessageBox *>();
                if (dialog)
                    dialog->button(choice)->click();
            });
        };
        answer(QMessageBox::Cancel);
        review->click();
        QVERIFY(review->isEnabled());
        answer(QMessageBox::Yes);
        review->click();
        QTRY_VERIFY(!review->isEnabled());
        QCOMPARE(target->value(), 1500);
        points->setCurrentIndex(1);
        points->setCurrentIndex(2);
        QCOMPARE(target->value(), 1500);
        QCOMPARE(page.curveCeilings()[0], std::optional(4200));
    }

    void navigatesAndChangesSimulatedControlsDirectly()
    {
        ConsoleNavigation console;
        auto *audio = makeAudioPage(true);
        auto *display = makeDisplayPage(true);
        auto *network = makeNetworkPage(true);
        console.addPage(audio, "Audio", {});
        console.addPage(display, "Display", {});
        console.addPage(network, "Network", {});
        console.resize(1024, 700);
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
        QVERIFY(!control(audio, "Apply Default output level"));
        QVERIFY(!control(audio, "Apply Default microphone level"));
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

        auto *brightness = display->findChild<QSlider *>();
        auto *brightnessValue = display->findChild<QSpinBox *>();
        QVERIFY(brightness && brightnessValue);
        QVERIFY(!control(display, "Apply Screen brightness level"));
        QLabel *confirmed = nullptr;
        for (auto *label : display->findChildren<QLabel *>()) {
            if (label->accessibleName() == "Screen brightness")
                confirmed = label;
        }
        QVERIFY(confirmed);
        QCOMPARE(brightnessValue->value(), 55);
        QCOMPARE(confirmed->text(), QString("Current: 55%"));
        QTest::mouseClick(brightness, Qt::LeftButton, Qt::NoModifier,
                          QPoint(brightness->width() * 3 / 4, brightness->height() / 2));
        QVERIFY(brightness->value() >= 73 && brightness->value() <= 80);
        QCOMPARE(brightnessValue->value(), brightness->value());
        QTRY_COMPARE(confirmed->text(), QString("Current: %1%").arg(brightness->value()));

        const auto beforeDrag = confirmed->text();
        brightness->setSliderDown(true);
        brightness->setSliderPosition(42);
        QCOMPARE(brightnessValue->value(), 42);
        QTest::qWait(250);
        QCOMPARE(confirmed->text(), beforeDrag);
        brightness->setSliderDown(false);
        QTRY_COMPARE(confirmed->text(), QString("Current: 42%"));

        QTest::keyClick(brightness, Qt::Key_Right);
        QTRY_COMPARE(confirmed->text(), QString("Current: 43%"));
        auto *editor = brightnessValue->findChild<QLineEdit *>();
        QVERIFY(editor);
        editor->setFocus();
        editor->selectAll();
        QTest::keyClicks(editor, "81");
        QTest::qWait(250);
        QCOMPARE(confirmed->text(), QString("Current: 43%"));
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(confirmed->text(), QString("Current: 81%"));
        QCOMPARE(brightness->value(), 81);

        auto *high = control(display, "Keyboard backlight: High");
        auto *low = control(display, "Keyboard backlight: Low");
        auto *off = control(display, "Keyboard backlight: Off");
        QVERIFY(high && low && off && low->isChecked() && !high->isChecked());
        high->click();
        QVERIFY(high->isChecked() && !low->isChecked());
        navigation->setCurrentRow(0);
        navigation->setCurrentRow(1);
        QVERIFY(high->isChecked());

        navigation->setCurrentRow(2);
        QVERIFY(network->isVisible());
        for (auto *button : network->findChildren<QPushButton *>()) {
            if (button->text() == "Turn Wi-Fi off") {
                bool confirmedOff = false;
                QTimer reply;
                reply.setSingleShot(true);
                auto response = QMessageBox::Cancel;
                connect(&reply, &QTimer::timeout, this, [&] {
                    if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                        if (response == QMessageBox::Yes)
                            confirmedOff = true;
                        dialog->button(response)->click();
                    }
                });
                reply.start(0);
                button->click();
                QCOMPARE(button->text(), "Turn Wi-Fi off");
                response = QMessageBox::Yes;
                reply.start(0);
                button->click();
                QVERIFY(confirmedOff);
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
