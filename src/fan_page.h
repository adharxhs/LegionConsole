#pragma once

#include "fan_curve.h"

#include <QFutureWatcher>
#include <QWidget>

class QLabel;
class QPushButton;
class QTableWidget;
class FanPreview;

class FanPage final : public QWidget {
public:
    explicit FanPage(bool simulated, QWidget *parent = nullptr);
    ~FanPage() override;

private:
    void refresh();
    void showCurve(const std::vector<legion::FanCurvePoint> &points);

    bool simulated_;
    QLabel *status_;
    QPushButton *refresh_;
    FanPreview *preview_;
    QTableWidget *table_;
    QFutureWatcher<std::vector<legion::FanCurvePoint>> watcher_;
};
