#include "linux_telemetry.h"
#include "fan_curve.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

class LinuxTelemetryTest : public QObject {
    Q_OBJECT

private slots:
    void samplesAndRecoversFromMissingInputs()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto write = [&](const QString &path, const QByteArray &value) {
            const auto fullPath = root.filePath(path);
            QVERIFY(QDir().mkpath(QFileInfo(fullPath).absolutePath()));
            QFile file(fullPath);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(value), value.size());
        };
        write("proc/stat", "cpu 100 0 0 100 0 0 0 0\n");
        write("sys/class/power_supply/BAT1/type", "Battery\n");
        write("sys/class/power_supply/BAT1/capacity", "0\n");
        write("sys/class/hwmon/hwmon2/name", "legion_hwmon\n");
        write("sys/class/hwmon/hwmon2/fan1_input", "1600\n");
        write("sys/class/hwmon/hwmon2/fan2_input", "2100\n");
        write("sys/class/hwmon/hwmon3/name", "k10temp\n");
        write("sys/class/hwmon/hwmon3/temp1_input", "48000\n");

        legion::LinuxTelemetry backend(root.path().toStdString());
        const auto first = backend.sample();
        QCOMPARE(first[legion::CpuUsage].status, legion::Status::Missing);
        QCOMPARE(first[legion::Battery].status, legion::Status::Available);
        QCOMPARE(first[legion::Battery].value, 0.0);
        QCOMPARE(first[legion::BatteryTemperature].status, legion::Status::Unsupported);
        QCOMPARE(first[legion::FanSpeed].value, 1600.0);
        QCOMPARE(first[legion::SecondFanSpeed].value, 2100.0);
        QCOMPARE(first[legion::ThirdFanSpeed].status, legion::Status::Unsupported);
        QCOMPARE(first[legion::CpuTemperature].value, 48.0);
        QCOMPARE(first[legion::GpuUsage].status, legion::Status::Unsupported);

        write("proc/stat", "cpu 120 0 0 180 0 0 0 0\n");
        QCOMPARE(backend.sample()[legion::CpuUsage].value, 20.0);
        QVERIFY(QFile::remove(root.filePath("proc/stat")));
        QCOMPARE(backend.sample()[legion::CpuUsage].status, legion::Status::Missing);
        write("proc/stat", "cpu 140 0 0 260 0 0 0 0\n");
        QCOMPARE(backend.sample()[legion::CpuUsage].status, legion::Status::Missing);
    }
    void readsVisualIndicatorsAndSkipsSleepingGpu()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto write = [&](const QString &path, const QByteArray &value) {
            const auto fullPath = root.filePath(path);
            QVERIFY(QDir().mkpath(QFileInfo(fullPath).absolutePath()));
            QFile file(fullPath);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(value), value.size());
        };
        using namespace legion;
        LinuxTelemetry backend(root.path().toStdString());
        Indicators indicators;
        write("proc/stat", "cpu 100 0 0 100 0 0 0 0\ncpu2 50 0 0 50 0 0 0 0\n");
        write("proc/meminfo", "MemTotal: 8388608 kB\nMemAvailable: 6291456 kB\n"
                            "SwapTotal: 1048576 kB\nSwapFree: 524288 kB\n");
        write("sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq", "2200000\n");
        write("sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq", "4400000\n");
        write("sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq", "800000\n");
        write("sys/devices/system/cpu/cpufreq/policy0/scaling_governor", "powersave\n");
        write("sys/devices/system/cpu/cpufreq/boost", "0\n");
        write("sys/class/platform-profile/platform-profile-0/profile", "balanced\n");
        write("sys/class/platform-profile/platform-profile-0/choices", "low-power balanced performance\n");
        write("sys/class/platform-profile/platform-profile-0/name", "lenovo-legion\n");
        write("sys/firmware/acpi/platform_profile", "low-power\n");
        write("sys/class/power_supply/ADAPTER/type", "Mains\n");
        write("sys/class/power_supply/ADAPTER/online", "1\n");
        write("sys/class/power_supply/BAT1/type", "Battery\n");
        write("sys/class/power_supply/BAT1/status", "Not charging\n");
        write("sys/class/power_supply/BAT1/power_now", "0\n");
        write("sys/class/power_supply/BAT1/temp", "315\n");
        write("sys/class/power_supply/BAT1/energy_now", "30000000\n");
        write("sys/class/power_supply/BAT1/energy_full", "45000000\n");
        write("sys/class/power_supply/BAT1/energy_full_design", "50000000\n");
        write("sys/class/power_supply/BAT1/cycle_count", "75\n");
        write("sys/class/hwmon/hwmon1/name", "legion_hwmon\n");
        write("sys/class/hwmon/hwmon1/fan1_max", "6000\n");
        write("sys/class/hwmon/hwmon1/temp2_label", "GPU Temperature\n");
        write("sys/class/hwmon/hwmon1/temp2_input", "62000\n");
        write("sys/class/drm/card1/device/vendor", "0x1002\n");
        write("sys/class/drm/card1/device/power/runtime_status", "suspended\n");
        write("sys/class/drm/card1/device/gpu_busy_percent", "42\n");
        write("sys/class/drm/card1/device/hwmon/hwmon6/name", "amdgpu\n");
        write("sys/class/drm/card1/device/hwmon/hwmon6/temp1_input", "57000\n");
        write("sys/class/drm/card1/device/mem_info_vram_used", "1073741824\n");
        write("sys/class/drm/card1/device/mem_info_vram_total", "4294967296\n");

        write("sys/class/drm/card1/device/hwmon/hwmon6/freq1_input", "880000000\n");
        write("sys/class/drm/card1/device/hwmon/hwmon6/power1_average", "9500000\n");
        write("sys/class/drm/card1/device/mem_info_gtt_used", "536870912\n");
        write("sys/class/drm/card1/device/mem_info_gtt_total", "8589934592\n");

        const auto first = backend.sample(&indicators);
        QCOMPARE(first[BatteryPower].status, Status::Available);
        QCOMPARE(first[BatteryPower].value, 0.0);
        QCOMPARE(first[BatteryTemperature].value, 31.5);
        write("sys/class/power_supply/BAT1/hwmon4/temp1_input", "32750\n");
        QVERIFY(QFile::remove(root.filePath("sys/class/power_supply/BAT1/temp")));
        const auto batteryHwmon = backend.sample()[BatteryTemperature];
        QCOMPARE(batteryHwmon.status, Status::Available);
        QCOMPARE(batteryHwmon.value, 32.75);
        QCOMPARE(indicators.battery.externalPower, std::optional(true));
        QCOMPARE(indicators.battery.status, "Not charging");
        QCOMPARE(indicators.battery.energyWh, std::optional(30.0));
        QCOMPARE(indicators.battery.fullEnergyWh, std::optional(45.0));
        QCOMPARE(indicators.battery.healthPercent, std::optional(90.0));
        QCOMPARE(indicators.battery.cycles, std::optional(75u));
        QCOMPARE(indicators.gpus.size(), 1);
        QCOMPARE(indicators.gpus.front().usage.status, Status::Missing);
        QCOMPARE(indicators.gpus.front().temperature.status, Status::Missing);
        QVERIFY(!indicators.gpus.front().vram.has_value());
        QVERIFY(!indicators.gpus.front().sharedMemory.has_value());
        QVERIFY(!indicators.gpus.front().clockMHz.has_value());

        write("proc/stat", "cpu 120 0 0 180 0 0 0 0\ncpu2 70 0 0 80 0 0 0 0\n");
        write("sys/class/drm/card1/device/power/runtime_status", "active\n");
        backend.sample(&indicators);
        QCOMPARE(indicators.gpus.front().temperature.value, 57.0);
        QCOMPARE(indicators.gpus.front().watts.value, 9.5);
        QVERIFY(indicators.gpus.front().sharedMemory);
        QCOMPARE(indicators.gpus.front().sharedMemory->used, 0.5);
        QCOMPARE(indicators.gpus.front().sharedMemory->total, 8.0);
        QCOMPARE(indicators.gpus.front().currentClockMHz, std::optional(880.0));

        QCOMPARE(indicators.cores.size(), 1);
        QCOMPARE(indicators.cores.front().first, 2u);
        QCOMPARE(indicators.cores.front().second.value, 40.0);
        QVERIFY(indicators.ramGiB && indicators.swapGiB && indicators.cpuClockMHz && indicators.fanMax[0]);
        QCOMPARE(indicators.ramGiB->used, 2.0);
        QCOMPARE(indicators.swapGiB->used, .5);
        QCOMPARE(indicators.cpuClockMHz->used, 2200.0);
        QCOMPARE(indicators.cpuBoost, std::optional(false));
        QCOMPARE(indicators.cpuPolicies.size(), 1);
        QCOMPARE(indicators.cpuPolicies.front().minimumMHz, std::optional(800.0));
        QCOMPARE(indicators.cpuPolicies.front().governor, "powersave");
        QCOMPARE(indicators.profiles.size(), 1);
        QCOMPARE(indicators.profiles.front().active, "balanced");
        QCOMPARE(indicators.profiles.front().choices.size(), 3);
        QCOMPARE(*indicators.fanMax[0], 6000.0);
        QCOMPARE(indicators.gpuTemperature.value, 62.0);
        QCOMPARE(indicators.gpus.front().usage.value, 42.0);
        QVERIFY(indicators.gpus.front().vram.has_value());
        QCOMPARE(indicators.gpus.front().vram->total, 4.0);
    }

    void distinguishesTheLoqPwmReferenceFromTheActiveRpmCeiling()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto write = [&](const QString &path, const QByteArray &value) {
            const auto filename = root.filePath(path);
            QVERIFY(QDir().mkpath(QFileInfo(filename).absolutePath()));
            QFile file(filename);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(value), value.size());
        };
        const QString prefix = "sys/class/hwmon/hwmon0/";
        write("sys/class/dmi/id/product_name", "83JC\n");
        write("sys/class/dmi/id/bios_version", "PQCN26WW\n");
        write(prefix + "name", "legion_hwmon\n");
        write(prefix + "fan1_max", "10000\n");
        write(prefix + "fan2_max", "10000\n");
        write(prefix + "auto_points_size", "1\n");
        write(prefix + "pwm1_auto_point1_temp", "75\n");
        write(prefix + "pwm1_auto_point1_pwm", "107\n");
        write(prefix + "pwm2_auto_point1_pwm", "114\n");
        const auto points = legion::readFanCurve(root.path().toStdString());
        QCOMPARE(points.size(), 1);
        const auto ceilings = legion::fanCurveCeilings(points);
        QCOMPARE(ceilings[0], std::optional(4200));
        QCOMPARE(ceilings[1], std::optional(4500));
        write(prefix + "fan1_input", "3700\n");
        write(prefix + "fan2_input", "3700\n");
        write(prefix + "pwm2_auto_point1_pwm", "107\n");
        legion::LinuxTelemetry telemetry(root.path().toStdString());
        legion::Indicators indicators;
        telemetry.sample(&indicators);
        QCOMPARE(indicators.fanMax[0], std::optional(4200.0));
        QCOMPARE(indicators.fanMax[1], std::optional(4500.0));
    }

    void adjustsSharedSlidersAcrossEqualRpmTargets()
    {
        std::vector<legion::FanCurvePoint> curve;
        for (int temperature : {45, 50, 60, 70, 80, 90, 100, 108, 108, 108}) {
            legion::FanCurvePoint point;
            point.upper[0] = temperature;
            point.rpm = {temperature == 45 ? 1400 : 3400, 3700};
            curve.push_back(point);
        }
        legion::setSharedDraftRpm(curve, 3, 4100);
        QCOMPARE(curve[0].rpm[0], std::optional(1400));
        QCOMPARE(curve[2].rpm[0], std::optional(3400));
        QCOMPARE(curve[3].rpm[0], std::optional(4100));
        QCOMPARE(curve[6].rpm[1], std::optional(4100));
        QCOMPARE(curve[7].rpm[0], std::optional(4200));
        QCOMPARE(curve.back().rpm[0], std::optional(4200));
        legion::setSharedDraftRpm(curve, 5, 2400);
        QCOMPARE(curve[1].rpm[0], std::optional(2400));
        QCOMPARE(curve[5].rpm[1], std::optional(2400));
        QCOMPARE(curve[6].rpm[0], std::optional(4100));
        legion::setSharedDraftRpm(curve, 0, 2500);
        QCOMPARE(curve[0].rpm[0], std::optional(2500));
        QCOMPARE(curve[0].rpm[1], std::optional(2500));
        QCOMPARE(curve[1].rpm[0], std::optional(2500));
        legion::setSharedDraftRpm(curve, 1, 2000);
        QCOMPARE(curve[0].rpm[0], std::optional(2000));
        QCOMPARE(curve.back().rpm[0], std::optional(4200));
    }

    void writesOnlyTheSelectedFanTargetUnderVerifiedConditions()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString platform = "sys/devices/platform/legion/";
        const QString hwmon = platform + "hwmon/hwmon0/";
        const auto set = [&](const QString &path, const QByteArray &value) {
            const auto filename = root.filePath(path);
            QVERIFY(QDir().mkpath(QFileInfo(filename).absolutePath()));
            QFile file(filename);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(value), value.size());
        };
        set("sys/class/dmi/id/product_name", "83JC\n");
        set("sys/class/dmi/id/bios_version", "PQCN26WW\n");
        set("sys/class/power_supply/AC/type", "Mains\n");
        set("sys/class/power_supply/AC/online", "1\n");
        set(platform + "powermode", "255\n");
        set(platform + "fan_fullspeed", "0\n");
        set(platform + "lockfancontroller", "0\n");
        set(hwmon + "name", "legion_hwmon\n");
        set(hwmon + "auto_points_size", "3\n");
        set(hwmon + "fan1_max", "10000\n");
        set(hwmon + "fan2_max", "10000\n");
        QVERIFY(QDir().mkpath(root.filePath("sys/class/hwmon")));
        QVERIFY(QFile::link(root.filePath(hwmon.chopped(1)), root.filePath("sys/class/hwmon/hwmon0")));
        for (int point = 1; point <= 3; ++point) {
            for (int fan = 1; fan <= 2; ++fan) {
                const auto prefix = hwmon + QString("pwm%1_auto_point%2").arg(fan).arg(point);
                set(prefix + "_temp", QByteArray::number(50 + point * 10) + '\n');
                set(prefix + "_pwm", QByteArray::number((point + fan) * 1000 * 255 / 10000) + '\n');
            }
        }
        const std::filesystem::path path = root.path().toStdString();
        const legion::FanTarget target{1, 0, 76, 70, 3500};
        QCOMPARE(legion::fanCurveCapability(path), "available");
        QCOMPARE(legion::setFanTarget({0, 0, 51, 60, 2100}, path), "invalid-target");
        QCOMPARE(legion::setFanTarget({1, 0, 76, 70, 4100}, path), "invalid-target");
        QCOMPARE(legion::setFanTarget({1, 0, 76, 71, 3500}, path), "curve-changed");
        QCOMPARE(legion::setFanTarget(target, path), "confirmed");
        QCOMPARE(legion::setFanTarget(target, path), "curve-changed");
        const auto curve = legion::readFanCurve(path);
        QCOMPARE(curve[1].rpm[0], std::optional(3500));
        QCOMPARE(curve[1].rpm[1], std::optional(4000));
        QCOMPARE(curve[1].upper[0], std::optional(70));
        const legion::FanTarget left{1, 0, *curve[1].pwm[0], 70, 3200};
        const legion::FanTarget right{1, 1, *curve[1].pwm[1], 70, 4100};
        QCOMPARE(legion::setFanTargets({left, left}, path), "invalid-target");
        auto stale = right;
        ++stale.expectedPwm;
        QCOMPARE(legion::setFanTargets({left, stale}, path), "curve-changed");
        QCOMPARE(legion::readFanCurve(path)[1].rpm[0], std::optional(3500));
        QCOMPARE(legion::setFanTargets({left, right}, path), "confirmed");
        const auto edited = legion::readFanCurve(path);
        QCOMPARE(edited[1].rpm[0], std::optional(3200));
        QCOMPARE(edited[1].rpm[1], std::optional(4100));
        set(hwmon + "pwm1_auto_point1_temp_hyst", "10\n");
        set(hwmon + "pwm2_auto_point1_temp_hyst", "10\n");
        const legion::FanTarget shared{1, 0, *edited[1].pwm[0], 70, 3200};
        QCOMPARE(legion::setSharedFanCurve(60, 44, {shared}, path), "invalid-target");
        QCOMPARE(legion::setSharedFanCurve(61, 65, {shared}, path), "curve-changed");
        QCOMPARE(legion::setSharedFanCurve(60, 60, {shared}, path), "confirmed");
        // Ordinary fixture files do not reproduce firmware mirroring onto the second fan.
        QCOMPARE(legion::setSharedFanCurve(60, 45, {shared}, path), "partial-application");
        const auto afterShared = legion::readFanCurve(path);
        QCOMPARE(afterShared[0].upper[0], std::optional(45));
        QCOMPARE(afterShared[0].upper[1], std::optional(60));
        set(hwmon + "auto_points_size", "10\n");
        const std::array originalUpper{70, 80, 90, 97, 97, 97, 97, 97, 105, 108};
        const std::array originalLower{0, 60, 70, 80, 80, 80, 80, 80, 90, 94};
        for (std::size_t point = 0; point < originalUpper.size(); ++point) {
            for (int sensor = 1; sensor <= 2; ++sensor) {
                const auto prefix = hwmon + QString("pwm%1_auto_point%2").arg(sensor).arg(point + 1);
                set(prefix + "_temp", QByteArray::number(originalUpper[point]) + '\n');
                set(prefix + "_temp_hyst", QByteArray::number(originalLower[point]) + '\n');
                set(prefix + "_pwm", "107\n");
            }
        }
        const std::vector<int> expected{45, 50, 60, 70, 80, 90, 100, 108, 108, 108};
        QCOMPARE(legion::sharedFanTemperatures(legion::readFanCurve(path), 45), expected);
        std::vector<legion::FanTarget> steps;
        for (int point = 1; point < 9; ++point)
            steps.push_back({point, 0, 107, originalUpper[point], 4200});
        QCOMPARE(legion::setSharedFanCurve(70, 45, steps, path, true), "confirmed");
        const auto spaced = legion::readFanCurve(path);
        for (std::size_t point = 0; point < spaced.size(); ++point) {
            QCOMPARE(spaced[point].upper[0], std::optional(expected[point]));
            QCOMPARE(spaced[point].upper[1], std::optional(expected[point]));
            QCOMPARE(spaced[point].pwm[0], std::optional(107));
            QVERIFY(*spaced[point].lower[0] < *spaced[point].upper[0]);
        }
        QCOMPARE(spaced[1].lower[0], std::optional(45));
        for (int point = 1; point <= int(spaced.size()); ++point) {
            set(hwmon + QString("pwm1_auto_point%1_pwm").arg(point), "86\n");
        }
        std::vector<legion::FanTarget> raiseTargets;
        for (int point = 1; point < 9; ++point)
            raiseTargets.push_back({point, 0, 86, expected[point], 4200});
        // Fan 2 fixture files cannot mirror this write, so seed the expected shared values.
        set(hwmon + "pwm2_auto_point1_pwm", "86\n");
        QCOMPARE(legion::setSharedFanCurve(45, 45, raiseTargets, path, true), "confirmed");
        const auto raised = legion::readFanCurve(path);
        QCOMPARE(raised[1].rpm[0], std::optional(4200));
        QCOMPARE(raised.back().rpm[0], std::optional(4200));
        for (auto &entry : raiseTargets)
            entry.expectedPwm = 107;
        QCOMPARE(legion::setSharedFanCurve(45, 45, raiseTargets, path, true,
                     legion::FanTarget{0, 0, 85, 45, 2000}), "curve-changed");
        set(hwmon + "pwm2_auto_point1_pwm", "51\n");
        QCOMPARE(legion::setSharedFanCurve(45, 45, raiseTargets, path, true,
                     legion::FanTarget{0, 0, 86, 45, 3400}), "curve-changed");
        QCOMPARE(legion::setSharedFanCurve(45, 45, raiseTargets, path, true,
                     legion::FanTarget{0, 0, 86, 45, 2000}), "confirmed");
        const auto firstEdited = legion::readFanCurve(path);
        QCOMPARE(firstEdited[0].rpm[0], std::optional(2000));
        QCOMPARE(firstEdited[0].rpm[1], std::optional(2000));
        QVERIFY(legion::canRestoreSharedFanTargets(raised, firstEdited));
        auto changedThreshold = firstEdited;
        changedThreshold[0].upper[0] = 46;
        QVERIFY(!legion::canRestoreSharedFanTargets(raised, changedThreshold));
        set(hwmon + "pwm2_auto_point1_pwm", "86\n");
        QCOMPARE(legion::restoreSharedFanTargets(raised, firstEdited, path), "curve-changed");
        const auto partiallyApplied = legion::readFanCurve(path);
        QCOMPARE(legion::restoreSharedFanTargets(raised, partiallyApplied, path), "confirmed");
        QCOMPARE(legion::readFanCurve(path), raised);
        set(platform + "fan_fullspeed", "1\n");
        QCOMPARE(legion::setFanTarget(target, path), "fan-override");
        set(platform + "fan_fullspeed", "0\n");
        set("sys/class/power_supply/AC/online", "0\n");
        QCOMPARE(legion::setFanTarget(target, path), "ac-required");
        set("sys/class/power_supply/AC/online", "1\n");
        set(platform + "powermode", "2\n");
        QCOMPARE(legion::setFanTarget(target, path), "custom-required");
        set("sys/class/dmi/id/bios_version", "other\n");
        QCOMPARE(legion::setFanTarget(target, path), "unverified-device");
    }

    void readsActiveFanPointsAndRejectsAnIncompleteCurve()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto dir = root.filePath("sys/class/hwmon/hwmon0");
        QVERIFY(QDir().mkpath(dir));
        auto write = [&](const QString &name, const QByteArray &value) {
            QFile file(QDir(dir).filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(value), value.size());
        };
        write("name", "legion_hwmon\n");
        write("auto_points_size", "1\n");
        write("pwm1_auto_point1_pwm", "0\n");
        write("pwm1_auto_point1_temp", "75\n");
        write("pwm2_auto_point1_temp", "70\n");

        const auto path = root.path().toStdString();
        const auto curve = legion::readFanCurve(path);
        QCOMPARE(curve.size(), 1);
        QCOMPARE(curve.front().pwm[0], std::optional(0));
        QVERIFY(!curve.front().pwm[1].has_value());
        QCOMPARE(curve.front().upper[1], std::optional(70));

        write("auto_points_size", "2\n");
        QVERIFY(legion::readFanCurve(path).empty());
    }

};

QTEST_GUILESS_MAIN(LinuxTelemetryTest)
#include "linux_telemetry_test.moc"
