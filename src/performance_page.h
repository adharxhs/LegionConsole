#pragma once

#include "indicators.h"

#include <QWidget>

class QComboBox;
class QLabel;

class PerformancePage final : public QWidget {
public:
    explicit PerformancePage(QWidget *parent = nullptr);
    void updateReadings(const legion::Indicators &indicators);

private:
    void showPolicy(int index);

    QLabel *profiles_;
    QLabel *boost_;
    QComboBox *policies_;
    QLabel *policyDetails_;
    std::vector<legion::CpuPolicy> currentPolicies_;
};
