"""Offline stock package tests. No vendor files, keyring or hardware required."""
import json
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import warnings
from zipfile import ZIP_DEFLATED, ZipFile


def package(path, entries):
    with ZipFile(path, "w", compression=ZIP_DEFLATED) as archive:
        for name, data in entries:
            archive.writestr(name, data)
    return path


def run(helper, path, error=None):
    proc = sp.run([helper, "simulate-restore", path], capture_output=True, timeout=10)
    events = [json.loads(line) for line in proc.stdout.splitlines()]
    if error:
        assert proc.returncode == 1 and events == [{"event": "error", "code": error}], events
        return
    assert proc.returncode == 0 and events[-1]["event"] == "complete", events
    assert events[-1]["simulated"] and events[-1]["verifiedBytes"] == 4194304
    phases = {}
    for event in events[:-1]:
        assert event["event"] == "restore"
        phase = event["phase"]
        done, total = event["bytes"], event["total"]
        assert phases.get(phase, (-1, total))[0] < done <= total
        phases[phase] = done, total
    assert list(phases) == ["erase", "filesystem", "application", "verify_before_bootloader",
                            "bootloader", "verify_final"]
    assert all(done == total for done, total in phases.values())
    assert phases["erase"][1] == 4194304 - 4096


def fixture():
    # These synthetic pins exist only in the simulated binaries.
    return [("firmware.bin", (bytes(range(256)) * 1883)[:481840]),
               ("littlefs.bin", b"9" * 2072576),
               ("manifest.json", b"A" * 1046), ("SHA256SUMS", b"B" * 238)]


def suite(root, simulated, real, faults):
    entries = fixture()
    good = package(root / "test.zip", entries)
    bad = root / "bad.zip"
    run(simulated, good)
    run(real, good, "package_digest_mismatch")
    run(simulated, bad, "package_unavailable")
    bad.write_bytes(good.read_bytes()[:64])
    run(simulated, bad, "invalid_package")
    run(simulated, package(bad, entries[:-1]), "incomplete_package")
    run(simulated, package(bad, entries + [("../extra", b"x")]), "unexpected_package_entry")
    run(simulated, package(bad, entries[:-1] + [("SHA256SUMS", b"x")]), "package_entry_size")
    with warnings.catch_warnings():
        warnings.filterwarnings("ignore", "Duplicate name")
        run(simulated, package(bad, entries + entries[:1]), "unexpected_package_entry")
    for index, (name, data) in enumerate(entries):
        changed = entries.copy()
        changed[index] = name, data[:-1] + bytes([data[-1] ^ 1])
        run(simulated, package(bad, changed), "package_digest_mismatch")
    sp.run([faults, good, bad], check=True, timeout=25)


if __name__ == "__main__":
    if not __debug__:
        sys.exit("Tests require Python assertions")
    with tempfile.TemporaryDirectory() as directory:
        suite(Path(directory), *sys.argv[1:])
