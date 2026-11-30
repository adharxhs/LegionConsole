#include "battery_page.h"

#include <QFormLayout>
#include <QLabel>

namespace {

QString numeric(std::optional<double> value, const QString &unit)
{
    return value ? QString::number(*value, 'g', 4) + unit : QObject::tr("Unavailable");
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
    auto *layout = new QFormLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setVerticalSpacing(12);
    const std::array names{tr("External power"), tr("Charging state"), tr("Charge level"),
                           tr("Battery power"), tr("Battery temperature"), tr("Battery health"),
                           tr("Energy remaining"), tr("Full charge energy"), tr("Cycle count")};
    for (std::size_t i = 0; i < values_.size(); ++i) {
        auto *value = new QLabel(tr("Waiting for data"));
        value->setTextFormat(Qt::PlainText);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        value->setAccessibleName(names[i]);
        values_[i] = value;
        layout->addRow(names[i], value);
    }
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
        numeric(snapshot[legion::BatteryTemperature], " °C"),
        numeric(battery.healthPercent, "%"),
        numeric(battery.energyWh, " Wh"),
        numeric(battery.fullEnergyWh, " Wh"),
        battery.cycles ? QString::number(*battery.cycles) : tr("Unavailable")
    };
    for (std::size_t i = 0; i < values_.size(); ++i)
        values_[i]->setText(readings[i]);
}
