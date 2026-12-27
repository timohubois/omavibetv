#!/usr/bin/env python3
"""Stage and test a local relink kit from a finished smalltv build."""
import argparse
import configparser
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'firmware/.pio/build/smalltv'
FRAMEWORK = 'framework-arduinoespressif8266'
TOOLCHAIN = 'toolchain-xtensa'


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def copy(src, dest):
    if src.resolve() != src.absolute() or not src.is_file():
        sys.exit(f'Expected a regular file: {src.name}')
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dest)


def stage_sources(framework, kit):
    # Only the selected libraries, board headers and their notices. Not the
    # framework's tools, examples, eboot binary, SDK or other boards/libraries.
    paths = ['LICENSE', 'package.json', 'variants/nodemcu/pins_arduino.h', 'variants/generic/common.h',
             'bootloaders/eboot/LICENSE', 'bootloaders/eboot/*.h', 'cores/esp8266/**/*',
             'libraries/SPI/*', 'libraries/ESP8266WiFi/src/**/*', 'libraries/ESP8266mDNS/src/**/*',
             'libraries/LittleFS/src/*', 'libraries/LittleFS/lib/littlefs/*']
    for pattern in paths:
        for path in framework.glob(pattern):
            if path.suffix in {'.cpp', '.c', '.S', '.h'} or path.name in {'LICENSE', 'LICENSE.md', 'AUTHORS', 'package.json'}:
                copy(path, kit / 'arduino' / path.relative_to(framework))
    for name in ['ESP8266WiFi', 'ESP8266mDNS', 'LittleFS', 'SPI']:
        relative = f'libraries/{name}/library.properties'
        copy(framework / relative, kit / 'arduino' / relative)
    # Pin this subset, including headers and notices that might not affect the binary.
    root = kit / 'arduino'
    manifest = ''.join(f'{digest(p)}  {p.relative_to(root)}\n' for p in sorted(root.rglob('*')) if p.is_file())
    if sha256(manifest.encode()).hexdigest() != 'd9df7a273b555a2e9d53bd22bc1134cad52f065c5cb20dce6c5daa8e2904f56e':
        sys.exit('Arduino source inventory differs from the reviewed package')


def external_inputs(packages):
    # Fingerprint, don't package, the external image tools and link inputs.
    framework = packages / FRAMEWORK
    sdk = framework / 'tools/sdk'
    tc = packages / TOOLCHAIN
    files = [framework / 'tools/elf2bin.py', framework / 'bootloaders/eboot/eboot.elf',
             tc / 'lib/gcc/xtensa-lx106-elf/10.3.0/libgcc.a', tc / 'xtensa-lx106-elf/lib/libc.a',
             tc / 'xtensa-lx106-elf/lib/libm.a']
    files.extend(tc / f'xtensa-lx106-elf/include/sys/{name}.h' for name in ['pgmspace', 'string', 'ctype', 'stdio', '_intsup'])
    files.extend(tc / f'bin/xtensa-lx106-elf-{name}' for name in ['gcc', 'g++', 'ar', 'as', 'ld', 'objcopy', 'objdump'])
    files.extend(sdk / 'ld' / name for name in ['eagle.app.v6.common.ld.h', 'eagle.app.v6.common.ld.vtables.h',
                                               'eagle.flash.4m2m.ld', 'eagle.rom.addr.v6.ld'])
    files.extend(sdk / 'lib' / f'lib{name}.a' for name in ['hal', 'bearssl', 'lwip2-536-feat', 'stdc++'])
    files.extend((sdk / 'lib/NONOSDK22x_190703').glob('*.a'))
    return {str(p.relative_to(packages)): digest(p) for p in files}


def stage(kit, packages, pin, pgmspace):
    image = BUILD / 'firmware.bin'
    if digest(image) != pin:
        sys.exit('Expected SHA-256 does not match the existing firmware.bin')
    firmware = set(re.findall(rb'"firmware":"([^"]*)"', image.read_bytes()))
    version = firmware.pop() if len(firmware) == 1 else b''
    if not re.fullmatch(rb'[0-9]+\.[0-9]+\.[0-9]+', version):
        sys.exit('Expected one numeric firmware version')
    config = configparser.ConfigParser()
    config.read(ROOT / 'firmware/platformio.ini')
    env = config['env:smalltv']
    versions = {name: json.loads((packages / name / 'package.json').read_text())['version']
                for name in (FRAMEWORK, TOOLCHAIN)}
    if versions != {FRAMEWORK: '3.30102.0', TOOLCHAIN: '2.100300.220621'} or env['platform'] != 'espressif8266@4.2.1':
        sys.exit('Unreviewed platform or package version')
    defines = []
    for line in env['build_flags'].strip().splitlines():
        if not re.fullmatch(r'-D [A-Z0-9_]+=-?[0-9]+', line):
            sys.exit('Review new build flags before staging')
        defines.append(line.replace(' ', ''))

    copy(ROOT / 'LICENSE', kit / 'LICENSE')
    copy(ROOT / 'plugin/NOTICE', kit / 'NOTICE')
    copy(ROOT / 'tools/relink.py', kit / 'relink.py')
    copy(ROOT / 'firmware/tests/image.py', kit / 'image.py')
    stage_sources(packages / FRAMEWORK, kit)
    copy(pgmspace, kit / 'newlib/string_pgmspace.c')
    if digest(kit / 'newlib/string_pgmspace.c') != '764ffcbb041ea0a8aeab080df6974a255386e3e971cdf06aaa679a3e3e8afa0b':
        sys.exit('Expected the reviewed newlib-xtensa string_pgmspace.c source')

    for src in ['date', 'display', 'http', 'main', 'network', 'remote', 'settings', 'usb', 'views']:
        name = src + '.cpp.o'
        copy(BUILD / 'src' / name, kit / 'objects' / name)
    tft, = BUILD.glob('lib*/libTFT_eSPI.a')
    copy(tft, kit / 'objects' / tft.name)
    archives = [BUILD / 'libFrameworkArduino.a']
    for name in ['SPI', 'LittleFS', 'ESP8266WiFi', 'ESP8266mDNS']:
        path, = BUILD.glob(f'lib*/lib{name}.a')
        archives.append(path)
    # ar p hashes the members in link order without UID, mode and timestamp headers.
    ar = packages / TOOLCHAIN / 'bin/xtensa-lx106-elf-ar'
    members = {p.name: sha256(subprocess.check_output([ar, 'p', p])).hexdigest() for p in archives}
    record = {'firmware': version.decode(), 'sha256': pin, 'packages': versions, 'defines': defines,
              'external': external_inputs(packages), 'archive_members': members,
              'objects': {p.name: digest(p) for p in (kit / 'objects').iterdir()}}
    (kit / 'candidate.json').write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
    sums = []
    for path in sorted(kit.rglob('*')):
        if path.is_file():
            data = path.read_bytes()
            if any(marker in data for marker in (b'/home/', b'/Users/', b'/tmp/', b'-----BEGIN PRIVATE KEY',
                                                  os.fsencode(ROOT), os.fsencode(packages))):
                sys.exit(f'Check for private data: {path.name}')
            sums.append(f'{sha256(data).hexdigest()}  {path.relative_to(kit)}\n')
    (kit / 'SHA256SUMS').write_text(''.join(sums))


def test(kit, work):
    baseline = work / 'baseline'
    subprocess.run([sys.executable, '-B', kit / 'relink.py', baseline], check=True)
    if (baseline / 'firmware.bin').read_bytes() != (BUILD / 'firmware.bin').read_bytes():
        sys.exit('Original image changed during staging')
    changed = shutil.copytree(kit, work / 'changed')
    src = changed / 'arduino/cores/esp8266/Esp.cpp'
    original = src.read_bytes()
    start = b'uint32_t EspClass::getFreeHeap(void)\n{\n'
    if original.count(start) != 1:
        sys.exit('Review the example modification for this core')
    src.write_bytes(original.replace(start, start + b'    asm volatile ("nop");\n'))
    subprocess.run([sys.executable, '-B', changed / 'relink.py', '--modified', work / 'modified'], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination', type=Path, help='new directory outside the checkout or under build/release/relink/')
    parser.add_argument('sha256', help='expected firmware.bin SHA-256')
    parser.add_argument('pgmspace', type=Path, help='newlib/libc/sys/xtensa/string_pgmspace.c from '
                        'earlephilhower/newlib-xtensa at d6e3fcdbfdf4b10d0d8a05dbf90b2c4912b3f2e1')
    args = parser.parse_args()
    os.umask(0o077)
    dest = args.destination.resolve()
    if dest.exists() or (dest.is_relative_to(ROOT) and not dest.is_relative_to(ROOT / 'build/release/relink')):
        sys.exit('Choose a new directory outside the checkout or under build/release/relink/')
    if not os.environ.get('PLATFORMIO_CORE_DIR'):
        parser.error('set PLATFORMIO_CORE_DIR to the existing PlatformIO cache')
    packages = Path(os.environ['PLATFORMIO_CORE_DIR']).resolve() / 'packages'
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        work = Path(tmp)
        kit = work / 'kit'
        stage(kit, packages, args.sha256, args.pgmspace)
        test(kit, work)
        kit.rename(dest)
    print(f'PASS: staged local kit for {args.sha256}')


if __name__ == '__main__':
    main()
