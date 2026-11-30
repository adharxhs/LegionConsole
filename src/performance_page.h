#pragma once

#include "indicators.h"

#include <QWidget>

class QLabel;
class QTableWidget;

class PerformancePage final : public QWidget {
public:
    explicit PerformancePage(QWidget *parent = nullptr);
    void updateReadings(const legion::Indicators &indicators);

private:
    QLabel *boost_;
    QTableWidget *profiles_;
    QTableWidget *policies_;
};
