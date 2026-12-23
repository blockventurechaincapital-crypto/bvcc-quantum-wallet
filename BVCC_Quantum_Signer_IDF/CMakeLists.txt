# ESP-IDF build of the BVCC Quantum Wallet firmware: the same sketch (../BVCC_Quantum_Signer), the same
# Arduino core 4.0.0 and libraries as the Arduino build, on the ESP-IDF 6.1.1 they are built from.
# ESP-IDF is what can later turn on secure boot and flash encryption. See README.md.
cmake_minimum_required(VERSION 3.22)

# The Arduino core's own configuration, then this firmware's changes (each with its .<target> file).
set(SDKCONFIG_DEFAULTS "sdkconfig.arduino;sdkconfig.bvcc")
# The secure build adds secure boot, flash and NVS encryption (sdkconfig.secure); its rehearsal also keeps the
# eFuses virtual (sdkconfig.rehearsal). build.sh passes BVCC_PROFILE.
if(BVCC_PROFILE STREQUAL "secure" OR BVCC_PROFILE STREQUAL "rehearsal")
  list(APPEND SDKCONFIG_DEFAULTS "sdkconfig.secure")
endif()
if(BVCC_PROFILE STREQUAL "rehearsal")
  list(APPEND SDKCONFIG_DEFAULTS "sdkconfig.rehearsal")
endif()
# Only main and the components it needs.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The definitions the Arduino build passes to every file (boards.txt), so the core and the sketch
# compile the same way. The build-host and FQBN strings are left out: nothing uses them.
idf_build_set_property(COMPILE_DEFINITIONS "F_CPU=240000000L" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "CORE_DEBUG_LEVEL=0" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_RUNNING_CORE=1" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_EVENT_RUNNING_CORE=1" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_PARTITION_default" APPEND)
if(IDF_TARGET STREQUAL "esp32s3")
  # USB Mode: USB-OTG (TinyUSB), USB CDC on boot: enabled.
  idf_build_set_property(COMPILE_DEFINITIONS "BOARD_HAS_PSRAM" APPEND)
  idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_USB_MODE=0" APPEND)
  idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_USB_CDC_ON_BOOT=1" APPEND)
  idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_USB_MSC_ON_BOOT=0" APPEND)
  idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_USB_DFU_ON_BOOT=0" APPEND)
else()
  idf_build_set_property(COMPILE_DEFINITIONS "ARDUINO_USB_CDC_ON_BOOT=0" APPEND)
endif()

# The version in the image header is the sketch's BVCC_FIRMWARE_VERSION, not a git description, so every
# copy of the source (a git clone or not) builds the same image.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../BVCC_Quantum_Signer/BVCC_Quantum_Signer.ino" version_line
     REGEX "^#define BVCC_FIRMWARE_VERSION \"[0-9]+\\.[0-9]+\\.[0-9]+\"")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" PROJECT_VER "${version_line}")
if(NOT PROJECT_VER)
  message(FATAL_ERROR "BVCC_FIRMWARE_VERSION not found in BVCC_Quantum_Signer.ino")
endif()

# The program name in the image header tells the two builds apart: a board installs only updates of the build it
# runs (bvcc_ota.cpp), since their partition tables and security settings differ. The secure build keeps the
# original name; the open one (no eFuses) has its own since 1.4.7.
if(BVCC_PROFILE STREQUAL "secure" OR BVCC_PROFILE STREQUAL "rehearsal")
  set(BVCC_PROGRAM BVCC_Quantum_Signer)
else()
  set(BVCC_PROGRAM BVCC_Quantum_Signer_Open)
endif()
project(${BVCC_PROGRAM})
