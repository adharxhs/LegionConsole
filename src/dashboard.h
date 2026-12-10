#pragma once

#include "indicators.h"

#include <QWidget>

class Gauge;
class QGridLayout;
class QBoxLayout;
class QLabel;
class QPushButton;
class QResizeEvent;
class QVBoxLayout;
class ReadingBar;

enum class OverviewPanel : std::size_t { Processor, Thermals, Graphics, Power, Count };

class Dashboard final : public QWidget {
public:
    explicit Dashboard(const QString &source, QWidget *parent = nullptr);
    void updateReadings(const legion::Snapshot &snapshot, const legion::Indicators &indicators);
    void updatePower(const QString &profile, const QString &conservation);
    const std::array<QPushButton *, 2> &conservationButtons() const { return conservationActions_; }
    QPushButton *fansShortcut() const { return fansShortcut_; }
    QPushButton *powerShortcut() const { return powerShortcut_; }
    std::array<QPushButton *, 4> modeButtons{};
    void showConservationResult(const QString &text);
    void setPanelVisible(OverviewPanel panel, bool visible);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void arrangePanels(int columns);
    void arrangeGraphics();

    struct GpuView {
        QWidget *container;
        QLabel *name;
        Gauge *usage;
        QLabel *temperature;
        ReadingBar *vram;
        ReadingBar *clock;
    };

    std::array<QWidget *, static_cast<std::size_t>(OverviewPanel::Count)> panels_;
    QGridLayout *panelsLayout_;
    QGridLayout *modeLayout_;
    int panelColumns_ = 2;
    QBoxLayout *resourceMeters_;
    QBoxLayout *powerBody_;
    Gauge *cpu_;
    Gauge *ram_;
    ReadingBar *cpuClock_;
    ReadingBar *ramCapacity_;
    ReadingBar *swap_;
    std::array<Gauge *, 3> fans_;
    std::array<std::optional<double>, 3> fanScales_{};
    QGridLayout *graphicsDevices_;
    QLabel *graphicsEmpty_;
    std::vector<GpuView> gpus_;
    QLabel *cpuTemperature_;
    QLabel *battery_;
    QLabel *batteryDetail_;
    QLabel *profile_;
    std::array<QPushButton *, 2> conservationActions_{};
    QPushButton *fansShortcut_;
    QPushButton *powerShortcut_;
    QLabel *conservationResult_;
};

void applyConsoleTheme(QWidget &window, const QString &choice = {});
