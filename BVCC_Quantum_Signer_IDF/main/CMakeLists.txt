# The sketch, compiled from its own folder: BVCC_Quantum_Signer.ino (through bvcc_main.cpp) and every
# .c and .cpp under its src/, as the Arduino build does, with the include paths of its build_opt.h.
get_filename_component(SKETCH "${CMAKE_CURRENT_LIST_DIR}/../../BVCC_Quantum_Signer" ABSOLUTE)
file(GLOB_RECURSE SKETCH_SRCS "${SKETCH}/src/*.c" "${SKETCH}/src/*.cpp")
list(SORT SKETCH_SRCS)

set(requires arduino Adafruit_GFX Adafruit_ST7735 XPT2046_Touchscreen
             nvs_flash esp_lcd esp_psram esp_timer bootloader_support app_update efuse mbedtls esp_driver_spi esp_driver_i2c)
if(IDF_TARGET STREQUAL "esp32s3")
  list(APPEND requires arduino_tinyusb)  # the S3's own USB (TinyUSB CDC), as in the Arduino build
endif()

idf_component_register(SRCS "bvcc_main.cpp" ${SKETCH_SRCS}
                       INCLUDE_DIRS "${SKETCH}" "${SKETCH}/src/mldsa" "${SKETCH}/src/mldsa/src"
                       REQUIRES ${requires})

# The sketch is outside the project folder: map its path as ESP-IDF maps the others (reproducible build).
target_compile_options(${COMPONENT_LIB} PRIVATE "-ffile-prefix-map=${SKETCH}=/BVCC_Quantum_Signer")
