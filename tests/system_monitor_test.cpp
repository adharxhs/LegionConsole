#include "system_monitor.h"

#include <cmath>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <sys/wait.h>
#include <unistd.h>

using namespace legion;

void check(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

void verifyDeviceCounters()
{
    char directory[] = "/tmp/legion-monitor-test-XXXXXX";
    const auto created = mkdtemp(directory);
    check(created != nullptr, "Create temporary Linux interface fixture");
    const std::filesystem::path root(created);
    const auto write = [&](const char *name, const char *line) {
        const auto path = root / name;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path);
        file << line;
    };
    write("sys/block/nvme0n1/device/model", "A physical drive");
    write("sys/block/nvme0n1/dev", "259:0");
    write("sys/block/nvme0n1/diskseq", "12");
    write("sys/block/nvme0n1/stat", "10 0 20 0 5 0 10 0 0 1");
    write("sys/block/nvme0n1/nvme0n1p1/stat", "10 0 20 0 5 0 10 0 0 1");
    write("sys/block/zram0/stat", "0 0 0 0 0 0 0 0 0 0");
    write("sys/class/net/enp2s0/type", "1");
    write("sys/class/net/enp2s0/ifindex", "2");
    write("sys/class/net/enp2s0/device/uevent", "");
    write("sys/class/net/enp2s0/speed", "1000");
    write("sys/class/net/enp2s0/statistics/rx_bytes", "200");
    write("sys/class/net/enp2s0/statistics/tx_bytes", "100");

    SystemMonitor monitor(root);
    auto first = monitor.sample();
    check(first.drives.size() == 1 && first.drives.front().name == "nvme0n1", "Exclude partitions and software drives");
    check(first.networks.size() == 1 && first.networks.front().linkMbps == 1000, "Read Ethernet link speed");
    check(!first.drives.front().readBytes && !first.networks.front().download, "No rate on the initial sample");
    write("sys/block/nvme0n1/stat", "12 0 24 0 5 0 10 0 0 2");
    write("sys/class/net/enp2s0/statistics/rx_bytes", "202");
    const auto second = monitor.sample();
    check(second.drives.front().readBytes > 0 && second.drives.front().writeBytes == 0, "Calculate disk rates");
    check(second.drives.front().reads > 0 && second.drives.front().writes == 0, "Calculate operation rates");
    check(second.networks.front().download > 0 && second.networks.front().upload == 0, "Calculate network rates");
    write("sys/block/nvme0n1/diskseq", "13");
    write("sys/class/net/enp2s0/statistics/rx_bytes", "2");
    const auto reset = monitor.sample();
    check(!reset.drives.front().readBytes && !reset.networks.front().download,
          "Reset rates on device reattachment or counter reset");
    write("proc/45/stat", "45 (fixture) S 12 0 0 0 0 0 0 0 0 0 25 18 0 0 0 0 0 0 987 0 19");
    write("proc/45/io", "read_bytes: 100\nwrite_bytes: 100\n");
    check(monitor.sample(ProcessSampling::Paused).processes.empty(), "Do not scan processes while paused");
    check(!monitor.sample().processes.front().cpuPercent, "Need two process samples for a rate");
    check(monitor.sample(ProcessSampling::Deferred).processes.empty(), "Skip process scan between deadlines");
    write("proc/45/io", "read_bytes: 200\nwrite_bytes: 100\n");
    check(monitor.sample().processes.front().diskBytes > 0, "Keep the process baseline across deferred samples");
    monitor.sample(ProcessSampling::Paused);
    check(!monitor.sample().processes.front().diskBytes, "Discard the process baseline when paused");
    std::filesystem::remove_all(root);
}

int main()
{
    check(counterRate(100, 160, 2) == 30, "Use actual elapsed seconds");
    check(counterRate(160, 160, 2) == 0, "Idle is a measurable zero");
    check(!counterRate(160, 10, 2), "Counter reset produces a gap");
    check(!counterRate({}, 160, 2), "First sample produces a gap");
    check(!counterRate(100, {}, 2), "Unreadable sample produces a gap");
    check(!counterRate(100, 160, 0), "Repeated timestamp produces a gap");
    check(!counterRate(100, 160, 30), "A long sampling interruption produces a gap");

    const auto decoded = parseProcessStat("45 (a name ) with spaces) S 12 0 0 0 0 0 0 0 0 0 25 18 0 0 0 0 0 0 987 0 19");
    check(decoded && decoded->id == ProcessId{45, 987} && decoded->parent == 12 &&
          decoded->name == "a name ) with spaces" && decoded->cpuTicks == 43 && decoded->residentPages == 19,
          "Process identity and counters survive spaces and parentheses in comm");
    check(!parseProcessStat("45 (truncated) S 12"), "Ignore partial process records");

    const pid_t child = fork();
    check(child >= 0, "Could not start child for normal-permission signal check");
    if (child == 0) {
        for (;;)
            pause();
    }
    const auto target = readProcessId(child);
    const auto mismatch = target ? signalProcess({child, target->startTicks + 1}, ProcessSignal::Force)
                                 : SignalResult::Failed;
    const auto terminated = target ? signalProcess(*target, ProcessSignal::Terminate) : SignalResult::Failed;
    if (terminated != SignalResult::Sent)
        kill(child, SIGKILL);
    int status = 0;
    waitpid(child, &status, 0);
    check(mismatch == SignalResult::Gone, "A different process with the same PID must not be signaled");
    check(terminated == SignalResult::Sent && WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM,
          "Signal a verified child through pidfd");
    check(signalProcess(*target, ProcessSignal::Force) == SignalResult::Gone, "Handle a process exiting");

    const pid_t forcedChild = fork();
    check(forcedChild >= 0, "Could not start child for force-stop check");
    if (forcedChild == 0) {
        for (;;)
            pause();
    }
    const auto forcedTarget = readProcessId(forcedChild);
    const auto forced = forcedTarget ? signalProcess(*forcedTarget, ProcessSignal::Force) : SignalResult::Failed;
    if (forced != SignalResult::Sent)
        kill(forcedChild, SIGKILL);
    waitpid(forcedChild, &status, 0);
    check(forced == SignalResult::Sent && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL,
          "Force-stop sends SIGKILL to a verified child");

    verifyDeviceCounters();

    const auto normal = simulateSystem(4, Scenario::Normal);
    check(normal.processes.size() >= 3 && normal.processes[1].parent == normal.processes[0].id.pid,
          "Simulation contains a process hierarchy");
    check(normal.networks.size() == 2 && normal.drives.size() == 2 && !normal.volumes.empty(),
          "Simulation includes both interface kinds, drives and mounted volumes");
    check(normal.networks.front().download.has_value() && normal.drives.front().readBytes.has_value(),
          "Simulation exercises throughput series");
    const auto limited = simulateSystem(4, Scenario::Limited);
    check(!limited.networks.front().signalDbm && !limited.processes.front().gpuPercent,
          "Simulation distinguishes unavailable fields from zero");
}
