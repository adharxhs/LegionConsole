#pragma once

#include "fan_curve.h"

#include <QFutureWatcher>
#include <QWidget>

class QLabel;
class QComboBox;
class FanPreview;

class FanPage final : public QWidget {
public:
    explicit FanPage(bool simulated, QWidget *parent = nullptr);
    ~FanPage() override;

    const std::array<std::optional<int>, 2> &curveCeilings() const;
    void updateProfile(const QString &profile);

private:
    void loadCurve();
    void showCurve(const std::vector<legion::FanCurvePoint> &points);
    void showPoint(int index);

    bool simulated_;
    bool reload_ = false;
    QString profile_;
    QLabel *status_;
    FanPreview *preview_;
    QComboBox *points_;
    std::array<QLabel *, 5> details_;
    std::vector<legion::FanCurvePoint> curve_;
    std::array<std::optional<int>, 2> ceilings_;
    QFutureWatcher<std::vector<legion::FanCurvePoint>> watcher_;
};
