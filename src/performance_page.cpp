#include "performance_page.h"

#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QTableWidget *makeTable(const QStringList &columns)
{
    auto *table = new QTableWidget(0, columns.size());
    table->setHorizontalHeaderLabels(columns);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
    return table;
}

void updateRow(QTableWidget &table, int row, const QStringList &values)
{
    for (int column = 0; column < values.size(); ++column) {
        auto *item = table.item(row, column);
        if (!item) {
            item = new QTableWidgetItem;
            table.setItem(row, column, item);
        }
        if (item->text() != values[column])
            item->setText(values[column]);
    }
}

QString display(const std::string &value)
{
    return value.empty() ? QObject::tr("Unavailable") : QString::fromStdString(value);
}

QString display(std::optional<double> mhz)
{
    return mhz ? QString::number(*mhz, 'f', 0) : QObject::tr("Unavailable");
}

}

PerformancePage::PerformancePage(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(10);
    layout->addWidget(new QLabel(tr("Platform profiles")));
    profiles_ = makeTable({tr("Driver"), tr("Active profile"), tr("Available profiles")});
    profiles_->setAccessibleName(tr("Platform profiles"));
    profiles_->setMaximumHeight(150);
    layout->addWidget(profiles_, 1);
    layout->addWidget(new QLabel(tr("CPU frequency policies")));
    boost_ = new QLabel;
    layout->addWidget(boost_);
    policies_ = makeTable({tr("Policy"), tr("CPUs"), tr("Driver"), tr("Governor"), tr("Energy preference"),
                           tr("Current (MHz)"), tr("Minimum (MHz)"), tr("Maximum (MHz)")});
    policies_->setAccessibleName(tr("CPU frequency policies"));
    layout->addWidget(policies_, 3);
}

void PerformancePage::updateReadings(const legion::Indicators &indicators)
{
    boost_->setText(tr("CPU boost: %1").arg(!indicators.cpuBoost ? tr("Unavailable")
                                          : *indicators.cpuBoost ? tr("Enabled") : tr("Disabled")));

    if (indicators.profiles.empty()) {
        profiles_->setRowCount(1);
        updateRow(*profiles_, 0, {tr("Unavailable"), {}, {}});
    } else {
        profiles_->setRowCount(int(indicators.profiles.size()));
        for (std::size_t i = 0; i < indicators.profiles.size(); ++i) {
            const auto &profile = indicators.profiles[i];
            QStringList choices;
            for (const auto &choice : profile.choices)
                choices.append(display(choice));
            updateRow(*profiles_, int(i), {display(profile.driver), display(profile.active),
                                          choices.isEmpty() ? tr("Unavailable") : choices.join(", ")});
        }
    }

    if (indicators.cpuPolicies.empty()) {
        policies_->setRowCount(1);
        updateRow(*policies_, 0, {tr("Unavailable"), {}, {}, {}, {}, {}, {}, {}});
    } else {
        policies_->setRowCount(int(indicators.cpuPolicies.size()));
        for (std::size_t i = 0; i < indicators.cpuPolicies.size(); ++i) {
            const auto &policy = indicators.cpuPolicies[i];
            updateRow(*policies_, int(i), {display(policy.name), display(policy.cpus), display(policy.driver),
                display(policy.governor), display(policy.energyPreference), display(policy.clockMHz),
                display(policy.minimumMHz), display(policy.maximumMHz)});
        }
    }
}
