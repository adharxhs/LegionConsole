#pragma once

#include "indicators.h"
#include "system_monitor.h"

#include <QString>

namespace legion {

bool parseNvidiaSample(const QString &output, GpuIndicators &gpu);
std::map<int, double> parseNvidiaProcessUsage(const QString &output);
void sampleActiveNvidia(Indicators &indicators, std::vector<ProcessSample> *processes = nullptr);

}
