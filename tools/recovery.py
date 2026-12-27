# /// script
# requires-python = ">=3.11"
# dependencies = ["littlefs-python==0.19.2"]
# ///
"""Generate the synthetic LittleFS layout or build/check legacy ZIP fixtures offline. No USB."""

import argparse
import base64
from dataclasses import dataclass
import gzip
import hashlib
import json
from pathlib import Path, PurePosixPath
import struct
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from littlefs import LittleFS, UserContext


BUILD = Path(__file__).resolve().parents[1] / "build"
THEME_PACK = "efd9f0e20ada7834e43e2df23601e8b3f378a62d24f94d8d6c9e1fd02ea7a5c8"
SPEC = "/themes/u/mini-cl-1-410a37.json"
GIF = "/themes/mini/mini.gif"
FS_START, FS_END = 0x200000, 0x3FA000  # exclusive end, before EEPROM and SDK sectors
BLOCK = 8192
GEOMETRY = dict(block_count=(FS_END - FS_START) // BLOCK, block_size=BLOCK,
                read_size=64, prog_size=64, block_cycles=16, cache_size=64,
                lookahead_size=64, name_max=32, disk_version=0x00020000)


@dataclass(frozen=True)
class Release:
    source: str
    size: int
    compressed: str
    firmware: str
    manifest: str
    sums: str


# Offline legacy references only. USB backup and layout generation do not use this table.
RELEASES = {
    "1.0.50": Release(
        "v1.0.67", 481840,
        compressed="584c846801f2e96ab82f24074b849b62d1258fc766cf32a7abe2281cb713aa9f",
        firmware="51a7899b41797699fb2ae536113c03b50ed773cb8f4e5905e36c5f69d9548b48",
        manifest="f862a217cb9f507dafb320337b6f333e72510ef268b1743cc6e8e6b58543844f",
        sums="f19dd0737c96f17e6fd8d980fbbf98146a38fedae543d95fae3d29235faf7fe8"),
    "1.0.58": Release(
        "v1.0.77", 492736,
        compressed="de51ff2cd9a493d945216a024ea27943ab9d9b17cad08bf39fb811e909945b0e",
        firmware="4faca6fadb330c19b6c1386255b109bd9fe79546ca85ecd41205a6e7fb39f229",
        manifest="4e01e40ee8b3ebcfb5421a7f6dad963603a851b48876cee6218811433d85ce62",
        sums="1472634c1304e61771047ce46e43fb251e4d9b329bdf7ef8c91d751918d7906d"),
}
FILESYSTEM = {"offset": FS_START, "bytes": FS_END - FS_START,
              "sha256": "49d65cba07fd8213b81c78672486b2e9a2175cfc627b162f726de3758179ca08"}
ASSETS = {
    SPEC: {"bytes": 656, "sha256": "405a03eb7f1b6b55ddf8bfbf1365d6b8bff6587e2129d5297a82859c43ea970e"},
    GIF: {"bytes": 20870, "sha256": "146563e7d7ce76589f50ea80977c1f8cb32a15468a4a9f3da4152c4de1b37230"},
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def check_hash(data, expected, label):
    require(hashlib.sha256(data).hexdigest() == expected, f"SHA-256 mismatch: {label}")


def image_pins(release):
    return {"firmware.bin": {"offset": 0, "bytes": release.size, "sha256": release.firmware},
            "littlefs.bin": FILESYSTEM}


def metadata(version):
    release = RELEASES[version]
    images = image_pins(release)
    # Preserve the reviewed reference documents byte-for-byte, including their original status.
    manifest = {
        "schemaVersion": 1, "board": "esp8266-smalltv-st7789", "flashBytes": 4194304,
        "firmwareVersion": version, "sourceRelease": release.source,
        "status": "experimental", "validatedOnHardware": False,
        "warning": "Not a full flash dump or erase plan. These images alone do not clear saved credentials.",
        "images": images, "littlefs": {"diskVersion": "2.0", "blockBytes": BLOCK, "files": ASSETS},
    }
    doc = (json.dumps(manifest, indent=2) + "\n").encode()
    check_hash(doc, release.manifest, "manifest.json")
    sums = "".join(f"{info['sha256']}  {name}\n" for name, info in images.items())
    sums += f"{release.manifest}  manifest.json\n"
    check_hash(sums.encode(), release.sums, "SHA256SUMS")
    return {"manifest.json": doc, "SHA256SUMS": sums.encode()}


def make_images(inputs, release):
    compressed = (inputs / "firmware.bin.gz").read_bytes()
    check_hash(compressed, release.compressed, "vendor download")
    firmware = gzip.decompress(compressed)
    check_hash(firmware, release.firmware, "stock bootloader + application")
    # Both images contain the mapped FS start, end, block and page literals together.
    layout = struct.pack("<4I", 0x40200000 + FS_START, 0x40200000 + FS_END, BLOCK, 256)
    require(layout in firmware, "unexpected stock layout")

    raw = (inputs / "mini-classic.json").read_bytes()
    check_hash(raw, THEME_PACK, "Mini Classic pack")
    pack = json.loads(raw)
    require(pack["specPath"] == SPEC and set(pack["assets"]) == {GIF}, "unexpected theme paths")
    assets = {
        SPEC: (json.dumps(pack["spec"], separators=(",", ":")) + "\n").encode(),
        GIF: base64.b64decode(pack["assets"][GIF]["data"], validate=True),
    }
    for path, data in assets.items():
        check_hash(data, ASSETS[path]["sha256"], path)
        require(path.encode() in firmware, f"stock reference missing: {path}")
    return {"firmware.bin": firmware, "littlefs.bin": volume(assets)}


def volume(assets):
    # Never copy a host directory or device filesystem, even if it looks empty.
    fs = LittleFS(mount=False, **GEOMETRY)
    fs.format()
    fs.mount()
    for path, data in assets.items():
        fs.makedirs(str(PurePosixPath(path).parent), exist_ok=True)
        with fs.open(path, "wb") as file:
            file.write(data)
    fs.unmount()
    return bytes(fs.context.buffer)


def layout_header():
    # Only synthetic data enters this generator. No vendor files or ZIP needed.
    def synthetic(a, b):
        return volume({SPEC: bytes([a]) * ASSETS[SPEC]['bytes'], GIF: bytes([b]) * ASSETS[GIF]['bytes']})

    blank = synthetic(255, 255)
    require(blank.count(255) == len(blank) - 396, 'unexpected LittleFS metadata')
    placements = [(167 * BLOCK, 656, 'spec', 0), (170 * BLOCK, 8192, 'gif', 0),
                  (171 * BLOCK + 4, 8188, 'gif', 8192), (172 * BLOCK + 8, 4490, 'gif', 16380)]
    for spec, gif in [(0, 255), (255, 0), (66, 119)]:
        expected = bytearray(blank)
        for start, n, source, _ in placements:
            expected[start:start+n] = bytes([spec if source == 'spec' else gif]) * n
        require(expected == synthetic(spec, gif), 'unexpected payload layout')

    lines = ['// Generated by tools/recovery.py --layout using synthetic files only.',
             '#pragma once', '#include "stock.hpp"', '#include <algorithm>',
             'namespace tv::stock::layout {']
    lines += ['inline std::vector<unsigned char> assemble(View spec, View gif) {',
              '    require(spec.size() == 656 && gif.size() == 20870, "stock_assets_unavailable");',
              '    std::vector<unsigned char> fs(fsEnd - fsStart, 0xff);']
    for start in range(0, len(blank), 64):
        chunk = blank[start:start+64].rstrip(b'\xff')
        if chunk:
            data = ', '.join(map(str, chunk))
            lines += [f'    constexpr unsigned char block{start}[] = {{{data}}};',
                      f'    std::copy_n(block{start}, sizeof block{start}, fs.begin() + {start});']
    for start, n, source, offset in placements:
        lines.append(f'    std::copy_n({source}.begin() + {offset}, {n}, fs.begin() + {start});')
    lines += ['    require(hash(fs) == pins.filesystem, "stock_assets_unavailable");',
              '    return fs;', '}', '} // namespace tv::stock::layout', '']
    return '\n'.join(lines)


def verify(package, version):
    docs = metadata(version)
    images = image_pins(RELEASES[version])
    sizes = {name: info["bytes"] for name, info in images.items()}
    sizes.update({name: len(data) for name, data in docs.items()})
    with ZipFile(package) as archive:
        require(sorted(archive.namelist()) == sorted(sizes), "unexpected or duplicate package entries")
        for name, size in sizes.items():
            require(archive.getinfo(name).file_size == size, f"wrong size: {name}")
            data = archive.read(name)
            if name in images:
                check_hash(data, images[name]["sha256"], name)
            else:
                require(data == docs[name], f"wrong metadata: {name}")
        image = archive.read("littlefs.bin")

    # Explicit mount: the default constructor can auto-format on mount failure.
    fs = LittleFS(context=UserContext(buffer=bytearray(image)), mount=False, **GEOMETRY)
    fs.mount()
    require(fs.fs_stat().disk_version == GEOMETRY["disk_version"], "wrong LittleFS version")
    files = {str(PurePosixPath(root) / name) for root, _, names in fs.walk("/") for name in names}
    require(files == set(ASSETS), "unexpected filesystem contents")
    for path, info in ASSETS.items():
        with fs.open(path, "rb") as file:
            data = file.read()
        require(len(data) == info["bytes"], f"wrong size: {path}")
        check_hash(data, info["sha256"], path)
    fs.unmount()


def build(inputs, output, version):
    images = make_images(inputs, RELEASES[version])
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        candidate = Path(temp) / "candidate.zip"
        with ZipFile(candidate, "w") as archive:
            for name, data in {**images, **metadata(version)}.items():
                archive.writestr(ZipInfo(name), data, compress_type=ZIP_DEFLATED, compresslevel=9)
        verify(candidate, version)
        candidate.chmod(0o600)
        # Atomic no-clobber publication in the same filesystem, including symlinks.
        output.hardlink_to(candidate)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inputs", type=Path, default=BUILD / "recovery-inputs")
    parser.add_argument("--version", choices=RELEASES, default="1.0.50", help="Legacy fixture version (default: 1.0.50)")
    parser.add_argument("--package", type=Path, help="Override the versioned ZIP path under build/recovery/")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--verify-only", action="store_true")
    mode.add_argument("--layout", action="store_true", help="Print synthetic layout header, no vendor input")
    args = parser.parse_args()
    if args.layout:
        print(layout_header(), end='')
        raise SystemExit
    package = args.package or BUILD / "recovery" / f"omavibetv-stock-{args.version}.zip"
    if args.verify_only:
        verify(package, args.version)
    else:
        build(args.inputs, package, args.version)
    print(f"Verified offline: {package}\nSHA-256: {hashlib.sha256(package.read_bytes()).hexdigest()}")
