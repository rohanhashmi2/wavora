#pragma once

#include "AdminCredentials.h"

namespace wavora {

void prepareAdminSerial();
void pollAdminSerial();
void startAdminCommand(admin::Operation operation);
bool consumeAdminByte(uint8_t byte);

}  // namespace wavora
