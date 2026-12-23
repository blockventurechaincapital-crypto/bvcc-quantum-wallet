#!/usr/bin/env bash
# Builds the firmware with ESP-IDF 6.1.1 for both boards, or one: bash build.sh [esp32|esp32s3] [secure|rehearsal]
# (secure: secure boot, flash and NVS encryption; rehearsal: the same with virtual eFuses)
# (bash: ESP-IDF's export.sh does not run under sh.)
# BUILD_ROOT (default: build) is where the build folders go; IDF_PATH (default: ~/esp/esp-idf) is ESP-IDF.
set -e
cd "$(dirname "$0")"
# The Arduino core prints __DATE__ and __TIME__ in its debug report: fix them (GCC reads SOURCE_DATE_EPOCH)
# so every build of the same source is byte for byte the same.
export SOURCE_DATE_EPOCH=0
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" > /dev/null
sh fetch-deps.sh
profile="${2:-normal}"
case "$profile" in
  normal) suffix=""; program=BVCC_Quantum_Signer_Open ;;
  secure|rehearsal) suffix="-$profile"; program=BVCC_Quantum_Signer; ;;
  *) echo "Unknown profile: $profile"; exit 1 ;;
esac
for target in ${1:-esp32 esp32s3}; do
  b="${BUILD_ROOT:-build}/$target$suffix"
  # The configuration always comes from the sdkconfig.* files above, never from an earlier build.
  rm -f "$b/sdkconfig"
  idf.py -B "$b" -D IDF_TARGET="$target" -D SDKCONFIG="$b/sdkconfig" -D BVCC_PROFILE="$profile" build
  sha256sum "$b/$program.bin" "$b/bootloader/bootloader.bin" "$b/partition_table/partition-table.bin"
done
