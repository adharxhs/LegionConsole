#include "console_navigation.h"
#include "desktop_pages.h"
#include "fan_page.h"
#include "network_page.h"

#include <QLabel>
#include <QDir>
#include <QScrollArea>
#include <QScrollBar>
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
        page.updateContext("custom", {});
        auto *points = page.findChild<QComboBox *>("fanCurvePoint");
        QVERIFY(points);
        QTRY_COMPARE(points->count(), 7);
        QCOMPARE(page.curveCeilings()[0], std::optional(4200));
        QCOMPARE(page.curveCeilings()[1], std::optional(4500));
        const auto sliders = page.findChildren<QSlider *>();
        QCOMPARE(sliders.size(), 7);
        QVERIFY(!sliders.front()->isEnabled());
        QVERIFY(!sliders.back()->isEnabled());
        sliders[2]->setValue(16);
        QCOMPARE(points->currentIndex(), 2);
        points->setCurrentIndex(1);
        points->setCurrentIndex(2);
        auto *target = page.findChild<QSpinBox *>("fanTargetRpm");
        QVERIFY(target);
        QCOMPARE(target->value(), 1600);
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
        auto *fans = page.findChild<QComboBox *>("fanCurveFan");
        QVERIFY(fans);
        fans->setCurrentIndex(1);
        QCOMPARE(target->value(), 1500);
        fans->setCurrentIndex(0);
        points->setCurrentIndex(6);
        QVERIFY(!target->isEnabled());
        points->setCurrentIndex(2);
        QVERIFY(target->isEnabled());

        page.resize(485, 480);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *scroll = page.findChild<QScrollArea *>();
        QVERIFY(scroll);
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        auto *plot = page.findChild<QWidget *>("fanCurvePlot");
        QVERIFY(plot && plot->isVisible());
        // Drag the simulated Fan 1 point at step 3 from 1500 to 1700 RPM.
        const auto area = QRectF(plot->rect()).adjusted(54, 14, -22, -29);
        const int x = qRound(area.left() + area.width() / 3);
        const auto y = [&](int rpm) { return qRound(area.bottom() - area.height() * rpm / 4500); };
        QTest::mousePress(plot, Qt::LeftButton, {}, {x, y(1500)});
        QTest::mouseMove(plot, {x, y(1700)});
        QCOMPARE(target->value(), 1700);
        QTest::mouseRelease(plot, Qt::LeftButton, {}, {x, y(1700)});
        QVERIFY(review->isEnabled());
        answer(QMessageBox::Yes);
        review->click();
        QTRY_VERIFY(!review->isEnabled());
        points->setCurrentIndex(1);
        points->setCurrentIndex(2);
        QCOMPARE(target->value(), 1700);
        fans->setCurrentIndex(1);
        QCOMPARE(target->value(), 1500);
    }

    void showsOneHotEndpointAndEditableSharedSlidersOnLiveLoq()
    {
        if (!qEnvironmentVariableIsSet("LEGION_FAN_EDITOR_TEST_LIVE"))
            QSKIP("Live fan editor check is opt-in");
        QCOMPARE(legion::fanCurveCapability(), "available");
        FanPage page(false);
        page.updateContext("custom", "available");
        page.resize(960, 720);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *points = page.findChild<QComboBox *>("fanCurvePoint");
        auto *target = page.findChild<QSpinBox *>("fanTargetRpm");
        QVERIFY(points && target);
        QTRY_COMPARE_WITH_TIMEOUT(points->count(), 8, 8000);
        QVERIFY(points->itemText(7).contains("108"));
        const auto sliders = page.findChildren<QSlider *>();
        QList<QSlider *> visible;
        for (auto *slider : sliders) {
            if (slider->isVisible())
                visible.append(slider);
        }
        QCOMPARE(visible.size(), 8);
        QVERIFY(!visible.back()->isEnabled());
        for (int i = 0; i < 7; ++i)
            QVERIFY(visible[i]->isEnabled());
        QVERIFY(points->itemText(0).contains("45"));
        const int newTarget = visible.front()->value() == 20 ? 21 : 20;
        visible.front()->setValue(newTarget);
        QCOMPARE(target->value(), newTarget * 100);
        const int hotterTarget = visible[5]->value();
        visible[3]->setValue(41);
        QCOMPARE(target->value(), 4100);
        QCOMPARE(target->maximum(), 4200);
        QCOMPARE(visible[5]->value(), std::max(hotterTarget, 41));
        QCOMPARE(visible.back()->value(), 42);
        const auto captures = qEnvironmentVariable("LEGION_MONITOR_TEST_CAPTURES");
        if (!captures.isEmpty() && QDir().mkpath(captures)) {
            auto *plot = page.findChild<QWidget *>("fanCurvePlot");
            QVERIFY(plot && plot->grab().save(QDir(captures).filePath("Fans-curve-axes.png")));
            auto *history = page.findChild<QWidget *>("fanSpeedHistory");
            QVERIFY(history);
            auto *historyPlot = history->findChild<QWidget *>("livePlot");
            QVERIFY(historyPlot && historyPlot->grab().save(QDir(captures).filePath("Fans-history-axes.png")));
        }
    }

    void showsFanHistoryAndRevealsEditorOnlyInCustomMode()
    {
        FanPage page(true);
        page.resize(720, 520);
        page.updateContext("balanced", {});
        page.setCustomAvailable(true, false);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *history = page.findChild<QWidget *>("fanSpeedHistory");
        auto *editor = page.findChild<QWidget *>("fanCurvePlot");
        auto *button = page.customModeButton();
        QVERIFY(history && history->isVisible());
        QVERIFY(button->isVisible() && button->isEnabled());
        QVERIFY(editor && !editor->isVisible());
        const auto snapshot = legion::simulate(10, legion::Scenario::Normal);
        page.recordReadings(QDateTime::currentMSecsSinceEpoch(), snapshot);
        page.updateContext("custom", {});
        QTRY_VERIFY(editor->isVisible());
        QVERIFY(history->isVisible());
        QVERIFY(!button->isVisible());
        page.hide();
        page.show();
        QVERIFY(editor->isVisible());
        page.updateContext("performance", {});
        QVERIFY(!editor->isVisible());
        QVERIFY(button->isVisible());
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
