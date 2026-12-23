# Adafruit GFX Library 2.0.0 (https://github.com/adafruit/Adafruit-GFX-Library, BSD), as an ESP-IDF component.
idf_component_register(SRCS "src/Adafruit_GFX.cpp" "src/Adafruit_GrayOLED.cpp" "src/Adafruit_SPITFT.cpp" "src/glcdfont.c"
                       INCLUDE_DIRS "src"
                       REQUIRES arduino Adafruit_BusIO)
