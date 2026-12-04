#pragma once

#include "indicators.h"

#include <QWidget>

class Gauge;
class LiveGraph;
class LiveHistory;
class QGridLayout;
class QBoxLayout;
class QLabel;
class QPushButton;
class QResizeEvent;
class QVBoxLayout;
class ReadingBar;

enum class ConsoleAppearance { System, Light, Dark };
enum class OverviewPanel : std::size_t { Processor, Thermals, Graphics, Power, Count };

class Dashboard final : public QWidget {
public:
    Dashboard(const QString &source, const LiveHistory &history, QWidget *parent = nullptr);
    void refreshGraphs();
    void updateReadings(const legion::Snapshot &snapshot, const legion::Indicators &indicators);
    void updatePower(const QString &profile, const QString &conservation);
    QPushButton *conservationButton() const;
    QPushButton *fansShortcut() const { return fansShortcut_; }
    QPushButton *powerShortcut() const { return powerShortcut_; }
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
        ReadingBar *vram;
        ReadingBar *clock;
    };

    std::array<QWidget *, static_cast<std::size_t>(OverviewPanel::Count)> panels_;
    QGridLayout *panelsLayout_;
    int panelColumns_ = 2;
    QBoxLayout *resourceGraphs_;
    QBoxLayout *powerBody_;
    LiveGraph *cpu_;
    LiveGraph *ram_;
    ReadingBar *cpuClock_;
    ReadingBar *swap_;
    std::array<Gauge *, 3> fans_;
    QGridLayout *graphicsDevices_;
    QLabel *graphicsEmpty_;
    std::vector<GpuView> gpus_;
    QLabel *cpuTemperature_;
    QLabel *gpuTemperature_;
    QLabel *battery_;
    QLabel *batteryDetail_;
    QLabel *profile_;
    QLabel *conservation_;
    QPushButton *conservationAction_;
    QPushButton *fansShortcut_;
    QPushButton *powerShortcut_;
    QLabel *conservationResult_;
};

void applyConsoleTheme(QWidget &window, ConsoleAppearance appearance);
