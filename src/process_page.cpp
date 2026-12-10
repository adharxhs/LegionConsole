#include "process_page.h"

#include <QCheckBox>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <unistd.h>

namespace {
constexpr double MiB = 1024.0 * 1024;
enum Column { Name, Pid, User, Cpu, Ram, Disk, Gpu, ColumnCount };

class ProcessItem final : public QTreeWidgetItem {
public:
    explicit ProcessItem(legion::ProcessId identity) : id(identity) {}
    legion::ProcessId id;
    bool matches = true;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const auto column = treeWidget()->sortColumn();
        if (column == Name || column == User)
            return text(column).localeAwareCompare(other.text(column)) < 0;
        const auto left = data(column, Qt::UserRole);
        const auto right = other.data(column, Qt::UserRole);
        if (left.isValid() != right.isValid())
            return treeWidget()->header()->sortIndicatorOrder() == Qt::AscendingOrder ? left.isValid() : right.isValid();
        return left.toDouble() < right.toDouble();
    }
};

class ProcessTree final : public QTreeWidget {
protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        pressedSelection_ = QPersistentModelIndex{};
        const auto at = event->position().toPoint();
        const auto index = indexAt(at);
        const auto selected = selectedItems();
        if (event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier &&
            index.isValid() && visualRect(index).contains(at) && selected.size() == 1 &&
            index.siblingAtColumn(0) == indexFromItem(selected.front(), 0))
            pressedSelection_ = index.siblingAtColumn(0);
        QTreeWidget::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        const auto at = event->position().toPoint();
        const auto index = indexAt(at);
        const bool toggle = event->button() == Qt::LeftButton && pressedSelection_.isValid()
            && index.siblingAtColumn(0) == pressedSelection_ && visualRect(index).contains(at);
        pressedSelection_ = QPersistentModelIndex{};
        QTreeWidget::mouseReleaseEvent(event);
        if (toggle)
            clearSelection();
    }

private:
    QPersistentModelIndex pressedSelection_;
};

void showValue(QTreeWidgetItem &item, int column, legion::Value value, const QString &unit)
{
    item.setData(column, Qt::UserRole, value ? QVariant{*value} : QVariant{});
    item.setText(column, value ? displayMetric(value, unit) : QStringLiteral("—"));
    item.setToolTip(column, displayMetric(value, unit));
}

void filterBranch(QTreeWidgetItem &item, const QString &query)
{
    auto &row = static_cast<ProcessItem &>(item);
    row.matches = query.isEmpty() || item.text(Name).contains(query, Qt::CaseInsensitive)
        || item.text(Pid).contains(query) || item.text(User).contains(query, Qt::CaseInsensitive);
    bool visible = row.matches;
    for (int i = 0; i < item.childCount(); ++i) {
        filterBranch(*item.child(i), query);
        visible |= !item.child(i)->isHidden();
    }
    item.setHidden(!visible);
    if (!query.isEmpty() && visible && item.childCount())
        item.setExpanded(true);
}
}

ProcessPage::ProcessPage(const LiveHistory &history, bool simulated) : simulated_(simulated)
{
    auto *toolbar = new QHBoxLayout;
    search_ = new QLineEdit;
    search_->setPlaceholderText(tr("Search name, PID, or user"));
    search_->setClearButtonEnabled(true);
    search_->setAccessibleName(tr("Search processes"));
    hierarchy_ = new QCheckBox(tr("Process tree"));
    toolbar->addWidget(search_, 1);
    toolbar->addWidget(hierarchy_);
    body_->insertLayout(0, toolbar);

    count_ = new QLabel(tr("Waiting for process data"));
    count_->setObjectName("secondary");
    count_->setWordWrap(true);
    body_->insertWidget(1, count_);
    table_ = new ProcessTree;
    table_->setAccessibleName(tr("Processes"));
    table_->setColumnCount(ColumnCount);
    table_->setHeaderLabels({tr("Name"), tr("PID"), tr("User"), tr("CPU"), tr("RAM"), tr("Disk I/O"), tr("GPU")});
    table_->headerItem()->setToolTip(Cpu, tr("100% represents one fully occupied logical CPU"));
    table_->headerItem()->setToolTip(Disk, tr("Combined read and write throughput"));
    table_->headerItem()->setToolTip(Gpu, tr("Peak reported DRM engine or NVIDIA compute utilization"));
    table_->setRootIsDecorated(false);
    table_->setUniformRowHeights(true);
    table_->setAlternatingRowColors(true);
    table_->setSortingEnabled(true);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table_->setMinimumHeight(280);
    table_->header()->setSectionResizeMode(QHeaderView::Interactive);
    table_->header()->setStretchLastSection(false);
    const std::array widths{190, 70, 94, 80, 104, 112, 74};
    for (int i = 0; i < ColumnCount; ++i)
        table_->setColumnWidth(i, widths[i]);
    table_->sortItems(Cpu, Qt::DescendingOrder);
    body_->insertWidget(2, table_, 1);

    auto *actions = new QHBoxLayout;
    terminate_ = new QPushButton(tr("End process"));
    force_ = new QPushButton(tr("Force stop…"));
    terminate_->setToolTip(tr("Send SIGTERM to request that the selected process exit"));
    force_->setToolTip(tr("Send SIGKILL after confirmation"));
    actions->addWidget(terminate_);
    actions->addWidget(force_);
    actions->addStretch();
    body_->insertLayout(3, actions);
    outcome_ = new QLabel;
    outcome_->setWordWrap(true);
    outcome_->setTextFormat(Qt::PlainText);
    outcome_->hide();
    body_->insertWidget(4, outcome_);
    selectionLabel_ = new QLabel(tr("Select a process to see its recent usage"));
    selectionLabel_->setTextFormat(Qt::PlainText);
    selectionLabel_->setWordWrap(true);
    selectionLabel_->setObjectName("panelTitle");
    body_->insertWidget(5, selectionLabel_);
    plots_ = new QFrame;
    auto *plots = plots_;
    plots->setObjectName("panel");
    auto *layout = new QGridLayout(plots);
    layout->setContentsMargins(14, 12, 14, 12);
    cpu_ = new LiveGraph(history, tr("Process CPU"), {{tr("CPU"), "%"}}, 100);
    ram_ = new LiveGraph(history, tr("Resident memory"), {{tr("RAM"), "MiB"}});
    layout->addWidget(cpu_, 0, 0);
    layout->addWidget(ram_, 1, 0);
    layout->setRowStretch(0, 1);
    layout->setRowStretch(1, 1);
    body_->insertWidget(6, plots, 1);

    connect(search_, &QLineEdit::textChanged, this, [this] {
        filterRows();
        showSelection();
    });
    connect(hierarchy_, &QCheckBox::toggled, this, [this] { refreshRows(true); });
    connect(table_, &QTreeWidget::itemSelectionChanged, this, [this] {
        const auto selected = table_->selectedItems();
        selection_ = selected.empty() ? std::nullopt
                                      : std::optional{static_cast<ProcessItem *>(selected.front())->id};
        outcome_->hide();
        showSelection();
    });
    connect(terminate_, &QPushButton::clicked, this, [this] { signalSelected(legion::ProcessSignal::Terminate); });
    connect(force_, &QPushButton::clicked, this, [this] { signalSelected(legion::ProcessSignal::Force); });
    showSelection();
}

void ProcessPage::updateReadings(const legion::SystemSample &sample)
{
    processes_ = sample.processes;
    available_ = sample.processesAvailable;
    if (simulated_)
        std::erase_if(processes_, [this](const auto &row) { return simulatedStopped_.contains(row.id); });
    updatePending_ = true;
    if (isVisible())
        refreshRows();
}

void ProcessPage::showEvent(QShowEvent *event)
{
    MonitorPage::showEvent(event);
    if (updatePending_)
        refreshRows();
}

void ProcessPage::refreshRows(bool rebuild)
{
    updatePending_ = false;
    const QSignalBlocker block(table_);
    const auto scroll = table_->verticalScrollBar()->value();
    const auto horizontal = table_->horizontalScrollBar()->value();
    const bool tree = hierarchy_->isChecked();
    const auto sortingColumn = table_->sortColumn();
    const auto sortingOrder = table_->header()->sortIndicatorOrder();
    table_->setUpdatesEnabled(false);
    table_->setSortingEnabled(false);
    table_->setRootIsDecorated(tree);

    std::map<int, legion::ProcessId> ids;
    for (const auto &process : processes_)
        ids.emplace(process.id.pid, process.id);
    const auto parentId = [&](const legion::ProcessSample &process) -> std::optional<legion::ProcessId> {
        const auto it = ids.find(process.parent);
        // A newer incarnation of the same PID is not the parent of the old child.
        if (tree && it != ids.end() && it->second != process.id && it->second.startTicks <= process.id.startTicks)
            return it->second;
        return {};
    };
    rebuild |= rows_.size() != processes_.size();
    for (const auto &process : processes_) {
        if (rebuild)
            break;
        const auto row = rows_.find(process.id);
        if (row == rows_.end()) {
            rebuild = true;
        } else {
            const auto *parent = static_cast<ProcessItem *>(row->second->parent());
            rebuild = parentId(process) != (parent ? std::optional{parent->id} : std::nullopt);
        }
    }

    if (rebuild) {
        std::set<legion::ProcessId> collapsed;
        for (const auto &[id, row] : rows_)
            if (row->childCount() && !row->isExpanded())
                collapsed.insert(id);
        table_->clear();
        rows_.clear();
        for (const auto &process : processes_) {
            auto *row = new ProcessItem(process.id);
            rows_.emplace(process.id, row);
            table_->addTopLevelItem(row);
        }
        for (const auto &process : processes_) {
            if (const auto parent = parentId(process)) {
                auto *child = rows_.at(process.id);
                auto *ancestor = rows_.at(*parent);
                // A partial sample during reparenting can contain a cycle.
                for (auto *cursor = ancestor; cursor; cursor = cursor->parent()) {
                    if (cursor == child) {
                        ancestor = nullptr;
                        break;
                    }
                }
                if (ancestor) {
                    table_->takeTopLevelItem(table_->indexOfTopLevelItem(child));
                    ancestor->addChild(child);
                }
            }
        }
        if (tree)
            for (const auto &[id, row] : rows_)
                row->setExpanded(!collapsed.contains(id));
    }
    for (const auto &process : processes_) {
        auto &row = *rows_.at(process.id);
        row.setText(Name, QString::fromStdString(process.name).simplified());
        row.setText(Pid, QString::number(process.id.pid));
        row.setData(Pid, Qt::UserRole, process.id.pid);
        row.setText(User, process.user.empty() ? QStringLiteral("—") : QString::fromStdString(process.user));
        showValue(row, Cpu, process.cpuPercent, "%");
        showValue(row, Ram, process.memoryBytes ? legion::Value{*process.memoryBytes / MiB} : legion::Value{}, "MiB");
        showValue(row, Disk, process.diskBytes ? legion::Value{*process.diskBytes / 1024} : legion::Value{}, "KiB/s");
        showValue(row, Gpu, process.gpuPercent, "%");
    }
    table_->setSortingEnabled(true);
    if (table_->sortColumn() != sortingColumn || table_->header()->sortIndicatorOrder() != sortingOrder)
        table_->sortItems(sortingColumn, sortingOrder);
    filterRows();
    if (selection_) {
        const auto row = rows_.find(*selection_);
        if (row == rows_.end()) {
            selection_.reset();
            if (!outcome_->isVisible()) {
                outcome_->setText(tr("The selected process has exited."));
                outcome_->show();
            }
        } else if (!row->second->isHidden() && table_->currentItem() != row->second) {
            table_->setCurrentItem(row->second);
        }
    }
    table_->verticalScrollBar()->setValue(scroll);
    table_->horizontalScrollBar()->setValue(horizontal);
    table_->setUpdatesEnabled(true);
    showSelection();
    cpu_->refresh();
    ram_->refresh();
}

void ProcessPage::filterRows()
{
    const auto query = search_->text().trimmed();
    for (int i = 0; i < table_->topLevelItemCount(); ++i)
        filterBranch(*table_->topLevelItem(i), query);
    const auto matches = std::ranges::count_if(rows_, [](const auto &entry) {
        return static_cast<ProcessItem *>(entry.second)->matches;
    });
    count_->setText(!available_ ? tr("Process data unavailable")
        : tr("%1 of %2 processes  ·  CPU is per logical CPU").arg(matches).arg(rows_.size()));
}

void ProcessPage::showSelection()
{
    const auto found = selection_ ? rows_.find(*selection_) : rows_.end();
    const bool visible = found != rows_.end() && !found->second->isHidden();
    const bool actionable = visible && selection_->pid > 1 && selection_->pid != getpid();
    plots_->setVisible(visible);
    terminate_->setEnabled(actionable);
    force_->setEnabled(actionable);
    selectionLabel_->setText(visible ? tr("%1  ·  PID %2").arg(found->second->text(Name)).arg(selection_->pid)
                                    : tr("Select a process to see its recent usage"));
    const auto key = visible ? processKey(*selection_) : QString();
    cpu_->setKeys(visible ? QStringList{key + "/cpu"} : QStringList{});
    ram_->setKeys(visible ? QStringList{key + "/ram"} : QStringList{});
}

void ProcessPage::signalSelected(legion::ProcessSignal action)
{
    if (!selection_ || !terminate_->isEnabled())
        return;
    const auto target = *selection_;
    const auto name = rows_.at(target)->text(Name);
    if (action == legion::ProcessSignal::Force) {
        QMessageBox confirm(QMessageBox::Warning, tr("Force stop process"),
            tr("Force stop %1 (PID %2)? Unsaved work in this process may be lost.").arg(name).arg(target.pid),
            QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.button(QMessageBox::Yes)->setText(tr("Force stop"));
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() != QMessageBox::Yes)
            return;
    }

    using enum legion::SignalResult;
    const auto result = simulated_ ? Sent : legion::signalProcess(target, action);
    switch (result) {
    case Sent:
        outcome_->setText(simulated_ ? tr("Stopped simulated process %1.").arg(target.pid)
            : tr("Sent %1 to PID %2. Waiting for the process list to confirm exit.")
                .arg(action == legion::ProcessSignal::Force ? "SIGKILL" : "SIGTERM").arg(target.pid));
        if (simulated_) {
            simulatedStopped_.insert(target);
            std::erase_if(processes_, [&](const auto &process) { return process.id == target; });
        }
        break;
    case Gone: outcome_->setText(tr("Process %1 has exited or changed identity.").arg(target.pid)); break;
    case Denied: outcome_->setText(tr("Linux denied permission to signal PID %1.").arg(target.pid)); break;
    case Unsupported: outcome_->setText(tr("This kernel does not provide PID-safe process signaling.")); break;
    case Failed: outcome_->setText(tr("Could not signal PID %1.").arg(target.pid)); break;
    }
    outcome_->show();
    if (simulated_)
        refreshRows();
}
