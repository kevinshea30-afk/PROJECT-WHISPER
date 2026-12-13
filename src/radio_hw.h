#pragma once
// Thin wrapper around RadioLib's SX1262 driver: init/self test, apply a RadioPlan, IRQ-driven RX/TX.
#include <stddef.h>
#include <stdint.h>

#include "wh_radioplan.h"

class RadioHw {
 public:
  // Initialises the shared SPI bus pins (call once, before SD too).
  static void beginSpiBus(bool capPinsSafe);
  // Resets and initialises the SX1262. Returns the RadioLib status code (0 = OK).
  int begin(const wh::RadioPlan& plan, int8_t powerDbm);
  bool ok() const { return ok_; }
  int lastError() const { return err_; }
  // Re-applies frequency/bandwidth/SF/power without a reset. Returns status (0 = OK).
  int apply(const wh::RadioPlan& plan, int8_t powerDbm);
  // Instantaneous RSSI in RX mode, averaged over a few samples (dBm).
  float noiseFloor();

  // Event pump: call often. Returns true and fills buf if a packet was received.
  bool poll(uint8_t* buf, size_t cap, size_t& len, int16_t& rssi, float& snr, uint32_t nowMs);
  bool busyTx() const { return txBusy_; }
  // Starts a transmission (returns false if busy or failed). toaMs is used for a watchdog.
  bool transmit(const uint8_t* buf, size_t len, uint32_t toaMs, uint32_t nowMs);
  uint32_t rxCrcErrors() const { return crcErr_; }
  uint32_t txCount() const { return txCount_; }
  void sleep();

 private:
  void startRx();
  bool ok_ = false;
  int err_ = 0;
  bool txBusy_ = false;
  uint32_t txStartMs_ = 0, txDeadlineMs_ = 0;
  uint32_t crcErr_ = 0, txCount_ = 0;
};
