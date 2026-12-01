#include "performance_page.h"

#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace {

QString display(const std::string &value)
{
    return value.empty() ? QObject::tr("Unavailable") : QString::fromStdString(value);
}

QString frequency(std::optional<double> mhz)
{
    return mhz ? QObject::tr("%1 MHz").arg(QString::number(*mhz, 'f', 0)) : QObject::tr("Unavailable");
}

QVBoxLayout *addSection(QVBoxLayout &page, const QString &title)
{
    auto *panel = new QFrame;
    panel->setObjectName("panel");
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);
    auto *heading = new QLabel(title);
    heading->setObjectName("panelTitle");
    layout->addWidget(heading);
    page.addWidget(panel);
    return layout;
}

QLabel *details()
{
    auto *label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    return label;
}

}

PerformancePage::PerformancePage(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(14);

    auto *platform = addSection(*layout, tr("Platform power profiles"));
    profiles_ = details();
    profiles_->setAccessibleName(tr("Platform profiles"));
    platform->addWidget(profiles_);

    auto *cpu = addSection(*layout, tr("CPU frequency policies"));
    boost_ = new QLabel;
    cpu->addWidget(boost_);
    auto *picker = new QFormLayout;
    policies_ = new QComboBox;
    policies_->setAccessibleName(tr("CPU frequency policy"));
    picker->addRow(tr("Policy"), policies_);
    cpu->addLayout(picker);
    policyDetails_ = details();
    policyDetails_->setAccessibleName(tr("Selected CPU policy readings"));
    cpu->addWidget(policyDetails_);
    layout->addStretch();
    connect(policies_, &QComboBox::currentIndexChanged, this, &PerformancePage::showPolicy);
}

void PerformancePage::updateReadings(const legion::Indicators &indicators)
{
    if (!isVisible())
        return;
    boost_->setText(tr("CPU boost: %1").arg(!indicators.cpuBoost ? tr("Unavailable")
                                          : *indicators.cpuBoost ? tr("Enabled") : tr("Disabled")));

    QStringList profiles;
    for (const auto &profile : indicators.profiles) {
        QStringList choices;
        for (const auto &choice : profile.choices)
            choices.append(display(choice));
        profiles.append(tr("%1\nActive: %2\nAvailable: %3")
            .arg(display(profile.driver), display(profile.active),
                 choices.isEmpty() ? tr("Unavailable") : choices.join(", ")));
    }
    const auto profileText = profiles.isEmpty() ? tr("No platform profiles reported") : profiles.join("\n\n");
    if (profiles_->text() != profileText)
        profiles_->setText(profileText);

    QStringList names;
    for (const auto &policy : indicators.cpuPolicies)
        names.append(tr("%1 · CPUs %2").arg(display(policy.name), display(policy.cpus)));
    QStringList oldNames;
    for (int index = 0; index < policies_->count(); ++index)
        oldNames.append(policies_->itemText(index));
    if (oldNames != names) {
        const auto selected = policies_->currentText();
        const QSignalBlocker blocker(policies_);
        policies_->clear();
        policies_->addItems(names);
        policies_->setCurrentIndex(qMax(0, policies_->findText(selected)));
    }
    policies_->setEnabled(!names.isEmpty());
    currentPolicies_ = indicators.cpuPolicies;
    showPolicy(policies_->currentIndex());
}

void PerformancePage::showPolicy(int index)
{
    if (index < 0 || std::size_t(index) >= currentPolicies_.size()) {
        policyDetails_->setText(tr("No CPU frequency policies reported"));
        return;
    }
    const auto &policy = currentPolicies_[index];
    const auto text = tr("Current clock: %1\nRange: %2 – %3\nGovernor: %4\nEnergy preference: %5\nDriver: %6")
        .arg(frequency(policy.clockMHz), frequency(policy.minimumMHz), frequency(policy.maximumMHz),
             display(policy.governor), display(policy.energyPreference), display(policy.driver));
    if (policyDetails_->text() != text)
        policyDetails_->setText(text);
}
