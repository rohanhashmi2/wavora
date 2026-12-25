#include "RfTransmitter.h"

#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>

#include "Devices.h"
#include "RfProtocol.h"

namespace wavora {
namespace {

constexpr int kGdo0 = 4;
constexpr int kChipSelect = 5;
constexpr int kGdo2 = 27;
constexpr int kSck = 18;
constexpr int kMiso = 19;
constexpr int kMosi = 23;
constexpr uint32_t kInitialFrequencyHz = 433925000;
constexpr int kOutputPowerDbm = 0;

CC1101 radio = new Module(kChipSelect, kGdo0, RADIOLIB_NC, kGdo2);

}  // namespace

bool RadioResult::ok() const {
  return code == RADIOLIB_ERR_NONE;
}

namespace rf {

RadioResult begin() {
  SPI.begin(kSck, kMiso, kMosi, kChipSelect);

  ConfigFSK_t config;
  config.frequency = kInitialFrequencyHz;

  RadioResult result{radio.begin(config)};
  if (!result.ok()) return result;
  result = {radio.setOOK(true)};
  if (!result.ok()) return result;
  result = {radio.setOutputPower(kOutputPowerDbm)};
  if (!result.ok()) return result;
  return {radio.standby()};
}

RadioResult transmit(const Device& device, uint32_t word) {
  const bool ledProtocol = device.protocol == RfProtocol::StripOok;
  RadioResult result{radio.standby()};
  if (!result.ok()) return result;
  result = {radio.setFrequency(device.frequencyHz)};
  if (!result.ok()) return result;
  result = {radio.transmitDirectAsync()};
  if (!result.ok()) return result;

  pinMode(kGdo0, OUTPUT);
  digitalWrite(kGdo0, LOW);
  delay(kTxGuardMs);

  for (int repeat = 0; repeat < kRepeats; repeat++) {

    for (int bit = kFrameBits - 1; bit >= 0; bit--) {
      bool value = (word >> bit) & 1;

      if (ledProtocol) {
        digitalWrite(kGdo0, HIGH);
        delayMicroseconds(value ? kStripHighOneUs : kStripHighZeroUs);

        digitalWrite(kGdo0, LOW);
        delayMicroseconds(value ? kStripLowOneUs : kStripLowZeroUs);

      } else {
        digitalWrite(kGdo0, HIGH);
        delayMicroseconds(value ? kFloorHighOneUs : kFloorHighZeroUs);

        digitalWrite(kGdo0, LOW);
        delayMicroseconds(
          bit == 0 ? device.frameGapUs : kFloorBitLowUs
        );
      }
    }

    if (ledProtocol) {
      digitalWrite(kGdo0, HIGH);
      delayMicroseconds(kStripSyncHighUs);

      digitalWrite(kGdo0, LOW);
      delayMicroseconds(device.frameGapUs);
    }
  }

  digitalWrite(kGdo0, LOW);
  result = {radio.standby()};
  // Match the legacy fail-stop sequence. Recovery and cleanup belong together
  // in a later change rather than silently continuing after a radio error.
  if (!result.ok()) return result;
  pinMode(kGdo0, INPUT);
  return result;
}

}  // namespace rf
}  // namespace wavora
