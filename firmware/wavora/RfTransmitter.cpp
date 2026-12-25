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

enum class Health : uint8_t { NotStarted, Ready, Faulted };
Health health = Health::NotStarted;
RadioResult fault{RadioOutcome::Unavailable, RADIOLIB_ERR_NONE, RADIOLIB_ERR_NONE, false};

RadioResult latchFault(int code, int cleanupCode) {
  health = Health::Faulted;
  fault = {RadioOutcome::Unavailable, code, cleanupCode, false};
  return fault;
}

RadioResult txFailure(RadioOutcome outcome, int code) {
  // The MCU has either never driven GDO0 for this command or already held it
  // LOW after the pulse loop. Try standby once; never resume or replay TX.
  const int cleanup = radio.standby();
  if (cleanup != RADIOLIB_ERR_NONE) {
    latchFault(code, cleanup);
    // If already driven LOW, keep it LOW until the owner power-cycles.
    return {outcome, code, cleanup, false};
  }
  if (outcome == RadioOutcome::Uncertain) {
    pinMode(kGdo0, INPUT);
  }
  return {outcome, code, cleanup, true};
}

}  // namespace

namespace rf {

RadioResult begin() {
  if (health == Health::Faulted) return fault;
  if (health == Health::Ready) {
    return {RadioOutcome::Ready, RADIOLIB_ERR_NONE, RADIOLIB_ERR_NONE, true};
  }

  SPI.begin(kSck, kMiso, kMosi, kChipSelect);

  ConfigFSK_t config;
  config.frequency = kInitialFrequencyHz;

  int code = radio.begin(config);
  if (code != RADIOLIB_ERR_NONE) {
    // Don't issue further RadioLib calls on an incompletely initialized radio.
    pinMode(kGdo0, INPUT);
    return latchFault(code, RADIOLIB_ERR_NONE);
  }

  code = radio.setOOK(true);
  if (code == RADIOLIB_ERR_NONE) code = radio.setOutputPower(kOutputPowerDbm);
  if (code == RADIOLIB_ERR_NONE) code = radio.standby();
  if (code != RADIOLIB_ERR_NONE) {
    const int cleanup = radio.standby();
    pinMode(kGdo0, INPUT);
    return latchFault(code, cleanup);
  }

  health = Health::Ready;
  return {RadioOutcome::Ready, code, RADIOLIB_ERR_NONE, true};
}

RadioResult transmit(const Device& device, uint32_t word) {
  if (health != Health::Ready) return fault;

  const bool ledProtocol = device.protocol == RfProtocol::StripOok;
  int code = radio.standby();
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::FailedBeforeEmission, code);
  code = radio.setFrequency(device.frequencyHz);
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::FailedBeforeEmission, code);
  code = radio.transmitDirectAsync();
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::FailedBeforeEmission, code);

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
  code = radio.standby();
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::Uncertain, code);
  pinMode(kGdo0, INPUT);
  return {RadioOutcome::Sent, code, RADIOLIB_ERR_NONE, true};
}

}  // namespace rf
}  // namespace wavora
