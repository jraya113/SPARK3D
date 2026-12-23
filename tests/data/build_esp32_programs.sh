#!/usr/bin/env bash
# Builds the programs in esp32_program.c and writes them to esp32_programs.hpp. Needs ESP-IDF with
# its compilers and esptool: run its export.sh first.
set -euo pipefail
cd "$(dirname "$0")"
: "${IDF_PATH:?Run export.sh of ESP-IDF first}"
work="$(mktemp -d)"
trap 'rm -rf "${work}"' EXIT
{
  echo "#pragma once"
  echo
  echo "// Made by build_esp32_programs.sh from esp32_program.c, which says what the programs do."
  while read -r chip start program memory compiler options; do
    name="$(tr '[:upper:]' '[:lower:]' <<< "${chip}")"
    ld="${IDF_PATH}/components/esp_rom/${name}/ld/${name}.rom"
    # shellcheck disable=SC2086
    "${compiler}-gcc" ${options} -D"${chip}" -Os -ffreestanding -nostdlib -Wall -Wl,--build-id=none,--no-warn-rwx-segments \
      -Wl,--defsym=PROGRAM="${program}",--defsym=MEMORY_START="${memory}" -T "${ld}.ld" -T "${ld}.api.ld" -T esp32.ld -o "${work}/p.elf" esp32_program.c
    python3 -m esptool --chip "${name}" elf2image --flash-mode dio --flash-freq 40m --flash-size 2MB -o "${work}/p.bin" "${work}/p.elf" > /dev/null
    "${compiler}-objcopy" -I binary -O ihex --change-addresses "${start}" "${work}/p.bin" "${work}/p.hex"
    echo
    echo "constexpr const char* k${chip}Program ="
    tr -d '\r' < "${work}/p.hex" | sed 's/.*/    "&\\n"/; $ s/$/;/'
  done <<'CHIPS'
ESP32 0x1000 0x40080000 0x3FFF0000 xtensa-esp32-elf -mtext-section-literals -mlongcalls
ESP32S3 0x0 0x40378000 0x3FCE0000 xtensa-esp32s3-elf -mtext-section-literals -mlongcalls
ESP32C3 0x0 0x40380000 0x3FCD0000 riscv32-esp-elf -Wl,--no-relax
ESP32C6 0x0 0x40800000 0x40870000 riscv32-esp-elf -Wl,--no-relax
CHIPS
} > ../esp32_programs.hpp
