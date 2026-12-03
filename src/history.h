#pragma once

#include "telemetry.h"

#include <QSqlDatabase>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class HistoryChart;

class HistoryPage final : public QWidget {
public:
    explicit HistoryPage(bool simulated, QWidget *parent = nullptr);
    ~HistoryPage() override;
    void record(const legion::Snapshot &snapshot);

private:
    void exportCsv();
    QSqlDatabase database_;
    HistoryChart *chart_;
    QLabel *status_;
    QComboBox *range_;
    QPushButton *export_;
    qint64 lastRecord_ = 0;
};
