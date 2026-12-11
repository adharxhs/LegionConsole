#pragma once

#include "live_graph.h"

#include <QThread>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class HistoryChart;
class HistoryStore;

class HistoryPage final : public QWidget {
public:
    explicit HistoryPage(bool simulated, QWidget *parent = nullptr, LiveHistory *recent = nullptr,
                         const QString &databasePath = {});
    ~HistoryPage() override;
    void record(const legion::Snapshot &snapshot, LiveHistory::Readings monitor = {}, qint64 timestamp = 0);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void reload();
    void exportCsv();
    QThread worker_;
    HistoryStore *store_;
    HistoryChart *chart_;
    QLabel *status_;
    QComboBox *range_;
    QComboBox *metric_;
    QPushButton *export_;
    LiveHistory archive_{300000};
    LiveGraph *archiveGraph_;
    std::vector<std::pair<qint64, LiveHistory::Readings>> pending_;
    QStringList lastMetrics_;
    qint64 lastMonitor_ = 0;
    qint64 lastRecord_ = 0;
    unsigned request_ = 0;
    bool ready_ = false;
};
