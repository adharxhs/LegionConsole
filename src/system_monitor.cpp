#include "system_monitor.h"
#include "indicators.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <csignal>
#include <ctime>
#include <cerrno>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include <linux/wireless.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace legion {
namespace {

namespace fs = std::filesystem;
constexpr double maxSampleInterval = 10;

template<typename T>
std::optional<T> number(std::string_view text)
{
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        return {};
    return value;
}

template<typename T>
std::optional<T> readNumber(const fs::path &path)
{
    std::ifstream file(path);
    T value{};
    return file >> value ? std::optional{value} : std::nullopt;
}

std::string readLine(const fs::path &path)
{
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    const auto first = line.find_first_not_of(" \t\r");
    return first == std::string::npos ? std::string{} : line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
}

std::optional<unsigned> effectiveUid(const fs::path &directory)
{
    std::ifstream file(directory / "status");
    for (std::string line; std::getline(file, line);) {
        if (!line.starts_with("Uid:"))
            continue;
        std::istringstream fields(line.substr(4));
        unsigned real, effective;
        if (fields >> real >> effective)
            return effective;
        break;
    }
    return {};
}

std::optional<ProcessStat> readStat(const fs::path &directory)
{
    // comm can contain a newline as well as parentheses.
    std::ifstream file(directory / "stat");
    return parseProcessStat(std::string(std::istreambuf_iterator<char>(file), {}));
}

template<typename Callback>
bool visit(const fs::path &path, Callback callback)
{
    std::error_code error;
    fs::directory_iterator entry(path, error);
    if (error)
        return false;
    for (; !error && entry != fs::directory_iterator(); entry.increment(error))
        callback(*entry);
    return !error;
}

std::string decodeMountField(const std::string &field)
{
    std::string decoded;
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '\\' && i + 3 < field.size() &&
            field.find_first_not_of("01234567", i + 1) >= i + 4) {
            decoded += static_cast<char>((field[i + 1] - '0') * 64 +
                                         (field[i + 2] - '0') * 8 + field[i + 3] - '0');
            i += 3;
        } else {
            decoded += field[i];
        }
    }
    return decoded;
}

std::vector<VolumeSample> volumes(const fs::path &root)
{
    std::vector<VolumeSample> result;
    std::ifstream file(root / "proc/self/mountinfo");
    std::set<std::string> paths;
    for (std::string line; std::getline(file, line);) {
        std::istringstream fields(line);
        std::string ignored, path, type, source;
        if (!(fields >> ignored >> ignored >> ignored >> ignored >> path))
            continue;
        while (fields >> ignored && ignored != "-") {}
        if (!(fields >> type >> source) || !source.starts_with("/dev/"))
            continue; // Limit statvfs calls to local block-backed mounts.
        path = decodeMountField(path);
        if (!paths.insert(path).second)
            continue;
        VolumeSample volume{path, decodeMountField(source), {}, {}, {}};
        struct statvfs space {};
        if (statvfs((root / fs::path(path).relative_path()).c_str(), &space) == 0 && space.f_blocks) {
            volume.total = double(space.f_blocks) * space.f_frsize;
            volume.used = double(space.f_blocks - space.f_bfree) * space.f_frsize;
            volume.available = double(space.f_bavail) * space.f_frsize;
        }
        result.push_back(std::move(volume));
    }
    return result;
}

SignalResult signalError(int code)
{
    if (code == ESRCH || code == ENOENT)
        return SignalResult::Gone;
    if (code == EACCES || code == EPERM)
        return SignalResult::Denied;
    return code == ENOSYS ? SignalResult::Unsupported : SignalResult::Failed;
}

}

Value counterRate(Counter previous, Counter current, double seconds)
{
    if (!previous || !current || *current < *previous || !std::isfinite(seconds) ||
        seconds <= 0 || seconds > maxSampleInterval)
        return {};
    return double(*current - *previous) / seconds;
}

std::optional<ProcessStat> parseProcessStat(std::string_view line)
{
    const auto open = line.find(" (");
    const auto close = line.rfind(") ");
    if (open == line.npos || close == line.npos || open + 2 > close)
        return {};
    const auto pid = number<int>(line.substr(0, open));
    std::istringstream fields{std::string(line.substr(close + 2))};
    std::array<std::string, 22> field;
    for (auto &part : field)
        if (!(fields >> part))
            return {};
    const auto parent = number<int>(field[1]);
    const auto user = number<std::uint64_t>(field[11]);
    const auto kernel = number<std::uint64_t>(field[12]);
    const auto start = number<std::uint64_t>(field[19]);
    const auto pages = number<std::int64_t>(field[21]);
    if (!pid || *pid <= 0 || !parent || !user || !kernel || !start || !pages)
        return {};
    return ProcessStat{{*pid, *start}, *parent, std::string(line.substr(open + 2, close - open - 2)),
                       *user + *kernel, *pages};
}

std::optional<ProcessId> readProcessId(int pid)
{
    const auto process = readStat(fs::path("/proc") / std::to_string(pid));
    return process ? std::optional{process->id} : std::nullopt;
}

SignalResult signalProcess(ProcessId id, ProcessSignal action)
{
    if (id.pid <= 1 || id.pid == getpid())
        return SignalResult::Denied;
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    const int handle = static_cast<int>(syscall(SYS_pidfd_open, id.pid, 0));
    if (handle < 0)
        return signalError(errno);
    // The fd pins the signal target even if the PID is reused after this check.
    auto result = SignalResult::Gone;
    if (readProcessId(id.pid) == id) {
        const int signal = action == ProcessSignal::Force ? SIGKILL : SIGTERM;
        result = syscall(SYS_pidfd_send_signal, handle, signal, nullptr, 0) == 0
            ? SignalResult::Sent : signalError(errno);
    }
    close(handle);
    return result;
#else
    return SignalResult::Unsupported;
#endif
}

SystemMonitor::SystemMonitor(fs::path root)
    : root_(std::move(root)), bootId_(readLine(root_ / "proc/sys/kernel/random/boot_id"))
{
}

SystemSample SystemMonitor::sample(ProcessSampling processes)
{
    struct timespec time {};
    clock_gettime(CLOCK_BOOTTIME, &time);
    const double now = double(time.tv_sec) + time.tv_nsec / 1e9;
    const double elapsed = now - std::exchange(lastSeconds_, now);
    const bool collectProcesses = processes == ProcessSampling::Active;
    if (processes == ProcessSampling::Paused) {
        previousProcesses_.clear();
        lastProcessSeconds_ = 0;
    }
    const double processElapsed = collectProcesses ? now - std::exchange(lastProcessSeconds_, now) : 0;
    std::map<std::string, Counters> counters, processCounters;
    const auto rates = [&](std::string key, const Counters &values) {
        std::array<Value, 5> result{};
        const bool process = key.starts_with("pid/");
        const auto &previous = process ? previousProcesses_ : previous_;
        if (const auto it = previous.find(key); it != previous.end())
            for (std::size_t i = 0; i < values.size(); ++i)
                result[i] = counterRate(it->second[i], values[i], process ? processElapsed : elapsed);
        (process ? processCounters : counters).emplace(std::move(key), values);
        return result;
    };

    SystemSample sample;
    std::ifstream mem(root_ / "proc/meminfo");
    std::map<std::string, double> memory;
    for (std::string line; std::getline(mem, line);) {
        std::istringstream fields(line);
        std::string label;
        double kib;
        if (fields >> label >> kib)
            memory[label] = kib * 1024;
    }
    if (memory.contains("MemAvailable:"))
        sample.availableMemory = memory.at("MemAvailable:");
    if (memory.contains("Cached:"))
        sample.cachedMemory = std::max(0.0, memory["Cached:"] + memory["SReclaimable:"] - memory["Shmem:"]);

    std::ifstream cpuinfo(root_ / "proc/cpuinfo");
    std::optional<unsigned> cpu;
    for (std::string line; std::getline(cpuinfo, line);) {
        std::istringstream fields(line);
        std::string name;
        if (!std::getline(fields, name, ':'))
            continue;
        name.erase(name.find_last_not_of(" \t") + 1);
        if (name == "processor") {
            unsigned index;
            cpu = fields >> index ? std::optional{index} : std::nullopt;
        } else if (name == "cpu MHz" && cpu) {
            double mhz;
            if (fields >> mhz)
                sample.coreClockMHz[*cpu] = mhz;
        }
    }

    visit(root_ / "sys/devices/system/cpu", [&](const auto &entry) {
        const auto name = entry.path().filename().string();
        if (!name.starts_with("cpu"))
            return;
        const auto id = number<unsigned>(std::string_view(name).substr(3));
        if (!id || sample.coreClockMHz.contains(*id))
            return;
        if (const auto khz = readNumber<unsigned>(entry.path() / "cpufreq/scaling_cur_freq"))
            sample.coreClockMHz[*id] = *khz / 1000.0;
    });

    if (collectProcesses) {
        std::set<std::string> activeDrmNodes;
        visit(root_ / "sys/class/drm", [&](const auto &entry) {
            const auto node = entry.path().filename().string();
            if (node.find('-') != std::string::npos || !(node.starts_with("card") || node.starts_with("renderD")))
                return;
            const auto device = entry.path() / "device";
            const auto runtime = readLine(device / "power/runtime_status");
            const auto vendor = readLine(device / "vendor");
            if (runtime == "active" || (runtime == "unsupported" && vendor != "0x10de"))
                activeDrmNodes.insert("/dev/dri/" + node);
        });
        const auto clockTicks = sysconf(_SC_CLK_TCK);
        const auto pageBytes = sysconf(_SC_PAGESIZE);
        sample.processesAvailable = visit(root_ / "proc", [&](const auto &entry) {
            if (!number<int>(entry.path().filename().string()))
                return;
            const auto process = readStat(entry.path());
            if (!process)
                return;
            const auto &id = process->id;
            const auto key = "pid/" + std::to_string(id.pid) + "/" + std::to_string(id.startTicks);
            ProcessSample row{id, process->parent, process->name, {}, {}, {}, {}, {}};
            if (const auto uid = effectiveUid(entry.path())) {
                const auto [it, inserted] = usernames_.try_emplace(*uid, std::to_string(*uid));
                if (inserted) {
                    struct passwd pwd {};
                    struct passwd *user = nullptr;
                    std::array<char, 16384> buffer;
                    if (getpwuid_r(*uid, &pwd, buffer.data(), buffer.size(), &user) == 0 && user)
                        it->second = user->pw_name;
                }
                row.user = it->second;
            }
            Counter readBytes, writeBytes;
            std::ifstream io(entry.path() / "io");
            for (std::string label; io >> label;) {
                std::uint64_t value;
                if (!(io >> value))
                    break;
                if (label == "read_bytes:")
                    readBytes = value;
                if (label == "write_bytes:")
                    writeBytes = value;
            }

            // Drivers can report per-client engine time via DRM fdinfo. The same
            // client may appear under multiple descriptors in a process.
            std::set<std::string> clients;
            std::map<std::string, double> deviceEngines;
            if (!activeDrmNodes.empty()) {
                visit(entry.path() / "fd", [&](const auto &fd) {
                    std::error_code error;
                    const auto node = fs::read_symlink(fd.path(), error);
                    if (!activeDrmNodes.contains(node.string()))
                        return;

                    std::ifstream info(entry.path() / "fdinfo" / fd.path().filename());
                    std::string client, device;
                    std::map<std::string, std::uint64_t> engines, capacity;
                    for (std::string detail; std::getline(info, detail);) {
                        const auto separator = detail.find(':');
                        if (separator == std::string::npos || !detail.starts_with("drm-"))
                            continue;
                        std::istringstream value(detail.substr(separator + 1));
                        const auto field = detail.substr(0, separator);
                        if (field == "drm-client-id")
                            value >> client;
                        else if (field == "drm-pdev")
                            value >> device;
                        else if (field.starts_with("drm-engine-capacity-")) {
                            std::uint64_t count;
                            if (value >> count && count)
                                capacity.emplace(field.substr(20), count);
                        } else if (field.starts_with("drm-engine-")) {
                            std::uint64_t ns;
                            std::string unit;
                            if (value >> ns >> unit && unit == "ns")
                                engines.emplace(field.substr(11), ns);
                        }
                    }
                    if (client.empty() || device.empty() || !clients.insert(device + "/" + client).second)
                        return;
                    for (const auto &[engine, ns] : engines) {
                        const auto rate = rates(key + "/" + device + "/" + client + "/" + engine, {ns})[0];
                        if (rate) {
                            const auto count = capacity.contains(engine) ? capacity.at(engine) : 1;
                            deviceEngines[device + "/" + engine] += *rate / (1e7 * count);
                        }
                    }
                });
            }
            const auto confirmed = readStat(entry.path());
            if (!confirmed || confirmed->id != id)
                return;
            const auto delta = rates(key, {process->cpuTicks, readBytes, writeBytes});
            if (delta[0] && clockTicks > 0)
                row.cpuPercent = *delta[0] * 100 / clockTicks;
            if (pageBytes > 0 && process->residentPages >= 0)
                row.memoryBytes = double(process->residentPages) * pageBytes;
            if (delta[1] && delta[2])
                row.diskBytes = *delta[1] + *delta[2];
            for (const auto &[engine, usage] : deviceEngines)
                row.gpuPercent = std::max(row.gpuPercent.value_or(0), std::min(100.0, usage));
            sample.processes.push_back(std::move(row));
        });
        previousProcesses_ = std::move(processCounters);
    }

    std::ifstream wireless(root_ / "proc/net/wireless");
    std::map<std::string, double> signals;
    for (std::string line; std::getline(wireless, line);) {
        const auto colon = line.find(':');
        const auto start = line.find_first_not_of(" \t");
        if (colon == std::string::npos || start >= colon)
            continue;
        std::istringstream fields(line.substr(colon + 1));
        std::string status;
        double quality, signal;
        if (fields >> status >> quality >> signal && signal < 0 && signal >= -127)
            signals[line.substr(start, colon - start)] = signal;
    }
    const int wifiSocket = root_ == "/" ? socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0) : -1;
    visit(root_ / "sys/class/net", [&](const auto &entry) {
        const auto path = entry.path();
        const auto name = path.filename().string();
        const auto index = readNumber<unsigned>(path / "ifindex");
        if (!index || readNumber<unsigned>(path / "type") != 1)
            return;
        std::error_code ec;
        const bool wifi = fs::exists(path / "phy80211", ec) || fs::exists(path / "wireless", ec) ||
                          signals.contains(name);
        if (!wifi && !fs::exists(path / "device", ec))
            return;
        const auto key = name + "/" + readLine(path / "address");
        const auto delta = rates("net/" + std::to_string(*index) + "/" + key, {readNumber<std::uint64_t>(path / "statistics/rx_bytes"),
                                               readNumber<std::uint64_t>(path / "statistics/tx_bytes")});
        NetworkSample device{key, name, readLine(path / "operstate"), wifi, delta[0], delta[1], {}, {}, {}};
        if (wifi) {
            if (signals.contains(name))
                device.signalDbm = signals.at(name);
            if (wifiSocket >= 0 && name.size() < IFNAMSIZ) {
                struct iwreq request {};
                name.copy(request.ifr_name, name.size());
                if (ioctl(wifiSocket, SIOCGIWRATE, &request) == 0 && request.u.bitrate.value > 0)
                    device.linkMbps = request.u.bitrate.value / 1e6;
            }
        } else {
            const auto speed = readNumber<int>(path / "speed");
            if (speed && *speed > 0)
                device.linkMbps = *speed;
        }
        sample.networks.push_back(std::move(device));
    });
    if (wifiSocket >= 0)
        close(wifiSocket);

    visit(root_ / "sys/block", [&](const auto &entry) {
        const auto path = entry.path();
        std::error_code ec;
        if (!fs::exists(path / "device", ec))
            return; // Skip software devices and never traverse partitions.
        std::ifstream file(path / "stat");
        std::uint64_t reads, writes, readSectors, writeSectors, active, ignored;
        const auto name = path.filename().string();
        const auto counterKey = readLine(path / "dev") + "/" + name + "/" + readLine(path / "diskseq");
        const auto hardwareId = readLine(path / "wwid");
        // A kernel disk sequence is local to a boot. Avoid linking reused ids after reboot.
        const auto key = "device/" + name + "/" + (hardwareId.empty()
            ? bootId_ + "/" + counterKey : hardwareId);
        DriveSample drive{key, name, readLine(path / "device/model"), {}, {}, {}, {}, {}};
        if (file >> reads >> ignored >> readSectors >> ignored >> writes >> ignored >> writeSectors
                 >> ignored >> ignored >> active) {
            const auto delta = rates("disk/" + counterKey, {readSectors, writeSectors, reads, writes, active});
            if (delta[0])
                drive.readBytes = *delta[0] * 512;
            if (delta[1])
                drive.writeBytes = *delta[1] * 512;
            drive.reads = delta[2];
            drive.writes = delta[3];
            if (delta[4])
                drive.activePercent = std::min(100.0, *delta[4] / 10);
        }
        sample.drives.push_back(std::move(drive));
    });
    sample.volumes = volumes(root_);
    previous_ = std::move(counters);
    return sample;
}

SystemSample simulateSystem(unsigned tick, Scenario scenario)
{
    if (scenario == Scenario::Timeout)
        return {};
    const double wave = 0.5 + 0.5 * std::sin(tick * 0.31);
    const bool limited = scenario == Scenario::Limited;
    constexpr double GiB = 1024.0 * 1024 * 1024;
    const auto indicators = simulateIndicators(tick, scenario);
    SystemSample sample;
    if (indicators.ramGiB)
        sample.availableMemory = (indicators.ramGiB->total - indicators.ramGiB->used) * GiB;
    sample.cachedMemory = limited ? Value{} : Value{(2.8 + wave) * GiB};
    for (const auto &[core, ignored] : indicators.cores)
        sample.coreClockMHz[core] = 1600 + 2200 * wave + 40 * core;
    sample.processesAvailable = true;
    sample.processes = {
        {{1000, 42}, 0, "plasma-session", "demo", 2.0 + wave, 0.11 * GiB, 0, limited ? Value{} : Value{1.0}},
        {{1120, 81}, 1000, "web-browser", "demo", 12.0 + 70 * wave, (0.8 + 0.1 * wave) * GiB, 56000 * wave, 9 * wave},
        {{1380, 94}, 1000, "terminal", "demo", wave, 0.05 * GiB, 0, {}}
    };
    sample.networks = {
        {"wifi", "wlp3s0", "up", true, 4800000 * wave, 180000 * wave, 866,
         limited ? Value{} : Value{-54}, limited ? Value{} : Value{76}, "Studio Wi-Fi"},
        {"ethernet", "enp2s0", "down", false, 0, 0, {}, {}, {}}
    };
    sample.drives = {
        {"nvme", "nvme0n1", "1 TB NVMe PCIe Solid State Drive", 13700000 * wave, 6300000 * wave, 900 * wave, 550 * wave, 48 * wave},
        {"usb", "sda", "External backup disk", 0, 0, 0, 0, 0}
    };
    sample.volumes = {{"/", "/dev/nvme0n1p3", 150 * GiB, 700 * GiB, 850 * GiB},
                      {"/boot", "/dev/nvme0n1p2", GiB, GiB, 2 * GiB}};
    return sample;
}

}
