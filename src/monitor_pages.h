#pragma once

#include "live_graph.h"
#include "storage_health.h"

#include <QFutureWatcher>

#include <QScrollArea>

class QComboBox;
class QGridLayout;
class QLabel;
class QTableWidget;
class QToolButton;
class QPushButton;
class QVBoxLayout;
class ReadingBar;

QString monitorKey(const char *category, const std::string &device, const char *metric);
QString processKey(legion::ProcessId id);
void recordProcessHistory(LiveHistory &history, qint64 time, const legion::SystemSample &system);
LiveHistory::Readings recordMonitorHistory(LiveHistory &history, qint64 time, const legion::Snapshot &snapshot,
                          const legion::Indicators &indicators, const legion::SystemSample &system);

class MonitorPage : public QScrollArea {
public:
    explicit MonitorPage(QWidget *parent = nullptr);

protected:
    QVBoxLayout *body_;
};

class CpuPage final : public MonitorPage {
public:
    explicit CpuPage(const LiveHistory &history);
    void updateReadings(const legion::Snapshot &snapshot, const legion::Indicators &indicators,
                        const legion::SystemSample &system);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void placeCpus(int columns);
    LiveGraph *total_;
    LiveGraph *detail_;
    QWidget *detailPanel_;
    QLabel *summary_;
    QLabel *selection_;
    QGridLayout *cores_ = nullptr;
    QGridLayout *cpuPanels_ = nullptr;
    QWidget *coresPanel_ = nullptr;
    std::map<unsigned, QToolButton *> buttons_;
    std::optional<unsigned> selected_;
    int columns_ = 3;
};

class MemoryPage final : public MonitorPage {
public:
    explicit MemoryPage(const LiveHistory &history);
    void updateReadings(const legion::Indicators &indicators, const legion::SystemSample &system);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    QGridLayout *historyLayout_ = nullptr;
    bool wideHistory_ = false;
    LiveGraph *ram_;
    LiveGraph *swap_;
    ReadingBar *ramCapacity_;
    ReadingBar *swapCapacity_;
    QLabel *ramFacts_;
    QLabel *swapFacts_;
};

class GraphicsPage final : public MonitorPage {
public:
    explicit GraphicsPage(const LiveHistory &history);
    void updateReadings(const legion::Indicators &indicators);

private:
    struct Card {
        QWidget *widget;
        QLabel *title;
        QLabel *state;
        std::array<QLabel *, 4> details;
        ReadingBar *vram;
        LiveGraph *load;
    };
    const LiveHistory &history_;
    QLabel *empty_;
    std::map<std::string, Card> cards_;
};

class NetworkMonitorPage final : public MonitorPage {
public:
    explicit NetworkMonitorPage(const LiveHistory &history, bool simulated);
    void updateReadings(const legion::SystemSample &system);

private:
    void showInterface();
    QComboBox *interfaces_;
    QLabel *details_;
    LiveGraph *traffic_;
    std::vector<legion::NetworkSample> networks_;
};

class StoragePage final : public MonitorPage {
public:
    explicit StoragePage(const LiveHistory &history, bool simulated = false);
    void updateReadings(const legion::SystemSample &system);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void arrangeDriveGraphs(bool wide);
    QGridLayout *driveGraphs_ = nullptr;
    bool wideGraphs_ = false;
    void showDrive();
    void checkDriveHealth();
    void showDriveHealth(const legion::DriveHealth &health);
    bool simulated_;
    QString selectedHealthDrive_;
    QString requestedHealthDrive_;
    QFutureWatcher<legion::DriveHealth> healthWatcher_;
    QPushButton *checkHealth_;
    QWidget *healthPanel_;
    QWidget *healthMetrics_;
    QLabel *healthStatus_;
    QLabel *healthTimestamp_;
    std::array<QLabel *, 8> healthValues_;
    QComboBox *drives_;
    QLabel *details_;
    LiveGraph *traffic_;
    LiveGraph *operations_;
    LiveGraph *active_;
    LiveGraph *aggregate_;
    QWidget *aggregatePanel_;
    QTableWidget *volumes_;
    std::vector<legion::DriveSample> devices_;
};
