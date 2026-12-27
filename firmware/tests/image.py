"""Check the local ESP8266 build against the verified stock unit's image layout."""
import hashlib
import os
from pathlib import Path
import runpy
import struct
import sys

# First 4 KiB of the pinned, decompressed vendor 1.0.50 release, not a device dump.
EBOOT = '0ce1b495ac9a113bfdedadd7abce10fc1de2e551e517cc972dd0c451e0760e75'


def check(image):
    if not 0x1018 <= len(image) <= 1044464 or image[0x1000:0x1004] != bytes.fromhex('e9050240'):
        raise ValueError('unexpected ESP8266 application header or size')
    if hashlib.sha256(image[:4096]).hexdigest() != EBOOT:
        raise ValueError('unexpected boot sector')
    length, crc = struct.unpack_from('<II', image, 0x1010)
    if length != len(image):
        raise ValueError('application length mismatch')
    tools = Path(os.environ['PLATFORMIO_CORE_DIR']) / 'packages/framework-arduinoespressif8266/tools'
    crc8266 = runpy.run_path(str(tools / 'elf2bin.py'))['crc8266']
    if crc8266(image[:0x1010] + bytes(8) + image[0x1018:]) != crc:
        raise ValueError('application CRC mismatch')


if __name__ == '__main__':
    data = Path(sys.argv[1]).read_bytes()
    check(data)
    print(f'PASS: stock eboot, header, length and CRC ({len(data)} bytes)')
    print('SHA-256:', hashlib.sha256(data).hexdigest())
