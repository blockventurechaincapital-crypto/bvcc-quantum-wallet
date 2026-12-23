// Board selection. The firmware builds for two boards from one source:
//  - ESP32-2432S028 ("CYD"): ESP32, 2.8" 320x240 ST7789 over SPI, XPT2046 resistive touch,
//    CH340 USB-serial bridge.
//  - ESP32-S3 3.5" (Guition JC3248W535, sold by diymore): ESP32-S3R8, 320x480 AXS15231B over
//    QSPI with capacitive touch in the same chip (I2C), native USB-Serial/JTAG.
// The user interface is drawn for 320x240 on both; the S3 scales each frame to its 480x320
// landscape panel (bvcc_s3_display.cpp), so every screen shows the same rows on both boards.
#pragma once
#include "sdkconfig.h"

#if defined(CONFIG_IDF_TARGET_ESP32S3)
#define BVCC_BOARD_S3_35 1
#define BVCC_BOARD_NAME "ESP32-S3 3.5in"
#elif defined(CONFIG_IDF_TARGET_ESP32)
#define BVCC_BOARD_CYD 1
#define BVCC_BOARD_NAME "ESP32 2.8in"
#else
#error "BVCC Quantum Wallet builds for the ESP32 (ESP32-2432S028) or the ESP32-S3 (3.5in JC3248W535)"
#endif
