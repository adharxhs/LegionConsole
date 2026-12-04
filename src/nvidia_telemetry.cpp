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

bool safeToQuery(const Indicators &indicators)
{
    return std::ranges::any_of(indicators.gpus, isNvidia) &&
           std::ranges::all_of(indicators.gpus, [](const auto &gpu) { return !isNvidia(gpu) || isActive(gpu); });
}

QString query(const QString &tool, const QStringList &arguments, int timeout)
{
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("LC_ALL", "C");
    process.setProcessEnvironment(environment);
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(tool, arguments);
    if (!process.waitForStarted(200) || !process.waitForFinished(timeout)) {
        process.kill();
        process.waitForFinished(150);
        return {};
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0
        ? QString::fromUtf8(process.readAllStandardOutput()) : QString();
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
    gpu.currentClockMHz = current;
    if (current && max && *max > 0)
        gpu.clockMHz = Capacity{*current, *max};
    if (const auto temperature = number(7))
        gpu.temperature = {Status::Available, *temperature};
    if (const auto draw = number(8))
        gpu.watts = {Status::Available, *draw};
    return true;
}

std::map<int, double> parseNvidiaProcessUsage(const QString &output)
{
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    std::map<int, double> usage;
    for (const auto &line : output.split('\n', Qt::SkipEmptyParts)) {
        const auto fields = line.trimmed().split(whitespace, Qt::SkipEmptyParts);
        if (fields.size() < 4 || fields.front().startsWith('#'))
            continue;
        bool deviceOk = false, pidOk = false, usageOk = false;
        fields[0].toUInt(&deviceOk);
        const int pid = fields[1].toInt(&pidOk);
        const double sm = fields[3].toDouble(&usageOk);
        if (deviceOk && pidOk && pid > 0 && usageOk && std::isfinite(sm) && sm >= 0 && sm <= 100) {
            auto [it, inserted] = usage.try_emplace(pid, sm);
            if (!inserted)
                it->second = std::max(it->second, sm);
        }
    }
    return usage;
}

void sampleActiveNvidia(Indicators &indicators, std::vector<ProcessSample> *processes)
{
    // The CLI can initialize the driver globally, even with a PCI selector.
    if (!safeToQuery(indicators))
        return;
    const auto tool = QStandardPaths::findExecutable(QStringLiteral("nvidia-smi"));
    if (tool.isEmpty())
        return;

    bool queried = false;
    for (auto &gpu : indicators.gpus) {
        if (!isNvidia(gpu))
            continue;
        if (!safeToQuery(indicators))
            return;
        const auto output = query(tool, {
            QStringLiteral("--id=%1").arg(QString::fromStdString(gpu.address)),
            QStringLiteral("--query-gpu=pci.bus_id,name,utilization.gpu,memory.used,memory.total,"
                           "clocks.current.graphics,clocks.max.graphics,temperature.gpu,power.draw"),
            QStringLiteral("--format=csv,noheader,nounits")
        }, 350);
        queried |= parseNvidiaSample(output, gpu);
    }
    if (!queried || !processes || !safeToQuery(indicators))
        return;

    const auto utilization = parseNvidiaProcessUsage(query(tool, {"pmon", "-s", "u", "-c", "1"}, 1100));
    for (auto &process : *processes) {
        const auto reading = utilization.find(process.id.pid);
        if (reading != utilization.end() && readProcessId(process.id.pid) == process.id)
            process.gpuPercent = std::max(process.gpuPercent.value_or(0), reading->second);
    }
}

}
