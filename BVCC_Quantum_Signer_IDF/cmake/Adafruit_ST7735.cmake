# Adafruit ST7735 and ST7789 Library 1.12.0 (https://github.com/adafruit/Adafruit-ST7735-Library, MIT), as an ESP-IDF component.
idf_component_register(SRCS "Adafruit_ST77xx.cpp" "Adafruit_ST7735.cpp" "Adafruit_ST7789.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES arduino Adafruit_GFX)
