#pragma once

#include "fan_curve.h"

#include <QFutureWatcher>
#include <QWidget>

class QLabel;
class QComboBox;
class QPushButton;
class QSpinBox;
class FanPreview;

class FanPage final : public QWidget {
public:
    explicit FanPage(bool simulated, QWidget *parent = nullptr);
    ~FanPage() override;

    const std::array<std::optional<int>, 2> &curveCeilings() const;
    void updateContext(const QString &profile, const QString &fanCondition);

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct Reading {
        std::vector<legion::FanCurvePoint> points;
        QString capability;
    };

    void loadCurve();
    void showCurve(Reading reading);
    void showPoint();
    void updateDraft();
    void confirmTarget();

    bool simulated_;
    bool reload_ = false;
    bool writing_ = false;
    QString profile_;
    QString capability_;
    QString fanCondition_;
    QLabel *status_;
    QLabel *feedback_;
    FanPreview *preview_;
    QComboBox *points_;
    QComboBox *fans_;
    QSpinBox *target_;
    QPushButton *review_;
    std::array<QLabel *, 5> details_;
    std::vector<legion::FanCurvePoint> curve_;
    std::array<std::optional<int>, 2> ceilings_;
    QFutureWatcher<Reading> watcher_;
};
