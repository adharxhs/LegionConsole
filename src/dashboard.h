#pragma once

#include "telemetry.h"

#include <QWidget>

class QLabel;
class CpuActivityChart;

class Dashboard final : public QWidget {
public:
    explicit Dashboard(const QString &source, QWidget *parent = nullptr);
    void updateReadings(const legion::Snapshot &snapshot);
    void updatePower(const QString &profile, const QString &conservation);

private:
    std::array<QLabel *, legion::MetricCount> values_{};
    QLabel *profile_;
    QLabel *conservation_;
    CpuActivityChart *activity_;
};

void applyConsoleTheme(QWidget &window);
