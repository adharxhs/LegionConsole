#pragma once

#include "system_monitor.h"

class QWidget;

QWidget *makeNetworkPage(bool simulated);
void sampleWifiMetadata(legion::SystemSample &system);
