#pragma once

#include "LightingWorker.h"
#include "WifiManager.h"

// Only called from the temporary sketch's Arduino loop.
void webProbePoll(wavora::WifiManager& wifi, wavora::LightingWorker& worker);
