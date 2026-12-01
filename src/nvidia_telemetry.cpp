#include "nvidia_telemetry.h"

#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace legion {
namespace {

bool isNvidia(const GpuIndicators &gpu)
{
    return gpu.vendor == "0x10de";
}

bool isActive(const GpuIndicators &gpu)
{
    const QString address = QString::fromStdString(gpu.address);
    static const QRegularExpression pci(QStringLiteral(R"(^[\da-f]{4}:[\da-f]{2}:[\da-f]{2}\.[0-7]$)"));
    if (!pci.match(address).hasMatch())
        return false;
    QFile status(QStringLiteral("/sys/bus/pci/devices/%1/power/runtime_status").arg(address));
    return status.open(QIODevice::ReadOnly) && status.read(32).trimmed() == "active";
}

}

bool parseNvidiaSample(const QString &output, GpuIndicators &gpu)
{
    const auto line = output.trimmed();
    const auto fields = line.split(',');
    if (fields.size() != 9 || line.contains('\n'))
        return false;
    static const QRegularExpression pci(
        QStringLiteral(R"(^(?:0000)?([0-9a-f]{4}:[0-9a-f]{2}:[0-9a-f]{2}\.[0-7])$)"));
    const auto match = pci.match(fields[0].trimmed().toLower());
    if (!match.hasMatch() || match.captured(1).toStdString() != gpu.address)
        return false;

    const auto number = [&](int column) -> std::optional<double> {
        bool ok = false;
        const double value = fields[column].trimmed().toDouble(&ok);
        if (ok && std::isfinite(value) && value >= 0)
            return value;
        return std::nullopt;
    };
    if (!fields[1].trimmed().isEmpty() && fields[1].trimmed() != "[N/A]")
        gpu.name = fields[1].trimmed().toStdString();
    if (const auto usage = number(2); usage && *usage <= 100)
        gpu.usage = {Status::Available, *usage};
    const auto used = number(3);
    const auto total = number(4);
    if (used && total && *total > 0 && *used <= *total)
        gpu.vram = Capacity{*used / 1024, *total / 1024};
    const auto current = number(5);
    const auto max = number(6);
    if (current && max && *max > 0)
        gpu.clockMHz = Capacity{*current, *max};
    if (const auto temperature = number(7))
        gpu.temperature = {Status::Available, *temperature};
    if (const auto draw = number(8))
        gpu.watts = {Status::Available, *draw};
    return true;
}

void sampleActiveNvidia(Indicators &indicators)
{
    if (std::ranges::none_of(indicators.gpus, isNvidia))
        return;

    // The CLI can initialize the NVIDIA driver globally, even with a PCI selector.
    // Query only when every discovered NVIDIA GPU is already active.
    if (std::ranges::any_of(indicators.gpus, [](const auto &gpu) { return isNvidia(gpu) && !isActive(gpu); }))
        return;

    const auto tool = QStandardPaths::findExecutable(QStringLiteral("nvidia-smi"));
    if (tool.isEmpty())
        return;

    for (auto &gpu : indicators.gpus) {
        if (!isNvidia(gpu))
            continue;
        if (std::ranges::any_of(indicators.gpus, [](const auto &device) { return isNvidia(device) && !isActive(device); }))
            break;
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("LC_ALL", "C");
        process.setProcessEnvironment(environment);
        process.setStandardErrorFile(QProcess::nullDevice());
        process.start(tool, {
            QStringLiteral("--id=%1").arg(QString::fromStdString(gpu.address)),
            QStringLiteral("--query-gpu=pci.bus_id,name,utilization.gpu,memory.used,memory.total,"
                           "clocks.current.graphics,clocks.max.graphics,temperature.gpu,power.draw"),
            QStringLiteral("--format=csv,noheader,nounits")
        });
        if (!process.waitForStarted(200) || !process.waitForFinished(350)) {
            process.kill();
            process.waitForFinished(150);
            continue;
        }
        if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0)
            parseNvidiaSample(QString::fromUtf8(process.readAllStandardOutput()), gpu);
    }
}

}
