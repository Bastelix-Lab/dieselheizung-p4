#!/usr/bin/env python3
"""Verify OTA layout, SDK hash settings and optionally the real built image."""
import hashlib
from pathlib import Path
import struct
import sys

base = Path(__file__).resolve().parents[1]
defaults = (base / "firmware/sdkconfig.defaults").read_text()
for option in ("CONFIG_APP_UPDATE_CHECK_APP_SUM=y", "CONFIG_APP_UPDATE_CHECK_APP_HASH=y"):
    assert option in defaults.splitlines(), f"Missing OTA image verification: {option}"

partitions = {}
for line in (base / "firmware/partitions.csv").read_text().splitlines():
    if not line.strip() or line.lstrip().startswith("#"):
        continue
    name, kind, subtype, start, size, *_ = [x.strip() for x in line.split(",")]
    partitions[name] = (kind, subtype, int(start, 0), int(size, 0))
assert partitions["nvs"] == ("data", "nvs", 0x9000, 0x6000)
assert partitions["phy_init"] == ("data", "phy", 0xf000, 0x1000)
apps = [p for p in partitions.values() if p[0] == "app"]
assert len(apps) == 3
assert {p[1] for p in apps} == {"factory", "ota_0", "ota_1"}
assert next(p for p in apps if p[1] == "factory")[2] == 0x10000
assert all(p[2] % 0x100000 == 0x10000 and p[3] >= 0xf0000 for p in apps)
ordered = sorted(partitions.values(), key=lambda p: p[2])
for a, b in zip(ordered, ordered[1:]):
    assert a[2] + a[3] <= b[2], "Overlapping flash partitions"
assert ordered[-1][2] + ordered[-1][3] <= 0x400000
assert any(p[0] == "data" and p[1] == "ota" and p[3] == 0x2000 for p in partitions.values())
print("OK: OTA layout preserves NVS/PHY/factory, two aligned inactive slots, no overlap; SDK checksum and SHA enabled")

if len(sys.argv) > 1:
    image = Path(sys.argv[1]).read_bytes()
    assert len(image) < min(p[3] for p in apps)
    assert image[0] == 0xe9 and 1 <= image[1] <= 16
    cursor, checksum, mapped = 8, 0xef, 0
    for segment in range(image[1]):
        address, length = struct.unpack_from("<II", image, cursor)
        cursor += 8
        assert cursor + length <= len(image) - 33
        if 0x40200000 <= address < 0x40300000:
            physical = (0x10000 + cursor) & 0xfffff
            linked = address & 0xfffff
            # SDK ESP8266 writer removes 8 reserved .flash.rodata bytes
            # to make room for its segment header (esptool.py:1601).
            assert physical == linked or (mapped and physical == linked + 8)
            mapped += 1
        for byte in image[cursor:cursor + length]:
            checksum ^= byte
        cursor += length
    checksum_end = (cursor + 1 + 15) & ~15
    assert image[checksum_end - 1] == checksum
    assert len(image) == checksum_end + 32, "SDK image_len must include appended SHA256"
    assert image[-32:] == hashlib.sha256(image[:-32]).digest()
    assert b"Bastelix-Lab/tankwaage/esp8266/ota-v1" in image
    print("OK: real ESP8266 binary bounds, mapping, checksum, appended SHA256, exact SDK image length and project identity")
