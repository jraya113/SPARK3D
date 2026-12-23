"""Writes the value that an RP2040 checks before it starts a program: a CRC-32 of the first 252 bytes."""
import sys

with open(sys.argv[1], "r+b") as file:
    crc = 0xFFFFFFFF
    for byte in file.read(252):
        crc ^= byte << 24
        for _ in range(8):
            crc = (crc << 1 ^ (0x04C11DB7 if crc >> 31 else 0)) & 0xFFFFFFFF
    file.seek(252)
    file.write(crc.to_bytes(4, "little"))
