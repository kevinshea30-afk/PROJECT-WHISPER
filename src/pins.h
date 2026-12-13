#pragma once
// Whisper pin map: M5Stack Cardputer-Adv (Stamp-S3A) + Cap LoRa-1262 / Cap LoRa868 on the EXT 14-pin Cap-Bus.
// Sources: docs.m5stack.com/en/cap/Cap_LoRa-1262, /en/cap/Cap_LoRa868, /en/core/Cardputer-Adv and the
// official Arduino example docs.m5stack.com/en/arduino/projects/cap/cap_lora868.
namespace pins {
// SX1262 (both caps)
constexpr int LORA_NSS = 5;
constexpr int LORA_DIO1 = 4;
constexpr int LORA_RST = 3;
constexpr int LORA_BUSY = 6;
// SPI bus shared by the SX1262 and the microSD slot
constexpr int SPI_SCK = 40;
constexpr int SPI_MOSI = 14;
constexpr int SPI_MISO = 39;
constexpr int SD_CS = 12;
// GNSS module on the cap (ATGM336H on LoRa868, AT6668-class on LoRa-1262), NMEA 115200 8N1
constexpr int GPS_RX = 15;  // ESP32 receives on G15 (module TX)
constexpr int GPS_TX = 13;  // ESP32 transmits on G13 (module RX)
constexpr unsigned long GPS_BAUD = 115200;
// PI4IOE5V6408 I/O expander on the Cap LoRa-1262 (internal I2C G8/G9). P0 enables the RF switch / LNA path.
constexpr unsigned char IOE_ADDR = 0x43;
constexpr unsigned char IOE_RF_PIN = 0;
// SX1262 module parameters from the M5Stack example
constexpr float TCXO_VOLTAGE = 3.0f;
constexpr float CURRENT_LIMIT_MA = 140.0f;
}  // namespace pins
