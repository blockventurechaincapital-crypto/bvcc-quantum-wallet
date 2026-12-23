#!/bin/sh
# Fetches the pinned sources the ESP-IDF build of the firmware needs into components/, and checks
# that each one is the exact commit below. They are the same versions the Arduino build uses.
#   sh fetch-deps.sh
set -e
cd "$(dirname "$0")"
mkdir -p components
fetch() { # name url tag commit
  if [ -d "components/$1/.git" ] && [ "$(git -C "components/$1" rev-parse HEAD)" = "$4" ]; then return 0; fi
  rm -rf "components/$1"
  git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$3" "$2" "components/$1"
  if [ "$(git -C "components/$1" rev-parse HEAD)" != "$4" ]; then echo "$1: $3 is not commit $4" >&2; exit 1; fi
  echo "$1 $3 $4"
}
fetch arduino             https://github.com/espressif/arduino-esp32.git          4.0.0  bc8ab15634eb0402d39e1e259a5a4a29be3e6e1c
fetch Adafruit_BusIO      https://github.com/adafruit/Adafruit_BusIO.git          1.17.4 3b8364267c3ee6e16bad91bc2101aefbd5b5915f
fetch Adafruit_GFX        https://github.com/adafruit/Adafruit-GFX-Library.git    2.0.0  249bc2b105bdeb0022f7e4762e77a38e94aa0d7b
fetch Adafruit_ST7735     https://github.com/adafruit/Adafruit-ST7735-Library.git 1.12.0 d568339f957380ceb05dda57f6712c2704a6394f
fetch XPT2046_Touchscreen https://github.com/PaulStoffregen/XPT2046_Touchscreen.git v1.4 d57f64c8b5f2bc5b8d10d121550806eeff7b06d9
# The ESP32-S3 uses the chip's own USB through TinyUSB. The Arduino libraries take it, already compiled, from
# Espressif's lib-builder (the commit and TinyUSB revision in tools/esp32s3-libs/4.0.0/versions.txt): build the
# same sources here. Nothing else from the lib-builder is used (its ESP-IDF patches are all for Bluetooth).
fetch_commit() { # name url commit
  if [ -d "$1/.git" ] && [ "$(git -C "$1" rev-parse HEAD)" = "$3" ]; then return 0; fi
  rm -rf "$1" && mkdir -p "$1"
  git -C "$1" init --quiet && git -C "$1" fetch --quiet --depth 1 "$2" "$3" && git -C "$1" -c advice.detachedHead=false checkout --quiet FETCH_HEAD
  if [ "$(git -C "$1" rev-parse HEAD)" != "$3" ]; then echo "$1: not commit $3" >&2; exit 1; fi
  echo "$1 $3"
}
fetch_commit .deps/lib-builder https://github.com/espressif/esp32-arduino-lib-builder.git 1088015c61d6a2e24c1e32e1d88640ec95e4507e
fetch_commit .deps/tinyusb https://github.com/hathach/tinyusb.git db48be663bc5ee8b7958fce005f42b7689090642
rm -rf components/arduino_tinyusb
cp -r .deps/lib-builder/components/arduino_tinyusb components/arduino_tinyusb
mkdir -p components/arduino_tinyusb/tinyusb
cp -r .deps/tinyusb/src .deps/tinyusb/hw components/arduino_tinyusb/tinyusb/
# Our build files for these components (one name for the Arduino core, only the sources the firmware uses).
for c in Adafruit_BusIO Adafruit_GFX Adafruit_ST7735 XPT2046_Touchscreen; do cp "cmake/$c.cmake" "components/$c/CMakeLists.txt"; done
cp cmake/arduino-esp32.idf_component.yml components/arduino/idf_component.yml
# The core's headers include driver/gpio.h and esp_netif_ip_addr.h (IPAddress.h). The Arduino build
# passes every ESP-IDF include folder; here they must be public requirements of the core: in ESP-IDF 6.1
# "driver" no longer passes the GPIO driver on, and only the network libraries, left out, require esp_netif.
f=components/arduino/CMakeLists.txt
if ! grep -q "set(requires esp_driver_gpio esp_netif " "$f"; then
  sed -i 's/^set(requires spi_flash /set(requires esp_driver_gpio esp_netif spi_flash /' "$f"
  grep -q "set(requires esp_driver_gpio esp_netif " "$f" || { echo "arduino: could not add its requirements" >&2; exit 1; }
fi
