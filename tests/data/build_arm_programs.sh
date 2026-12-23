#!/usr/bin/env bash
# Builds the programs in arm_program.c and writes them to arm_programs.hpp. Needs the compilers
# gcc-arm-none-eabi and gcc-riscv64-unknown-elf.
set -euo pipefail
cd "$(dirname "$0")"
work="$(mktemp -d)"
trap 'rm -rf "${work}"' EXIT
{
  echo "#pragma once"
  echo
  echo "// Made by build_arm_programs.sh from arm_program.c, which says what the programs do."
  while read -r chip start memory compiler options; do
    # shellcheck disable=SC2086
    "${compiler}-gcc" ${options} -D"${chip}" -Os -ffreestanding -nostdlib -Wall -T arm.ld \
      -Wl,--build-id=none,--no-warn-rwx-segments,--defsym=PROGRAM="${start}",--defsym=MEMORY_START="${memory}" -o "${work}/p.elf" arm_program.c -lgcc
    if [[ "${chip}" == RP2040 ]]; then
      "${compiler}-objcopy" -O binary "${work}/p.elf" "${work}/p.bin"
      python3 rp2040_check.py "${work}/p.bin"
      "${compiler}-objcopy" -I binary -O ihex --change-addresses "${start}" "${work}/p.bin" "${work}/p.hex"
    else
      "${compiler}-objcopy" -O ihex "${work}/p.elf" "${work}/p.hex"
    fi
    echo
    echo "constexpr const char* k${chip}Program ="
    tr -d '\r' < "${work}/p.hex" | sed 's/.*/    "&\\n"/; $ s/$/;/'
  done <<'CHIPS'
STM32F103 0x08000000 0x20000000 arm-none-eabi -mcpu=cortex-m3 -mthumb
STM32F407 0x08000000 0x20000000 arm-none-eabi -mcpu=cortex-m4 -mthumb
STM32F746 0x08000000 0x20010000 arm-none-eabi -mcpu=cortex-m7 -mthumb
STM32F072 0x08000000 0x20000000 arm-none-eabi -mcpu=cortex-m0 -mthumb
STM32G071 0x08000000 0x20000000 arm-none-eabi -mcpu=cortex-m0plus -mthumb
RP2040 0x10000000 0x20000000 arm-none-eabi -mcpu=cortex-m0plus -mthumb -Wno-array-bounds
NRF52840 0x00000000 0x20000000 arm-none-eabi -mcpu=cortex-m4 -mthumb
FE310 0x20400000 0x80000000 riscv64-unknown-elf -march=rv32imac -mabi=ilp32 -mcmodel=medany
CHIPS
} > ../arm_programs.hpp
