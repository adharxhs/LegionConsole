#include "system_monitor.h"

#include <cmath>
#include <csignal>
#include <cstdlib>
#include <iostream>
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
