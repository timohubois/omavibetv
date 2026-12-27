"""Exercise the USB writer through its C library boundary without touching any device."""
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time

from stock import fixture, package


def suite(root, fake, real, compiled, install_enabled):
    state = root / "state"
    env = dict(os.environ, XDG_STATE_HOME=str(state), OMAVIBETV_FONT="Liberation Mono", OMAVIBETV_URGENT="#e23955", TZ="Asia/Kathmandu")
    device = hashlib.sha256(bytes.fromhex("18fe34123456")).hexdigest()[:32]
    zipfile = package(root / "test.zip", fixture())
    confirm = "--confirm-erase"
    count = 0

    def run(*args, error=None, exe=fake):
        nonlocal count
        p = sp.run([exe, *args], env=env, capture_output=True, timeout=10)
        events = [json.loads(line) for line in p.stdout.splitlines()]
        assert events, (args, p.returncode)
        last = events[-1]
        if error:
            assert p.returncode != 0 and last == {"event": "error", "code": error}, (args, last)
        else:
            assert p.returncode == 0 and last["event"] == "complete", (args, last)
        count += 1
        return events

    # Never supply a real port or an approved firmware package to a physical build.
    run("restore", "/dev/null", zipfile, device, exe=real, error="confirmation_required")
    run("restore", "/dev/null", zipfile, "bad", confirm, exe=real, error="invalid_device_id")
    run("restore", "/dev/null", zipfile, device, confirm, exe=real,
        error="package_digest_mismatch" if compiled == "ON" else "usb_restore_disabled")
    for op in ("check-keyring", "backup", "verify", "check-restore", "export-key"):
        run(op, exe=real, error="usage")
    assert run("detect")[-1] == {"event": "complete", "candidates": ["stock"],
                                "usbRestore": True, "usbInstall": True,
                                "pending": [], "recoverable": [], "recoveryReady": False,
                                "recoveryKeys": [], "recoveryByDevice": {}}
    assert not state.exists()
    run("prepare", "missing-theme", device, "--confirm-prepare", error="stock_assets_unavailable")
    recovery = state / "omavibetv" / "recovery"
    assert not list(recovery.iterdir())
    legacy = zipfile

    def backup(version, size, owner=device):
        app = sp.check_output([Path(fake).with_name("stock-image-test"), "--generate", version, str(size)])
        filesystem = fixture()[1][1]
        sha = lambda data: hashlib.sha256(data).hexdigest()
        doc = dict(format=2, board="esp8266-smalltv-st7789", device=owner, firmwareVersion=version,
                   applicationBytes=len(app), applicationSha256=sha(app), filesystemSha256=sha(filesystem))
        entries = [("firmware.bin", app), ("littlefs.bin", filesystem),
                   ("manifest.json", (json.dumps(doc, sort_keys=True, separators=(",", ":")) + "\n").encode())]
        entries.append(("SHA256SUMS", "".join(f"{sha(data)}  {name}\n" for name, data in entries).encode()))
        key = f"{owner}-{sha(app)}-{version}"
        file = package(recovery / f"omavibetv-stock-{key}.zip", entries)
        file.chmod(0o600)
        return file, key, entries

    zipfile, key, first = backup("1.0.50", 481840)
    assert run("detect")[-1]["recoveryReady"]
    assert run("info", "stock")[-1]["device"] == device
    fallback = run("info", "fallback")
    assert [e["baud"] for e in fallback if e["event"] == "connecting"] == [
        1500000, 921600, 460800, 115200]
    assert len([e for e in run("info", "fail", error="read_failed") if e["event"] == "retry"]) == 3

    def restore(port, error=None, resume=False):
        result = run("resume-restore" if resume else "restore", port, zipfile, device, confirm,
                     error=error)
        assert not any(e["event"] == "retry" for e in result)
        if not error:
            assert result[-1]["verifiedBytes"] == 4194304 and result[-1]["device"] == device
        return result

    def pending():
        return list(state.rglob("*.pending"))

    run("resume-restore", "stock", zipfile, device, "--force", error="confirmation_required")
    restore("stock", "no_pending_restore", resume=True)
    for port, reason in [("other", "unsupported_board"), ("malformed", "unsupported_board"),
                         ("bad-otp", "invalid_mac"), ("unstable-otp", "device_identity_failed"), ("swap", "wrong_device"),
                         ("bad-app", "unknown_firmware"), ("unstable", "calibration_reads_disagree"),
                         ("fail", "read_failed"), ("cancel", "cancelled")]:
        restore(port, reason)
        assert not pending()
    restore("stock")
    assert not pending()

    for port, reason in [("erase", "erase_failed"), ("stale-boot", "boot_erase_unconfirmed"),
                         ("start", "flash_start_failed"),
                         ("write", "flash_write_failed"), ("finish", "flash_finish_failed"),
                         ("readback", "readback_mismatch"), ("commit", "flash_write_failed"),
                         ("final", "readback_mismatch"), ("reset", "reset_unconfirmed")]:
        events = restore(port, reason)
        if port == "readback":
            assert not any(e.get("phase") == "bootloader" for e in events)
        assert len(pending()) == 1
        assert run("detect")[-1]["pending"] == [device]
        restore("stock", "restore_pending")
        restore("swap", "wrong_device", resume=True)
        assert len(pending()) == 1
        restore("blank", resume=True)
        assert not pending() and not run("detect")[-1]["pending"]
    image = root / "oma.bin"
    def custom(size):
        header = bytes.fromhex("e9050240c000104010102040b0000900") + size.to_bytes(4, "little") + bytes(4)
        return bytes(range(256)) * 16 + header + b"X" * (size - 4096 - len(header))
    earlier = {"oma-first": 638960, "oma-second": 639152, "oma-third": 638736, "oma-fourth": 638704, "oma-fifth": 643728, "oma-sixth": 646128}
    for size in earlier.values():
        image.write_bytes(custom(size))
        run("simulate-install", zipfile, image, error="unapproved_image")
    raw = custom(649312)
    image.write_bytes(raw)
    profile = ["--sync", "12", "#112233", "#aabbcc", "#ddeeff", "#456789"]
    flag = "--confirm-install"
    run("install", "/dev/null", zipfile, image, device, confirm, *profile,
        exe=real, error="confirmation_required")
    run("install", "/dev/null", zipfile, image, device, flag, *profile, exe=real,
        error="package_digest_mismatch" if install_enabled == "ON" else "usb_install_disabled")
    assert run("simulate-install", zipfile, image)[-1]["recovered"] == "1.0.50"
    assert run("info", "stock", *profile)[-1].get("synced") is None

    def install(port, error=None):
        return run("install", port, zipfile, image, device, flag, *profile, error=error)

    # Remove or replace the package after the second calibration read begins.
    # Neither a pending receipt nor an erase may occur on a stale preflight.
    good_archive = zipfile.read_bytes()
    other, key58, second = backup("1.0.58", 492736)
    assert run("detect")[-1]["recoveryKeys"] == sorted([key, key58])
    assert run("info", "stock58")[-1]["firmware"] == "1.0.58"
    run("info", "unknown-stock", error="unknown_firmware")
    run("info", "other-label", error="unknown_firmware")
    run("info", "unsafe-label", error="unsupported_board")
    install("different-build", "package_digest_mismatch")
    install("replaced-app", "package_digest_mismatch")
    for marker in ("installed", "pending"):
        if marker == "installed": install("stock")
        else: install("write", "flash_write_failed")
        restore("unstable-otp", "device_identity_failed", resume=True)
        for live in ("stock58", "different-build", "replaced-app"):
            events = restore(live, "unknown_firmware", resume=True)
            assert not any(e["event"] == "restore" for e in events)
            assert len(list(state.rglob("*." + marker))) == 1
        restore("oma" if marker == "installed" else "partial-boot", resume=True)
    install("stock")
    restore("stock", resume=True)
    for source in earlier:
        install("stock")
        restore(source, resume=True)

    # A receipt and common eboot alone don't authorize replacing an unrelated
    # app. With stale or incomplete staging, fail without erasing or consuming it.
    install("stock")
    for test in ("stock", "stock-same-size", "partial-boot", "wrong-offset", "bad-target",
                 "bad-target-padding", "bad-source", "bad-source-padding", "same-image",
                 "first-impossible", "two-torn", "out-of-order", "target-unstable",
                 "source-unstable", "live-unstable"):
        reason = "readback_mismatch" if test.endswith("unstable") else "unknown_firmware"
        events = restore("ota-" + test, reason, resume=True)
        assert not any(e["event"] == "restore" for e in events)
        assert run("detect")[-1]["recoverable"] == [device]
    for test in ("first-erased", "first-crc", "first-length", "first-partial-erase", "first-partial-write", "mid-torn",
                 "shorter", "longer", "current-source", "old-intact", "target-intact"):
        restore("ota-" + test, resume=True)
        assert not pending() and not run("detect")[-1]["recoverable"]
        if test != "target-intact":
            install("stock")
    install("write", "flash_write_failed")
    assert run("detect")[-1]["pending"] == [device]
    restore("ota-current-target", resume=True)
    assert not pending() and not run("detect")[-1]["recoverable"]
    alien, _, _ = backup("1.0.50", 481840, "a"*32)
    run("install", "stock", alien, image, device, flag, *profile, error="wrong_device")
    alien.unlink()
    for port, version, size in (("older", "0.8.3", 400000), ("intermediate", "1.0.54", 488000),
                                ("newer", "1.2.0", 503040), ("collision", "1.0.0", 482240),
                                ("different-build", "1.0.50", 481856)):
        path, token, _ = backup(version, size)
        info = run("info", port)[-1]
        assert info["stock"] and info["firmware"] == version and info["recoveryKey"] == token
        assert run("simulate-install", path, image)[-1]["recoveryKey"] == token
        result = run("install", port, path, image, device, flag, *profile)[-1]
        assert result["recoveryKey"] == token and result["firmware"] == "1.0.0"
        assert run("detect")[-1]["recoveryByDevice"] == {device: token}
        restore("blank", "unsafe_recovery_state", resume=True)
        assert run("resume-restore", "blank", path, device, confirm)[-1]["firmware"] == version
        path.unlink()
    # Existing owner receipts retain their original semantics. A legacy ZIP
    # alone cannot be used to replace the application on a fresh device.
    old = legacy.rename(recovery / "omavibetv-stock-1.0.50.zip")
    old.chmod(0o600)
    run("install", "stock", old, image, device, flag, *profile, error="package_digest_mismatch")
    receipt = recovery / (device + "-" + hashlib.sha256(fixture()[0][1]).hexdigest()
                          + "-" + hashlib.sha256(fixture()[1][1]).hexdigest() + ".installed")
    receipt.mkdir(mode=0o700)
    assert run("detect")[-1]["recoveryByDevice"] == {device: "1.0.50"}
    run("upgrade", "oma-previous", old, image, device, "--confirm-upgrade", *profile)
    assert run("resume-restore", "blank", old, device, confirm)[-1]["recoveryKey"] == "1.0.50"
    old.unlink()
    assert run("simulate-install", other, image)[-1]["recovered"] == "1.0.58"
    for index in (0, 2, 3):
        mixed = second.copy()
        mixed[index] = first[index]
        run("simulate-restore", package(root / "mixed.zip", mixed), error="package_digest_mismatch")
    for replacement in (None, b"not a zip", other.read_bytes()):
        with sp.Popen([fake, "install", "during-preflight", zipfile, image, device, flag, *profile],
                      env=env, stdin=sp.PIPE, stdout=sp.PIPE) as proc:
            assert json.loads(proc.stdout.readline())["event"] == "connecting"
            assert json.loads(proc.stdout.readline()) == {"event": "preflight"}
            zipfile.unlink()
            if replacement:
                zipfile.write_bytes(replacement)
                zipfile.chmod(0o600)
            output, _ = proc.communicate(b"y", timeout=10)
            error = json.loads(output.splitlines()[-1])
            assert proc.returncode == 1 and error["code"] in ("unsafe_recovery_state", "invalid_package", "package_digest_mismatch"), error
        assert not pending() and not run("detect")[-1]["recoverable"]
        zipfile.write_bytes(good_archive)
        zipfile.chmod(0o600)

    # No picker, no cross-flashing. A blank chip has only its hardware
    # receipt for provenance, including after an interrupted restore.
    install("stock58", "package_digest_mismatch")
    restore("stock58", "package_digest_mismatch")
    run("install", "stock", other, image, device, flag, *profile, error="package_digest_mismatch")
    assert not pending()
    run("install", "stock58", other, image, device, flag, *profile)
    assert run("detect")[-1]["recoveryByDevice"] == {device: key58}
    restore("oma", "unsafe_recovery_state")
    restore("blank", "unsafe_recovery_state", resume=True)
    run("upgrade", "oma-previous", zipfile, image, device, "--confirm-upgrade", *profile,
        error="unsafe_recovery_state")
    saved = other.read_bytes()
    other.unlink()
    assert run("detect")[-1]["recoveryKeys"] == [key]
    restore("blank", "unsafe_recovery_state", resume=True)
    other.write_bytes(good_archive)
    other.chmod(0o600)
    assert run("detect")[-1]["recoveryKeys"] == [key]
    run("resume-restore", "blank", other, device, confirm, error="package_unavailable")
    other.write_bytes(saved)
    run("upgrade", "oma-previous", other, image, device, "--confirm-upgrade", *profile)
    run("reinstall", "oma", other, image, device, "--confirm-reinstall", *profile)
    run("resume-restore", "write", other, device, confirm, error="flash_write_failed")
    assert run("detect")[-1]["pending"] == [device]
    restore("blank", "unsafe_recovery_state", resume=True)
    conflict = recovery / (device + "-" + hashlib.sha256(fixture()[0][1]).hexdigest()
                           + "-" + hashlib.sha256(fixture()[1][1]).hexdigest() + ".installed")
    conflict.mkdir(mode=0o700)
    run("detect", error="unsafe_recovery_state")
    run("resume-restore", "blank", other, device, confirm, error="unsafe_recovery_state")
    conflict.rmdir()
    assert run("resume-restore", "blank", other, device, confirm)[-1]["firmware"] == "1.0.58"
    assert not run("detect")[-1]["recoveryByDevice"]

    def check_sync(events, version="1.0.0"):
        palette, clock = [e["request"] for e in events if e["event"] == "sent"]
        assert palette == dict(kind="request", op="palette", font=2, background="#112233",
                               foreground="#aabbcc", bright_foreground="#ddeeff", accent="#456789", urgent="#e23955")
        assert clock["kind"] == "request" and clock["op"] == "sync" and clock["hour12"]
        assert abs(time.time() - clock["epoch"]) < 5 and clock["offsetMinutes"] == 345
        assert events[-1]["synced"] and events[-1]["firmware"] == version

    check_sync(run("info", "oma", *profile))
    assert run("info", "oma-legacy", *profile)[-1]["firmware"] == "0.1.0-dev"
    assert run("info", "oma-volatile", *profile)[-1]["firmware"] == "0.2.0-dev"
    prior = run("info", "oma-saved", *profile)
    assert prior[-1]["firmware"] == "0.3.0-dev" and "font" not in prior[-3]["request"]
    assert run("info", "oma-bad-font", *profile)[-1]["synced"] is False
    env["OMAVIBETV_FONT"] = "Unknown"
    assert run("info", "oma", *profile)[-3]["request"]["font"] == 0
    env["OMAVIBETV_FONT"] = "Liberation Mono"
    assert run("info", "oma-native", *profile)[-1]["firmware"] == "0.4.0-dev"
    assert run("info", "oma-remote", *profile)[-1]["firmware"] == "0.5.0-dev"
    assert run("info", "oma-agents", *profile)[-1]["firmware"] == "0.6.0-dev"
    install("oma-agents", "stock_required")
    assert run("info", "oma-direct", *profile)[-1]["firmware"] == "0.7.0-dev"
    install("oma-direct", "stock_required")
    assert run("info", "oma-views", *profile)[-1]["firmware"] == "0.8.0-dev"
    install("oma-views", "stock_required")
    assert run("info", "oma-follow", *profile)[-1]["firmware"] == "0.8.1-dev"
    install("oma-follow", "stock_required")
    prior = run("info", "oma-unified", *profile)
    assert "urgent" not in prior[-3]["request"]
    unified = prior[-1]
    assert unified["firmware"] == "0.8.2-dev" and unified["synced"]
    install("oma-unified", "stock_required")
    check_sync(run("info", "oma-urgent", *profile), "0.8.3-dev")
    install("oma-urgent", "stock_required")
    check_sync(run("info", "oma-feedback", *profile), "0.8.4-dev")
    install("oma-feedback", "stock_required")
    check_sync(run("info", "oma-session", *profile), "0.8.5-dev")
    install("oma-session", "stock_required")
    check_sync(run("info", "oma-tabs", *profile), "0.8.6-dev")
    install("oma-tabs", "stock_required")
    check_sync(run("info", "oma-adaptive", *profile), "0.8.7-dev")
    install("oma-adaptive", "stock_required")
    check_sync(run("info", "oma-flow", *profile), "0.8.8-dev")
    install("oma-flow", "stock_required")
    facts = run("info", "oma-facts", *profile)
    check_sync(facts, "0.8.9-dev")
    assert [e["bytes"] for e in facts if e["event"] == "read"] == [633792]
    assert facts[-1]["applicationSha256"] == hashlib.sha256(bytes(range(256)) * 16 + b"K" * (633792 - 4096)).hexdigest()
    install("oma-facts", "stock_required")
    modes = run("info", "oma-modes", *profile)
    check_sync(modes, "0.9.0-dev")
    assert [e["bytes"] for e in modes if e["event"] == "read"] == [637216]
    assert modes[-1]["applicationSha256"] == hashlib.sha256(bytes(range(256)) * 16 + b"M" * (637216 - 4096)).hexdigest()
    install("oma-modes", "stock_required")
    patch = run("info", "oma-patch", *profile)
    check_sync(patch, "0.9.1-dev")
    assert [e["bytes"] for e in patch if e["event"] == "read"] == [637584]
    assert patch[-1]["applicationSha256"] == hashlib.sha256(bytes(range(256)) * 16 + b"P" * (637584 - 4096)).hexdigest()
    install("oma-patch", "stock_required")
    polish = run("info", "oma-polish", *profile)
    check_sync(polish, "0.9.2-dev")
    assert [e["bytes"] for e in polish if e["event"] == "read"] == [638544]
    assert polish[-1]["applicationSha256"] == hashlib.sha256(bytes(range(256)) * 16 + b"G" * (638544 - 4096)).hexdigest()
    install("oma-polish", "stock_required")
    fixed = run("info", "oma-fixed", *profile)
    check_sync(fixed, "0.9.3-dev")
    assert [e["bytes"] for e in fixed if e["event"] == "read"] == [638448]
    assert fixed[-1]["applicationSha256"] == hashlib.sha256(bytes(range(256)) * 16 + b"Z" * (638448 - 4096)).hexdigest()
    install("oma-fixed", "stock_required")
    durable = run("info", "oma-durable", *profile)
    check_sync(durable, "0.9.4-dev")
    assert [e["bytes"] for e in durable if e["event"] == "read"] == [638864]
    assert durable[-1]["applicationSha256"] == hashlib.sha256(bytes(range(256)) * 16 + b"D" * (638864 - 4096)).hexdigest()
    for source, size in earlier.items():
        info = run("info", source, *profile)
        check_sync(info)
        assert info[-1]["applicationSha256"] == hashlib.sha256(custom(size)).hexdigest()
    check_sync(run("info", "oma-previous", *profile), "0.9.5-dev")
    install("oma-previous", "stock_required")
    install("oma-durable", "stock_required")
    install("oma-remote", "stock_required")
    install("oma-native", "stock_required")
    install("oma-saved", "stock_required")
    install("oma-volatile", "stock_required")
    install("oma-legacy", "stock_required")
    upgrade = ["--confirm-upgrade", *profile]
    run("upgrade", "oma-legacy", zipfile, image, device, flag, *profile, error="confirmation_required")
    for source in ("stock", "oma"):
        run("upgrade", source, zipfile, image, device, *upgrade, error="legacy_required")
    run("upgrade", "oma-legacy", zipfile, image, "a"*32, *upgrade, error="wrong_device")
    run("upgrade", "oma-legacy-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    run("upgrade", "oma-facts-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    run("upgrade", "oma-modes-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    run("upgrade", "oma-patch-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    run("upgrade", "oma-polish-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    run("upgrade", "oma-fixed-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    run("upgrade", "oma-previous-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    run("upgrade", "oma-previous", zipfile, image, device, *upgrade, error="no_pending_restore")
    restore("oma", "no_pending_restore")
    run("upgrade", "oma-durable-bad", zipfile, image, device, *upgrade, error="unknown_firmware")
    for source in ("oma-fixed", "oma-durable", "oma-previous", "oma-polish", "oma-patch",
                   "oma-modes", "oma-facts", "oma-legacy", "oma-volatile", "oma-saved"):
        install("stock")
        restore(source)
    run("upgrade", "oma-saved-unstable", zipfile, image, device, *upgrade, error="profile_changed")
    assert not pending()
    for fault in ("oma-saved-changed", "oma-saved-final"):
        install("stock")
        run("upgrade", fault, zipfile, image, device, *upgrade, error="profile_changed")
        assert pending()
        restore("blank", resume=True)
    reinstall = ["--confirm-reinstall", *profile]
    run("reinstall", "oma", zipfile, image, device, *upgrade, error="confirmation_required")
    for source in ("stock","oma-durable","oma-fixed","oma-polish","oma-patch","oma-modes","oma-facts","oma-flow","oma-adaptive","oma-tabs","oma-session","oma-feedback","oma-urgent","oma-unified","oma-follow","oma-views","oma-direct","oma-agents","oma-remote","oma-native","oma-saved"):
        run("reinstall", source, zipfile, image, device, *reinstall, error="current_required")
    install("stock")
    for source in earlier:
        check_sync(run("reinstall", source, zipfile, image, device, *reinstall))
    check_sync(run("reinstall", "oma", zipfile, image, device, *reinstall))
    restore("oma")
    install("stock")
    check_sync(run("upgrade", "oma-remote", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-direct", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-views", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-follow", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-unified", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-urgent", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-feedback", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-session", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-tabs", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-adaptive", zipfile, image, device, *upgrade))
    check_sync(run("upgrade", "oma-flow", zipfile, image, device, *upgrade))
    for source in ("oma-facts", "oma-modes", "oma-patch", "oma-polish", "oma-fixed", "oma-durable", "oma-previous"):
        upgraded = run("upgrade", source, zipfile, image, device, *upgrade)
        check_sync(upgraded)
        # The profile and RF calibration sectors must both survive the upgrade.
        assert {e["total"] for e in upgraded if e.get("phase") == "erase"} == {4194304 - 2 * 4096}
    check_sync(run("upgrade", "oma-agents", zipfile, image, device, *upgrade))
    restore("oma")
    install("stock")
    check_sync(run("upgrade", "oma-native", zipfile, image, device, *upgrade))
    restore("oma")
    install("stock")
    check_sync(run("upgrade", "oma-saved", zipfile, image, device, *upgrade))
    restore("oma")
    install("stock")
    check_sync(run("upgrade", "oma-volatile", zipfile, image, device, *upgrade))
    restore("oma")
    check_sync(install("stock"))
    run("upgrade", "oma-legacy-write", zipfile, image, device, *upgrade, error="flash_write_failed")
    assert run("detect")[-1]["pending"] == [device]
    run("upgrade", "oma-legacy", zipfile, image, device, *upgrade, error="restore_pending")
    restore("blank", resume=True)
    check_sync(install("stock"))
    upgraded = run("upgrade", "oma-legacy", zipfile, image, device, *upgrade)
    check_sync(upgraded)
    assert upgraded[-1]["operation"] == "upgrade" and run("detect")[-1]["recoverable"] == [device]
    restore("oma")
    for level in ("5", "47", "100"):
        events = run("sync", "oma", device, level, *profile)
        assert events[-2]["request"] == dict(kind="request", op="brightness", percent=int(level))
        assert events[-1]["synced"] and events[-1]["brightness"] == int(level)
        check_sync(events[:-2] + events[-1:])
    for level in ("0", "4", "-1", "101", "1.5", "20%", ""):
        run("sync", "oma", device, level, *profile, error="invalid_brightness")
    for port, expected, reason in [("oma", "0" * 32, "wrong_device"), ("oma", "bad", "invalid_device_id"),
                                   ("stock", device, "custom_required"), ("oma-spoof", device, "unknown_firmware")]:
        result = run("sync", port, expected, "37", *profile, error=reason)
        assert not any(e["event"] == "sent" for e in result)
    for port in ("oma-clock-unset", "oma-wrong-level", "oma-bad-ack"):
        events = run("sync", port, device, "37", *profile)
        assert not events[-1]["synced"] and "brightness" not in events[-1]
        assert not any(e["event"] in ("retry", "restore") for e in events)
    for port in ("oma-bad-ack", "oma-clock-unset"):
        assert run("info", port, *profile)[-1]["synced"] is False
    for port, reason in [("oma-spoof", "unknown_firmware"), ("oma-wrong-version", "unsupported_board"),
                         ("oma-wrong-product", "unsupported_board"), ("oma-bad-app", "unknown_firmware")]:
        run("info", port, *profile, error=reason)
        restore(port, reason)
    run("install", "stock", zipfile, image, device, flag, *profile[:-1], "#zzzzzz", error="invalid_profile")
    image.write_bytes(raw[:-1] + b"Y")
    install("stock", "unapproved_image")
    image.unlink()
    image.symlink_to(zipfile)
    install("stock", "package_unavailable")
    image.unlink()
    image.write_bytes(raw)
    for port, reason in [("oma", "stock_required"), ("swap", "wrong_device"),
                         ("unstable", "calibration_reads_disagree"), ("bad-app", "unknown_firmware"),
                         ("blank", "no_matching_hello"), ("cancel", "cancelled")]:
        install(port, reason)
        assert not pending() and not run("detect")[-1]["recoverable"]
    for port, reason in [("write", "flash_write_failed"), ("readback", "readback_mismatch"),
                         ("commit", "flash_write_failed"), ("final", "readback_mismatch"),
                         ("reset", "reset_unconfirmed"), ("wrong-boot", "unexpected_firmware")]:
        events = install(port, reason)
        assert not any(e["event"] in ("sent", "retry") for e in events)
        assert run("detect")[-1]["pending"] == [device]
        install("stock", "restore_pending")
        restore("swap", "wrong_device", resume=True)
        restore("blank", resume=True)
    check_sync(install("stock"))
    assert not pending() and run("detect")[-1]["recoverable"] == [device]
    receipt, = state.rglob("*.installed")
    assert not list(receipt.iterdir())
    receipt.chmod(0o755)
    restore("blank", "unsafe_recovery_state", resume=True)
    receipt.chmod(0o700)
    restore("oma")
    assert not run("detect")[-1]["recoverable"]
    restore("oma", "no_pending_restore")
    install("stock")
    restore("blank", resume=True)
    assert not run("detect")[-1]["recoverable"]
    assert install("lost-ack")[-1]["synced"] is False
    image.unlink()  # recovery must not depend on retaining the custom binary
    restore("swap", "wrong_device", resume=True)
    assert run("detect")[-1]["recoverable"] == [device]
    restore("write", "flash_write_failed", resume=True)
    assert run("detect")[-1]["pending"] == [device]
    restore("blank", resume=True)
    restore("blank", "no_pending_restore", resume=True)
    assert not pending() and not run("detect")[-1]["recoverable"]
    print(f"{count} USB/CLI checks passed, including custom install, sync and ROM recovery")


if __name__ == "__main__":
    if not __debug__:
        sys.exit("Tests require Python assertions")
    with tempfile.TemporaryDirectory() as tmp:
        suite(Path(tmp), *sys.argv[1:])
