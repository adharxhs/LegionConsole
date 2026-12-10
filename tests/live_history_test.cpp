#include "live_graph.h"
#include "history.h"
#include "graph_style.h"
#include <QDir>
#include "ui_format.h"

#include <QTimeZone>

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTest>

class LiveHistoryTest : public QObject {
    Q_OBJECT

private slots:
    void formatsClockAndReadings()
    {
        QLocale::setDefault(QLocale::c());
        QWidget window;
        const QDateTime afternoon(QDate(2026, 12, 4), QTime(15, 8, 9), QTimeZone::UTC);
        QCOMPARE(formatClockTime(window, afternoon), QString("3:08:09 PM"));
        QCOMPARE(formatClockTime(window, QDateTime(afternoon.date(), QTime(0, 0), QTimeZone::UTC)), QString("12:00:00 AM"));
        QCOMPARE(formatClockTime(window, QDateTime(afternoon.date(), QTime(12, 0), QTimeZone::UTC)), QString("12:00:00 PM"));
        window.setProperty(Clock24HourProperty, true);
        QCOMPARE(formatClockTime(window, afternoon), QString("15:08:09"));
        QCOMPARE(formatClockTime(window, afternoon, true), QString("Dec 4, 15:08:09"));
        QCOMPARE(displayMetric(12.3451, "%"), QString("12.3%"));
        QCOMPARE(displayMetric(52.1, "°C"), QString("52.1 °C"));
        QCOMPARE(displayMetric(0.0008, "MiB/s"), QString("<0.01 MiB/s"));
        QCOMPARE(formatNumber(-0.001), QString("0"));
    }

    void roundsDynamicAxisWithoutClippingReadings()
    {
        QCOMPARE(roundedGraphCeiling(0), 1.0);
        QCOMPARE(roundedGraphCeiling(0.00079), 0.0008);
        QCOMPARE(roundedGraphCeiling(21), 40.0);
        QCOMPARE(roundedGraphCeiling(134), 200.0);
        QCOMPARE(roundedGraphCeiling(4200), 5000.0);
    }

    void keepsMissingDistinctFromZero()
    {
        LiveHistory history;
        history.record(1000, {{QStringLiteral("cpu"), 0}});
        history.record(2000, {{QStringLiteral("cpu"), {}}});
        history.record(3000, {{QStringLiteral("cpu"), 90.0}});
        QCOMPARE(history.points("cpu").size(), 3u);
        QCOMPARE(history.points("cpu").front().value, legion::Value{0});
        QVERIFY(!history.points("cpu")[1].value);

        LiveGraph graph(history, "CPU usage", {{ "Total", "%" }}, 100);
        graph.setKeys({"cpu"});
        graph.resize(300, 200);
        graph.show();
        graph.refresh();
        const auto *legend = graph.findChild<QLabel *>("graphLegend");
        QVERIFY(legend);
        QVERIFY(legend->text().contains("90.0%"));
        const auto *time = graph.findChild<QLabel *>("graphInspectionTime");
        QVERIFY(time && time->text().isEmpty());
        auto *plot = graph.findChild<QWidget *>("livePlot");
        QVERIFY(plot);
        QTest::keyClick(plot, Qt::Key_Left);
        QVERIFY(legend->text().contains("Unavailable"));
        QVERIFY(!time->text().isEmpty());
        QVERIFY(!time->text().contains("sample", Qt::CaseInsensitive));
        QVERIFY(time->text().contains(QLocale().amText()) || time->text().contains(QLocale().pmText()));
        QTest::keyClick(plot, Qt::Key_Left);
        QVERIFY(legend->text().contains("0.0%"));
        QTest::keyClick(plot, Qt::Key_Escape);
        QVERIFY(legend->text().contains("90.0%"));
        QVERIFY(time->text().isEmpty());
        auto *range = graph.findChild<QComboBox *>();
        QCOMPARE(range->count(), 3);
        QCOMPARE(range->itemText(1), QString("60 s"));
    }

    void historyUsesTheSameClockAndPrecision()
    {
        HistoryPage page(true);
        page.resize(900, 600);
        page.show();
        auto reading = legion::simulate(1, legion::Scenario::Normal);
        reading[legion::CpuUsage].value = 12.3451;
        page.record(reading);

        const auto *range = page.findChild<QComboBox *>();
        QVERIFY(range);
        for (int index = 0; index < range->count(); ++index)
            QVERIFY(range->itemText(index).endsWith(" s"));
        const auto *time = page.findChild<QLabel *>("graphInspectionTime");
        QVERIFY(time && time->text().isEmpty());
        bool foundRoundedUsage = false;
        for (const auto *series : page.findChildren<QPushButton *>("historySeries"))
            foundRoundedUsage |= series->text().contains("12.3%");
        QVERIFY(foundRoundedUsage);
        auto *plot = page.findChild<QWidget *>("historyPlot");
        QVERIFY(plot);
        const auto captures = qEnvironmentVariable("LEGION_MONITOR_TEST_CAPTURES");
        if (!captures.isEmpty() && QDir().mkpath(captures))
            QVERIFY(plot->grab().save(QDir(captures).filePath("History-axes.png")));
        QTest::keyClick(plot, Qt::Key_Left);
        QVERIFY(time->text().contains(QLocale().amText()) || time->text().contains(QLocale().pmText()));
        page.setProperty(Clock24HourProperty, true);
        QTest::keyClick(plot, Qt::Key_Escape);
        QVERIFY(time->text().isEmpty());
        QTest::keyClick(plot, Qt::Key_Left);
        QVERIFY(!time->text().isEmpty());
        QVERIFY(!time->text().contains(QLocale().amText()) && !time->text().contains(QLocale().pmText()));
    }

    void breaksTheLineWhenADeviceDisappears()
    {
        LiveHistory history;
        history.record(1000, {{QStringLiteral("device"), 4}});
        history.record(2000, {});
        history.record(3000, {{QStringLiteral("device"), 9}});
        QCOMPARE(history.points("device").size(), 3u);
        QVERIFY(!history.points("device")[1].value);
    }

    void expiresInactiveSeries()
    {
        LiveHistory history;
        history.record(1000, {{QStringLiteral("old"), 4}});
        history.record(302000, {{QStringLiteral("new"), 5}});
        QVERIFY(history.points("old").empty());
        QCOMPARE(history.points("new").size(), 1u);
    }
};

QTEST_MAIN(LiveHistoryTest)
#include "live_history_test.moc"
