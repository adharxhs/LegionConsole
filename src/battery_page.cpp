#include "battery_page.h"
#include "ui_format.h"

#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace {

QString numeric(std::optional<double> value, const QString &unit)
{
    return value ? formatNumber(*value) + unit : QObject::tr("Unavailable");
}

QString numeric(legion::Reading value, const QString &unit)
{
    using enum legion::Status;
    if (value.status == Available)
        return numeric(value.value, unit);
    if (value.status == Stale)
        return QObject::tr("%1 (stale)").arg(numeric(value.value, unit));
    return value.status == Unsupported ? QObject::tr("Unsupported") : QObject::tr("Unavailable");
}

}

BatteryPage::BatteryPage(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(14);
    const std::array names{tr("External power"), tr("Charging state"), tr("Charge level"),
                           tr("Battery power"), tr("Battery temperature"), tr("Battery health"),
                           tr("Energy remaining"), tr("Full charge energy"), tr("Cycle count")};
    for (std::size_t i = 0; i < values_.size(); ++i) {
        auto *value = new QLabel(tr("Waiting for data"));
        value->setObjectName("reading");
        value->setTextFormat(Qt::PlainText);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        value->setAccessibleName(names[i]);
        values_[i] = value;
    }
    auto *cards = new QHBoxLayout;
    cards->setSpacing(14);
    const auto addSection = [&](const QString &title, std::size_t metric, std::size_t start, std::size_t end) {
        auto *card = new QFrame;
        card->setObjectName("panel");
        auto *cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(16, 14, 16, 14);
        auto *heading = new QLabel(title);
        heading->setObjectName("panelTitle");
        cardLayout->addWidget(heading);
        auto *metricLabel = new QLabel(names[metric]);
        metricLabel->setObjectName("secondary");
        cardLayout->addWidget(metricLabel);
        values_[metric]->setObjectName("metricValue");
        cardLayout->addWidget(values_[metric]);
        auto *readings = new QFormLayout;
        readings->setSpacing(10);
        for (auto i = start; i < end; ++i) {
            if (i != metric)
                readings->addRow(names[i], values_[i]);
        }
        cardLayout->addLayout(readings);
        cardLayout->addStretch();
        cards->addWidget(card, 1);
    };
    addSection(tr("Charging"), 2, 0, 5);
    addSection(tr("Battery health and capacity"), 5, 5, values_.size());
    layout->addLayout(cards);
    layout->addStretch();
}

void BatteryPage::updateReadings(const legion::Snapshot &snapshot, const legion::BatteryIndicators &battery)
{
    const auto external = !battery.externalPower ? tr("Unavailable")
        : *battery.externalPower ? tr("Connected") : tr("Disconnected");
    const auto status = battery.status.empty() ? tr("Unavailable") : QString::fromStdString(battery.status);
    const std::array readings{
        external,
        status,
        numeric(snapshot[legion::Battery], "%"),
        numeric(snapshot[legion::BatteryPower], " W"),
        snapshot[legion::BatteryTemperature].status == legion::Status::Unsupported
            ? tr("Sensor not exposed") : numeric(snapshot[legion::BatteryTemperature], " °C"),
        numeric(battery.healthPercent, "%"),
        numeric(battery.energyWh, " Wh"),
        numeric(battery.fullEnergyWh, " Wh"),
        battery.cycles ? QString::number(*battery.cycles) : tr("Unavailable")
    };
    for (std::size_t i = 0; i < values_.size(); ++i)
        values_[i]->setText(readings[i]);
}
