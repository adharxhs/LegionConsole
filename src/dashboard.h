#pragma once

#include "indicators.h"

#include <QWidget>

class Gauge;
class QGridLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;
class ReadingBar;

class Dashboard final : public QWidget {
public:
    explicit Dashboard(const QString &source, QWidget *parent = nullptr);
    void updateReadings(const legion::Snapshot &snapshot, const legion::Indicators &indicators);
    void updatePower(const QString &profile, const QString &conservation);
    QPushButton *conservationButton() const;
    void showConservationResult(const QString &text);

private:
    struct GpuView {
        QWidget *container;
        Gauge *usage;
        ReadingBar *clock;
        ReadingBar *vram;
    };

    Gauge *cpu_;
    Gauge *ram_;
    std::array<Gauge *, 3> fans_;
    QGridLayout *coresLayout_;
    std::vector<Gauge *> cores_;
    QVBoxLayout *graphicsLayout_;
    QLabel *graphicsEmpty_;
    std::vector<GpuView> gpus_;
    ReadingBar *clock_;
    ReadingBar *swap_;
    QLabel *cpuTemperature_;
    QLabel *gpuTemperature_;
    QLabel *battery_;
    QLabel *profile_;
    QLabel *conservation_;
    QPushButton *conservationAction_;
    QLabel *conservationResult_;
};

void applyConsoleTheme(QWidget &window);
