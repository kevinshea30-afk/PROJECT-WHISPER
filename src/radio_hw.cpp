#include "radio_hw.h"

#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>

#include "pins.h"

static SX1262 radio = new Module(pins::LORA_NSS, pins::LORA_DIO1, pins::LORA_RST, pins::LORA_BUSY, SPI);
static volatile bool dio1Flag = false;
static void IRAM_ATTR onDio1() { dio1Flag = true; }

void RadioHw::beginSpiBus(bool capPinsSafe) {
  if (capPinsSafe) {  // deselect the radio before any SPI traffic (SD init) happens on the shared bus
    pinMode(pins::LORA_NSS, OUTPUT);
    digitalWrite(pins::LORA_NSS, HIGH);
  }
  pinMode(pins::SD_CS, OUTPUT);
  digitalWrite(pins::SD_CS, HIGH);
  SPI.begin(pins::SPI_SCK, pins::SPI_MISO, pins::SPI_MOSI, -1);
}

int RadioHw::begin(const wh::RadioPlan& plan, int8_t powerDbm) {
  ok_ = false;
  // RadioLib resets the chip, checks it answers over SPI (version string) and configures LoRa.
  // DIO2 is set up as the RF switch control by begin() (RadioLib default for SX126x).
  int st = radio.begin(plan.freqMhz, plan.lora.bwKhz, plan.lora.sf, plan.lora.cr, plan.syncWord, powerDbm,
                       plan.lora.preamble, pins::TCXO_VOLTAGE, true /* LDO, as in the M5Stack example */);
  if (st == RADIOLIB_ERR_NONE) st = radio.setCurrentLimit(pins::CURRENT_LIMIT_MA);
  if (st == RADIOLIB_ERR_NONE) st = radio.setCRC(2);
  if (st == RADIOLIB_ERR_NONE) st = radio.explicitHeader();
  if (st == RADIOLIB_ERR_NONE) radio.setRxBoostedGainMode(true);  // +~2 dB sensitivity, small extra current
  err_ = st;
  if (st != RADIOLIB_ERR_NONE) return st;
  radio.setDio1Action(onDio1);
  ok_ = true;
  startRx();
  return st;
}

int RadioHw::apply(const wh::RadioPlan& plan, int8_t powerDbm) {
  if (!ok_) return err_;
  radio.standby();
  txBusy_ = false;
  int st = radio.setFrequency(plan.freqMhz);
  if (st == RADIOLIB_ERR_NONE) st = radio.setBandwidth(plan.lora.bwKhz);
  if (st == RADIOLIB_ERR_NONE) st = radio.setSpreadingFactor(plan.lora.sf);
  if (st == RADIOLIB_ERR_NONE) st = radio.setCodingRate(plan.lora.cr);
  if (st == RADIOLIB_ERR_NONE) st = radio.setPreambleLength(plan.lora.preamble);
  if (st == RADIOLIB_ERR_NONE) st = radio.setSyncWord(plan.syncWord);
  if (st == RADIOLIB_ERR_NONE) st = radio.setOutputPower(powerDbm);
  if (st == RADIOLIB_ERR_NONE) st = radio.setCurrentLimit(pins::CURRENT_LIMIT_MA);
  err_ = st;
  startRx();
  return st;
}

void RadioHw::startRx() {
  dio1Flag = false;
  int st = radio.startReceive();
  if (st != RADIOLIB_ERR_NONE) err_ = st;
}

float RadioHw::noiseFloor() {
  if (!ok_ || txBusy_) return 0;
  startRx();
  delay(20);
  float sum = 0;
  for (int i = 0; i < 8; i++) {
    sum += radio.getRSSI(false);
    delay(5);
  }
  return sum / 8.0f;
}

bool RadioHw::transmit(const uint8_t* buf, size_t len, uint32_t toaMs, uint32_t nowMs) {
  if (!ok_ || txBusy_) return false;
  dio1Flag = false;
  int st = radio.startTransmit(buf, len);
  if (st != RADIOLIB_ERR_NONE) {
    err_ = st;
    startRx();
    return false;
  }
  txBusy_ = true;
  txStartMs_ = nowMs;
  txDeadlineMs_ = nowMs + toaMs * 2 + 500;
  txCount_++;
  return true;
}

bool RadioHw::poll(uint8_t* buf, size_t cap, size_t& len, int16_t& rssi, float& snr, uint32_t nowMs) {
  len = 0;
  if (!ok_) return false;
  if (txBusy_) {
    if (dio1Flag) {
      dio1Flag = false;
      radio.finishTransmit();
      txBusy_ = false;
      startRx();
    } else if ((int32_t)(nowMs - txDeadlineMs_) > 0) {  // TX-done IRQ never came: recover
      radio.standby();
      txBusy_ = false;
      startRx();
    }
    return false;
  }
  if (!dio1Flag) return false;
  dio1Flag = false;
  size_t n = radio.getPacketLength();
  bool got = false;
  if (n > 0 && n <= cap) {
    int st = radio.readData(buf, n);
    if (st == RADIOLIB_ERR_NONE) {
      len = n;
      rssi = (int16_t)radio.getRSSI();
      snr = radio.getSNR();
      got = true;
    } else if (st == RADIOLIB_ERR_CRC_MISMATCH) {
      crcErr_++;
    }
  }
  startRx();
  return got;
}

void RadioHw::sleep() {
  if (!ok_) return;
  radio.sleep();
  ok_ = false;
}
