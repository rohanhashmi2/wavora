#include "RfTransmitter.h"

#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>

#include "Devices.h"
#include "RfProtocol.h"
#include "RfPulseEncoder.h"
#include "esp32-hal-rmt.h"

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

constexpr int kRmtInitError = -2101;
constexpr int kRmtEncodeError = -2102;
constexpr int kRmtWriteError = -2103;
constexpr int kRmtTimeoutError = -2104;
constexpr int kRmtReleaseError = -2105;
constexpr int kRmtConvertError = -2106;

CC1101 radio = new Module(kChipSelect, kGdo0, RADIOLIB_NC, kGdo2);

enum class Health : uint8_t { NotStarted, Ready, Faulted };
Health health = Health::NotStarted;
RadioResult fault{RadioOutcome::Unavailable, RADIOLIB_ERR_NONE, RADIOLIB_ERR_NONE, false};
bool rmtAttached = false;
rf::PulseSymbol symbols[rf::kMaxCommandSymbols];
rmt_data_t rmtSymbols[rf::kMaxCommandSymbols];

RadioResult latchFault(int code, int cleanupCode) {
  health = Health::Faulted;
  fault = {RadioOutcome::Unavailable, code, cleanupCode, false};
  return fault;
}

void holdGdo0Low() {
  pinMode(kGdo0, OUTPUT);
  digitalWrite(kGdo0, LOW);
}

bool copySymbolsToRmt(size_t count) {
  if (count == 0 || count > rf::kMaxCommandSymbols) return false;
  for (size_t i = 0; i < count; ++i) {
    if (symbols[i].duration0 == 0 || symbols[i].duration1 == 0) return false;
    if (symbols[i].duration0 > rf::kRmtMaxDurationTicks ||
        symbols[i].duration1 > rf::kRmtMaxDurationTicks) {
      return false;
    }
    rmtSymbols[i] = {};
    rmtSymbols[i].duration0 = symbols[i].duration0;
    rmtSymbols[i].level0 = symbols[i].level0;
    rmtSymbols[i].duration1 = symbols[i].duration1;
    rmtSymbols[i].level1 = symbols[i].level1;
  }
  return true;
}

// rmtWrite timeout only stops waiting. Abort depends on rmtDeinit -> rmt_disable.
// Failed deinit or failed rmtInit can leave GPIO4 ownership unknown: HAL cleanup
// may free the bus while periman still records RMT, and rmtInit ignores the
// _rmtDetachBus() result. Do not call pinMode/digitalWrite on those paths.
RadioResult latchAfterUnresolvedGpio(int code, int unresolvedCleanup) {
  const int standby = radio.standby();
  const int cleanup = standby != RADIOLIB_ERR_NONE ? standby : unresolvedCleanup;
  latchFault(code, cleanup);
  return {RadioOutcome::Uncertain, code, cleanup, false};
}

bool releaseRmt() {
  if (!rmtAttached) return true;
  if (!rmtDeinit(kGdo0)) {
    return false;
  }
  rmtAttached = false;
  holdGdo0Low();
  return true;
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

RadioResult abortUncertain(int code) {
  if (!releaseRmt()) {
    return latchAfterUnresolvedGpio(code, kRmtReleaseError);
  }
  return txFailure(RadioOutcome::Uncertain, code);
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

  int code = radio.standby();
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::FailedBeforeEmission, code);
  code = radio.setFrequency(device.frequencyHz);
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::FailedBeforeEmission, code);
  code = radio.transmitDirectAsync();
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::FailedBeforeEmission, code);

  // Direct TX has started. GPIO4 stays under Arduino control for the 10 ms guard.
  pinMode(kGdo0, OUTPUT);
  digitalWrite(kGdo0, LOW);
  delay(kTxGuardMs);

  const size_t symbolCount = encodeRepeatedCommand(device, word, symbols, kMaxCommandSymbols);
  if (symbolCount == 0 || !commandFitsReservedMemory(symbolCount)) {
    holdGdo0Low();
    return txFailure(RadioOutcome::Uncertain, kRmtEncodeError);
  }
  if (!copySymbolsToRmt(symbolCount)) {
    holdGdo0Low();
    return txFailure(RadioOutcome::Uncertain, kRmtConvertError);
  }

  if (!rmtInit(kGdo0, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_3, kRmtResolutionHz)) {
    // rmtInit() reports only success/failure. Internal cleanup status is not
    // returned, and several failure points occur after GPIO4 has left Arduino
    // ownership. Treat the pin as unresolved.
    rmtAttached = false;
    return latchAfterUnresolvedGpio(kRmtInitError, kRmtInitError);
  }
  rmtAttached = true;

  if (!rmtSetEOT(kGdo0, LOW)) {
    return abortUncertain(kRmtInitError);
  }

  // Finite wait: worst-case five-repeat burst from protocol constants is 304.1 ms.
  if (!rmtWrite(kGdo0, rmtSymbols, symbolCount, kRmtTxTimeoutMs)) {
    const int writeCode = rmtTransmitCompleted(kGdo0) ? kRmtWriteError : kRmtTimeoutError;
    return abortUncertain(writeCode);
  }

  if (!releaseRmt()) {
    return latchAfterUnresolvedGpio(kRmtReleaseError, kRmtReleaseError);
  }

  code = radio.standby();
  if (code != RADIOLIB_ERR_NONE) return txFailure(RadioOutcome::Uncertain, code);
  pinMode(kGdo0, INPUT);
  return {RadioOutcome::Sent, code, RADIOLIB_ERR_NONE, true};
}

}  // namespace rf
}  // namespace wavora
