#!/usr/bin/env python3
"""Relink the ESP8266 firmware offline on x86-64 Linux. Run inside the extracted kit.

Set PLATFORMIO_CORE_DIR to a directory with these two packages under packages/.
If needed, verify the archives below and extract each into packages/<package-name>/.

https://dl.registry.piolabs.com/download/platformio/tool/framework-arduinoespressif8266/3.30102.0/framework-arduinoespressif8266-3.30102.0.tar.gz
SHA256: 40d782c013987ec2660a7172eeeb66d19ea486d1eeef00847ea3747365de94b7
https://dl.registry.piolabs.com/download/platformio/tool/toolchain-xtensa/2.100300.220621/toolchain-xtensa-linux_x86_64-2.100300.220621.tar.gz
SHA256: a3d51bebcfaa2f5cca154956fee3e9270b6d0e9c5d51de6034a86aaa606ea8a5

  sha256sum --quiet -c SHA256SUMS
  python3 -B relink.py ../baseline

Edit arduino/ or newlib/string_pgmspace.c in a copy of the kit, then run:
  python3 -B relink.py --modified ../modified

Each output directory must be new. This builds firmware.bin without flashing it.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

# smalltv / esp12e, PlatformIO 6.1.18, espressif8266 4.2.1, Arduino 3.1.2.
# Match the release compile, archive and group order. No PlatformIO invocation,
# sketch compilation, asset generator or upload step.
CORE = Path('arduino/cores/esp8266')
LIB = Path('arduino/libraries')
WIFI = LIB / 'ESP8266WiFi/src'
LIBRARIES = {
    'SPI': LIB / 'SPI',
    'LittleFS': LIB / 'LittleFS/src',
    'ESP8266WiFi': WIFI,
    'ESP8266mDNS': LIB / 'ESP8266mDNS/src',
    'FrameworkArduino': CORE,
}
MMU = '-DVTABLES_IN_FLASH -DMMU_IRAM_SIZE=0x8000 -DMMU_ICACHE_SIZE=0x8000'.split()
DEFINES = '''-DPLATFORMIO=60118 -DESP8266 -DARDUINO_ARCH_ESP8266 -DARDUINO_ESP8266_ESP12
    -DF_CPU=80000000L -D__ets__ -DICACHE_FLASH -D_GNU_SOURCE -DARDUINO=10805
    -DARDUINO_BOARD="PLATFORMIO_ESP12E" -DARDUINO_BOARD_ID="esp12e" -DFLASHMODE_DIO
    -DLWIP_OPEN_SRC -DNONOSDK22x_190703=1 -DTCP_MSS=536 -DLWIP_FEATURES=1 -DLWIP_IPV6=0'''.split()
COMMON = '''-Os -mlongcalls -mtext-section-literals -falign-functions=4 -U__STRICT_ANSI__
    -ffunction-sections -fdata-sections -Wall -Werror=return-type -free -fipa-pta'''.split()
FLAGS = {
    '.cpp': '-fno-rtti -std=gnu++17 -fno-exceptions'.split() + COMMON,
    '.c': '-std=gnu17 -Wpointer-arith -Wno-implicit-function-declaration -Wl,-EL -fno-inline-functions -nostdlib'.split() + COMMON,
    '.S': '-mlongcalls -mtext-section-literals -x assembler-with-cpp'.split(),
}
LINK = '''-T eagle.flash.4m2m.ld -Os -nostdlib -Wl,--no-check-sections -Wl,-static
    -Wl,--gc-sections -Wl,-wrap,system_restart_local -Wl,-wrap,spi_flash_read
    -u app_entry -u _printf_float -u _scanf_float -u _DebugExceptionVector
    -u _DoubleExceptionVector -u _KernelExceptionVector -u _NMIExceptionVector -u _UserExceptionVector'''.split()
RUNTIME = '''-lhal -lphy -lpp -lnet80211 -llwip2-536-feat -lwpa -lcrypto -lmain -lwps
    -lbearssl -lespnow -lsmartconfig -lairkiss -lwpa2 -lstdc++ -lm -lc -lgcc'''.split()


def run(*command):
    subprocess.run(command, check=True)


def check_files(directory, hashes):
    for name, digest in hashes.items():
        if sha256((directory / name).read_bytes()).hexdigest() != digest:
            sys.exit(f'Unexpected SHA-256: {name}')


def rebuild_libc(prefix, toolchain, out, modified):
    # Replace the member in place *in a scratch copy* to preserve archive order.
    # Linking a loose object before -lc can change layout even without edits.
    archive = out / 'libc.a'
    shutil.copyfile(toolchain / 'xtensa-lx106-elf/lib/libc.a', archive)
    obj = out / 'string_pgmspace.o'
    # Recreate the upstream DWARF paths so even the debug records compare.
    headers = out / 'headers'
    (headers / 'sys').mkdir(parents=True)
    include = toolchain / 'xtensa-lx106-elf/include'
    for name in ['pgmspace.h', 'string.h', 'ctype.h', 'stdio.h']:
        shutil.copyfile(include / 'sys' / name, headers / 'sys' / name)
    arena = '/workdir/arena.x86_64/newlib/xtensa-lx106-elf/newlib'
    repo = '/workdir/repo/newlib/newlib/libc'
    source = Path.cwd() / 'newlib/string_pgmspace.c'
    run(prefix + 'gcc', '-mlongcalls', '-g', '-g', '-Os', '-Os', '-Os', '-fno-builtin', '-free', '-fipa-pta',
        f'-I{headers}', f'-fdebug-prefix-map={Path.cwd()}={arena}/libc/sys/xtensa',
        f'-fdebug-prefix-map={source.parent}={repo}/sys/xtensa', f'-fdebug-prefix-map={headers}={repo}/sys/xtensa',
        f'-fdebug-prefix-map={include}={repo}/include', f'-fdebug-prefix-map={include}/machine={arena}/targ-include/machine',
        f'-fdebug-prefix-map={toolchain}/lib=/workdir/xtensa-lx106-elf.x86_64/lib', '-c', source, '-o', obj)
    if not modified and obj.read_bytes() != subprocess.check_output([prefix + 'ar', 'p', archive, obj.name]):
        sys.exit('Rebuilt newlib member differs from the original')
    run(prefix + 'ar', 'rcsD', archive, obj)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('output', type=Path, help='new build directory')
    parser.add_argument('--modified', action='store_true', help='require a different image after library edits')
    args = parser.parse_args()
    os.umask(0o077)
    out = args.output.resolve()
    if not os.environ.get('PLATFORMIO_CORE_DIR'):
        parser.error('set PLATFORMIO_CORE_DIR to the existing PlatformIO cache')
    packages = Path(os.environ['PLATFORMIO_CORE_DIR']).resolve() / 'packages'
    os.chdir(Path(__file__).resolve().parent)
    if not Path('candidate.json').is_file():
        parser.error('run the relink.py copy inside a staged kit')
    candidate = json.loads(Path('candidate.json').read_text())
    check_files(packages, candidate['external'])
    check_files(Path('objects'), candidate['objects'])
    out.mkdir()
    os.environ.update(TMPDIR=str(out), LC_ALL='C')
    framework = packages / 'framework-arduinoespressif8266'
    sdk = framework / 'tools/sdk'
    toolchain = packages / 'toolchain-xtensa'
    prefix = str(toolchain / 'bin/xtensa-lx106-elf-')
    gcc, gxx = prefix + 'gcc', prefix + 'g++'

    def compile_source(item):
        name, src = item
        includes = [] if name == 'FrameworkArduino' else [LIBRARIES[name]]
        if name == 'ESP8266mDNS':
            includes.append(WIFI)
        includes.extend([sdk / 'include', CORE, toolchain / 'include', sdk / 'lwip2/include', 'arduino/variants/nodemcu'])
        obj = out / (str(src) + '.o')
        obj.parent.mkdir(parents=True, exist_ok=True)
        run(gxx if src.suffix == '.cpp' else gcc, '-c', *FLAGS[src.suffix], *DEFINES,
            *candidate['defines'], *MMU, *[f'-I{i}' for i in includes], src, '-o', obj)
        return obj

    with ThreadPoolExecutor(max_workers=6) as pool:
        for name, directory in LIBRARIES.items():
            sources = sorted(p for p in directory.rglob('*') if p.suffix in FLAGS)
            objects = pool.map(compile_source, [(name, src) for src in sources])
            archive = out / f'lib{name}.a'
            run(prefix + 'ar', 'rcsD', archive, *objects)
            if not args.modified:
                members = subprocess.check_output([prefix + 'ar', 'p', archive])
                if sha256(members).hexdigest() != candidate['archive_members'][archive.name]:
                    sys.exit(f'Rebuilt object bytes differ in {archive.name}')
    rebuild_libc(prefix, toolchain, out, args.modified)

    run(gcc, '-CC', '-E', '-P', *MMU, sdk / 'ld/eagle.app.v6.common.ld.h',
        '-o', out / 'local.eagle.app.v6.common.ld')
    app = [Path('objects') / name for name in sorted(candidate['objects']) if name.endswith('.o')]
    elf, image = out / 'firmware.elf', out / 'firmware.bin'
    run(gxx, '-o', elf, *LINK, f'-Wl,-Map,{out}/firmware.map', *app,
        f'-L{out}', f'-L{sdk}/lib', f'-L{sdk}/ld', f'-L{sdk}/lib/NONOSDK22x_190703',
        '-Wl,--start-group', out / 'libSPI.a', out / 'libLittleFS.a', 'objects/libTFT_eSPI.a',
        out / 'libESP8266WiFi.a', out / 'libESP8266mDNS.a', out / 'libFrameworkArduino.a',
        *RUNTIME, '-Wl,--end-group')
    if f'{out}/libc.a(string_pgmspace.o)' not in (out / 'firmware.map').read_text():
        sys.exit('Rebuilt newlib member was not linked')
    run(sys.executable, '-B', framework / 'tools/elf2bin.py', '--eboot', framework / 'bootloaders/eboot/eboot.elf',
        '--app', elf, '--flash_mode', 'dio', '--flash_freq', '40', '--flash_size', '4M',
        '--path', toolchain / 'bin', '--out', image)
    run(sys.executable, '-B', 'image.py', image)
    check_files(Path('objects'), candidate['objects'])
    same = sha256(image.read_bytes()).hexdigest() == candidate['sha256']
    if same == args.modified:
        sys.exit('Modification did not change firmware' if same else 'Baseline differs from candidate')
    result = 'modified image' if args.modified else 'exact candidate, Arduino and newlib members'
    print('PASS: unchanged object inputs;', result)


if __name__ == '__main__':
    main()
