#pragma once

#include "monitor_pages.h"

#include <set>

class QCheckBox;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

class ProcessPage final : public MonitorPage {
public:
    ProcessPage(const LiveHistory &history, bool simulated);
    void updateReadings(const legion::SystemSample &sample);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void refreshRows(bool rebuild = false);
    void filterRows();
    void showSelection();
    void signalSelected(legion::ProcessSignal action);

    bool simulated_;
    bool available_ = false;
    bool updatePending_ = false;
    std::vector<legion::ProcessSample> processes_;
    std::map<legion::ProcessId, QTreeWidgetItem *> rows_;
    std::set<legion::ProcessId> simulatedStopped_;
    std::optional<legion::ProcessId> selection_;
    QLineEdit *search_;
    QCheckBox *hierarchy_;
    QLabel *count_;
    QLabel *outcome_;
    QTreeWidget *table_;
    QPushButton *terminate_;
    QPushButton *force_;
    QLabel *selectionLabel_;
    QWidget *plots_;
    LiveGraph *cpu_;
    LiveGraph *ram_;
};
