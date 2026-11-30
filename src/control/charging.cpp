#include "charging.h"

#include <QFile>
#include <QFileInfo>
#include <utility>

namespace legion {
namespace {

constexpr auto conservationPath = "/sys/bus/platform/drivers/ideapad_acpi/VPC2004:00/conservation_mode";
constexpr auto rapidPath = "/sys/module/legion_laptop/drivers/platform:legion/legion/rapidcharge";

QByteArray readAttribute(const QString &path)
{
    QFile attribute(path);
    if (!attribute.open(QIODevice::ReadOnly))
        return {};
    return attribute.read(128).trimmed();
}

std::optional<bool> readBool(const QString &path)
{
    const auto value = readAttribute(path);
    if (value == "0")
        return false;
    if (value == "1")
        return true;
    return std::nullopt;
}

}

Charging::Charging(QString root) : root_(std::move(root))
{
}

std::optional<bool> Charging::conservationMode() const
{
    return readBool(root_ + QLatin1String(conservationPath));
}

QString Charging::capability() const
{
    if (readAttribute(root_ + "/sys/class/dmi/id/product_name") != "83JC"
        || readAttribute(root_ + "/sys/class/dmi/id/bios_version") != "PQCN26WW")
        return QStringLiteral("unverified-device");
    if (!QFileInfo::exists(root_ + "/sys/module/legion_laptop") || !conservationMode().has_value())
        return QStringLiteral("control-unavailable");
    return QStringLiteral("available");
}

QString Charging::setConservationMode(bool enabled) const
{
    const auto support = capability();
    if (support != "available")
        return support;
    const auto before = conservationMode();
    if (!before)
        return QStringLiteral("control-unavailable");
    if (*before == enabled)
        return QStringLiteral("confirmed");

    if (enabled) {
        const auto rapid = readBool(root_ + QLatin1String(rapidPath));
        if (!rapid)
            return QStringLiteral("rapid-charge-unknown");
        if (*rapid)
            return QStringLiteral("rapid-charge-active");
    }

    QFile attribute(root_ + QLatin1String(conservationPath));
    if (!attribute.open(QIODevice::WriteOnly | QIODevice::ExistingOnly | QIODevice::Unbuffered))
        return QStringLiteral("write-rejected");
    const QByteArray value = enabled ? QByteArray("1\n") : QByteArray("0\n");
    const auto bytes = attribute.write(value);
    attribute.close();
    const auto after = conservationMode();
    if (bytes == value.size() && after == enabled)
        return QStringLiteral("confirmed");
    if (after == before)
        return QStringLiteral("write-rejected");
    return QStringLiteral("unknown-outcome");
}

}
