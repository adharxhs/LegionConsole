#pragma once

#include "fan_curve.h"
#include "live_graph.h"

#include <QFutureWatcher>
#include <QWidget>

class QLabel;
class QComboBox;
class QPushButton;
class QSpinBox;
class FanPreview;
class QHBoxLayout;
class QSlider;
class QSettings;

class FanPage final : public QWidget {
public:
    explicit FanPage(bool simulated, QWidget *parent = nullptr);
    ~FanPage() override;

    const std::array<std::optional<int>, 2> &curveCeilings() const;
    void setSettings(QSettings &settings);
    void updateContext(const QString &profile, const QString &fanCondition);
    void recordReadings(qint64 timestamp, const legion::Snapshot &snapshot);
    void setCustomAvailable(bool available, bool switching);
    QPushButton *customModeButton() const { return switchCustom_; }
    void showProfileResult(const QString &message);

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
    void rebuildFaders();
    void syncFaders();
    std::optional<std::pair<int, int>> targetRange(int point, int fan) const;
    void confirmTarget();
    void applySharedCurve(int temperature, const QList<int> &speeds, bool save, bool spaced,
                          std::optional<int> firstRpm = {});
    void reapplySavedCurve();
    void restorePreviousCurve();

    bool simulated_;
    bool reapplyPending_ = false;
    QSettings *settings_ = nullptr;
    bool reload_ = false;
    bool writing_ = false;
    QString profile_;
    QString capability_;
    QString fanCondition_;
    void syncModeView();
    LiveHistory history_{8000};
    LiveGraph *speedHistory_;
    QLabel *modeStatus_;
    QPushButton *switchCustom_;
    QWidget *curveCard_;
    QWidget *pointDetails_;
    QLabel *status_;
    QLabel *feedback_;
    QPushButton *restore_;
    std::vector<legion::FanCurvePoint> failedRequest_;
    QHBoxLayout *faderLayout_;
    std::vector<QSlider *> faders_;
    std::vector<QLabel *> targets_;
    std::vector<QLabel *> temperatureLabels_;
    bool spacedDraft_ = false;
    FanPreview *preview_;
    QComboBox *points_;
    QComboBox *fans_;
    QSpinBox *target_;
    QSpinBox *firstTemperature_;
    QPushButton *review_;
    QPushButton *discard_;
    std::array<QLabel *, 5> details_;
    std::vector<legion::FanCurvePoint> curve_;
    std::vector<legion::FanCurvePoint> draftCurve_;
    std::array<std::optional<int>, 2> ceilings_;
    QFutureWatcher<Reading> watcher_;
};
