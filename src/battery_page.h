#pragma once

#include "indicators.h"

#include <QWidget>

class QLabel;

class BatteryPage final : public QWidget {
public:
    explicit BatteryPage(QWidget *parent = nullptr);
    void updateReadings(const legion::Snapshot &snapshot, const legion::BatteryIndicators &battery);

private:
    std::array<QLabel *, 9> values_;
};
