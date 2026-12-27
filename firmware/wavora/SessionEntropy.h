#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wavora {

// Called once, with the documented SAR entropy source active before Wi-Fi.
void seedSessionEntropy();
bool sessionEntropyReady();
bool drawSessionEntropy(uint8_t* output, size_t size);

}  // namespace wavora
