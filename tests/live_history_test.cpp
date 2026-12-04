#include "live_graph.h"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QTest>

class LiveHistoryTest : public QObject {
    Q_OBJECT

private slots:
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
        QVERIFY(legend->text().contains("90%"));
        auto *plot = graph.findChild<QWidget *>("livePlot");
        QVERIFY(plot);
        QTest::keyClick(plot, Qt::Key_Left);
        QVERIFY(legend->text().contains("Unavailable"));
        QTest::keyClick(plot, Qt::Key_Left);
        QVERIFY(legend->text().contains("0%"));
        QTest::keyClick(plot, Qt::Key_Escape);
        QVERIFY(legend->text().contains("90%"));
        QCOMPARE(graph.findChild<QComboBox *>()->count(), 3);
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
