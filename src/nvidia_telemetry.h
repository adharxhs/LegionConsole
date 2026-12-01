#pragma once

#include "indicators.h"

#include <QString>

namespace legion {

bool parseNvidiaSample(const QString &output, GpuIndicators &gpu);
void sampleActiveNvidia(Indicators &indicators);

}
