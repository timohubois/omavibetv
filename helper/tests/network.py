"""Synthetic USB provisioning + loopback only. No NetworkManager, DNS or device."""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import socketserver
import subprocess as sp
import sys
import threading
import tempfile

helper = sys.argv[1]
device = hashlib.sha256(bytes.fromhex("18fe34123456")).hexdigest()[:32]
profile = ["--sync", "12", "#112233", "#aabbcc", "#ddeeff", "#456789"]
env = dict(os.environ, OMAVIBETV_FONT="Adwaita Mono", OMAVIBETV_URGENT="#da1247", http_proxy="http://127.0.0.1:1", no_proxy="")


def run(*args, secret=b"", error=None):
    p = sp.run([helper, *args], env=env, input=secret, capture_output=True, timeout=6)
    assert not p.stderr and b"synthetic-test-key" not in p.stdout
    assert b"73796e7468657469632d746573742d6b6579" not in p.stdout
    assert not secret or secret.strip() not in p.stdout
    events = [json.loads(line) for line in p.stdout.splitlines()]
    result = events[-1]
    if error:
        assert p.returncode and result == {"event": "error", "code": error}
    else:
        assert p.returncode == 0 and result["event"] == "complete"
    return result


# A private-looking named FIFO is still a filesystem rendezvous, not a pipe.
with tempfile.TemporaryDirectory() as work:
    path = os.path.join(work, "named")
    os.mkfifo(path, 0o600)
    with os.fdopen(os.open(path, os.O_RDWR | os.O_NONBLOCK), "r+b", buffering=0) as named:
        named.write(b"123456\n")
        p = sp.run([helper, "pair", device, "127.0.0.1"], stdin=named, capture_output=True, timeout=3)
        assert p.returncode and json.loads(p.stdout)["code"] == "private_pipe_required"
        assert named.read(7) == b"123456\n"
        p = sp.run([helper, "pair", device, "127.0.0.1"], input=b"123456\n", stdout=named, timeout=3)
        assert p.returncode and json.loads(named.read())["code"] == "private_pipe_required"

assert run("invite","oma-online",device)["invited"] is True
run("invite","oma",device,error="wifi_unavailable")
run("invite","oma-online","b"*32,error="wrong_device")
for flags in ([], ["--confirm-forget"], ["--confirm-wifi-on", "extra"]):
    run("wifi-on", "oma-online", device, *flags, error="confirmation_required")
run("wifi-on", "oma-online", "bad-id", "--confirm-wifi-on", error="invalid_device_id")
run("wifi-on", "oma-online", "b"*32, "--confirm-wifi-on", error="wrong_device")
run("wifi-on", "oma-saved", device, "--confirm-wifi-on", error="wifi_firmware_required")
run("wifi-on", "oma-bad-app", device, "--confirm-wifi-on", error="unknown_firmware")
run("wifi-on", "oma", device, "--confirm-wifi-on", error="wifi_unavailable")
assert run("wifi-on", "oma-online", device, "--confirm-wifi-on") == dict(
    event="complete", device=device, wifiSaved=True, ip="127.0.0.1")
run("forget-wifi","oma",device,error="confirmation_required")
run("forget-wifi","oma-saved",device,"--confirm-forget",error="wifi_firmware_required")
assert run("forget-wifi","oma",device,"--confirm-forget")["device"] == device
share = ["50", "--save-current-wifi", *profile]
run("wifi", "oma", device, "50", "--share-current-wifi", *profile, error="confirmation_required")
run("wifi", "oma-volatile", device, *share, error="wifi_firmware_required")
run("wifi", "oma-saved", device, *share, error="wifi_firmware_required")
run("wifi", "oma-adaptive", device, *share, error="wifi_firmware_required")
run("wifi", "oma-flow", device, *share, error="wifi_firmware_required")
for source in ("oma-facts", "oma-modes", "oma-patch", "oma-polish", "oma-fixed", "oma-durable"):
    run("wifi", source, device, *share, error="wifi_firmware_required")
    run("invite", source, device, error="wifi_firmware_required")
    run("forget-wifi", source, device, "--confirm-forget", error="wifi_firmware_required")
run("wifi", "oma-save-failed", device, *share, error="wifi_storage_failed")
run("wifi", "oma", device, "50", "--other", *profile, error="confirmation_required")
for source, reason in [("oma-legacy", "wifi_firmware_required"), ("stock", "wifi_firmware_required"),
                       ("oma-bad-app", "unknown_firmware"), ("oma-bad-ack", "sync_unconfirmed")]:
    run("wifi", source, device, *share, error=reason)
run("wifi", "oma", "b" * 32, *share, error="wrong_device")
paired = run("wifi", "oma", device, *share)
assert paired["wifiSaved"] is True and paired["device"] == device and paired["ip"] == "127.0.0.1" and paired["brightness"] == 50
assert re.fullmatch("[0-9a-f]{64}", paired["token"])
token = paired["token"].encode()
secret = token + b"\n"
frames, operations = [], []
mode = "ok"
reflection = b"61" * 32


class Display(socketserver.StreamRequestHandler):
    def handle(self):
        self.connection.settimeout(3)
        head = self.rfile.readline()
        headers = {}
        raw = head
        while line := self.rfile.readline():
            raw += line
            if line == b"\r\n":
                break
            name, value = line.split(b":", 1)
            headers[name.lower()] = value.strip()
        body = self.rfile.read(int(headers.get(b"content-length", 0)))
        status = 200
        if head == b"GET /api/v1/info HTTP/1.1\r\n":
            assert b"authorization" not in headers and token not in raw
            data = dict(product="omavibetv", api=1, device=device if mode != "swap" else "b" * 32)
            if mode != "legacy": data["challenge"] = mode != "closed"
            if mode != "old": data["preview"] = True
            if mode == "ok": data.update(urgent=True, weekday=True, night=True)
            if mode == "weekday": data["weekday"] = True
            if mode == "large":
                data["extra"] = "x" * 1025
            if mode == "redirect":
                status = 302
        else:
            if head == b"POST /api/v1/pair HTTP/1.1\r\n":
                request = json.loads(body)
                assert b"authorization" not in headers and request["client"] == "desktop"
                if request["op"] == "challenge":
                    assert request == dict(kind="request",op="challenge",client="desktop")
                    data = dict(device=device, pairing=119)
                    if mode == "busy": status = 429
                    if mode == "wrong": data["device"] = "b" * 32
                else:
                    assert len(request["token"]) == 64
                    data = dict(device=device,desktop=True,brightness=50,clockSet=True,workspace=1,
                                ssidHex="41", key="synthetic-test-key")
                payload=json.dumps(data).encode()
                self.wfile.write(f"HTTP/1.1 {status} OK\r\nConnection: close\r\nContent-Length: {len(payload)}\r\n\r\n".encode()+payload)
                return
            assert head == b"POST /api/v1/control HTTP/1.1\r\n" and mode not in ("swap", "large", "redirect")
            assert headers[b"content-type"] == b"application/json" and token not in body
            assert headers[b"authorization"] == b"Bearer " + (reflection if mode == "ssid_reflection" else token)
            request = json.loads(body)
            operations.append(request["op"])
            assert len(body) <= 255
            if request["op"] == "palette":
                assert request["font"] == 1
                assert request.get("urgent") == ("#da1247" if mode == "ok" else None)
            data = dict(device=device, font=2 if mode == "font" else 1, brightness=50 if mode == "stale" else request.get("percent", 75), clockSet=True)
            if mode in ("ssid", "ssid_reflection"):
                assert request == dict(kind="request", op="hello")
                data.update(fields)
            if mode == "wifi_action":
                assert request == dict(kind="request", **command)
                data = fields
            if mode == "adaptive":
                assert request == dict(kind="request", op="preferences", save=True)
                data.update(firmware="0.8.7-dev")
            if mode == "extended":
                assert request == dict(kind="request", **command)
                data.update(fields)
            if mode == "view":
                data.update(layouts=[0,2,1,1], intervals=[0,10,5,15], visible=[7,3,7,3],
                            viewIndex=1, viewCount=2, viewKind=0, duo=True, preview=False)
            if mode == "save_error": status = 500
            if mode == "web":
                data.update(browserCode=123456, pairing=120, pairDesktop=False, hour12=True, signal=3, colors="ab"*15)
            if request["op"] == "agents":
                assert request["of"] == 3 and request["at"] in (0, 2)
                assert ("b" in request) == (request["at"] == 0)
                data.update(agentPages=2 if request["at"] == 2 else 0, agentPage=1 if request["at"] == 2 else 0)
        if mode == "ok":
            frames.append(raw + body)
        payload = json.dumps(data).encode()
        if mode == "extended" and head.startswith(b"POST "):
            payload = payload.ljust(reply_size)
        self.wfile.write(f"HTTP/1.1 {status} Response\r\nConnection: close\r\nContent-Length: {len(payload)}\r\n\r\n".encode() + payload)


with socketserver.TCPServer(("127.0.0.1", 0), Display) as server:
    env["TEST_PORT"] = str(server.server_address[1])
    worker = threading.Thread(target=server.serve_forever, daemon=True)
    worker.start()
    lan = ["lan", device, "127.0.0.1"]
    run(*lan, "75", secret=b"bad-token\n", error="private_pipe_required")
    run("lan", device, "192.0.2.1", "75", secret=secret, error="invalid_address")
    assert run(*lan, "75", secret=secret)["brightness"] == 75
    run(*lan, *profile, secret=secret)
    for mode in ("swap", "large", "redirect"):
        run(*lan, "75", secret=secret, error="lan_failed")
    assert operations == ["brightness", "palette", "sync"]
    mode = "status"
    status = run(*lan, "status", secret=secret)
    assert status["clockSet"] is True and "ssidHex" not in status
    assert operations[-1] == "hello"
    mode = "ssid"
    dummy = "synthetic-test-key"
    for ssid in ("a", "Café 📺", "🍊" * 8):
        encoded = ssid.encode().hex()
        fields = dict(ssidHex=encoded, key=dummy, password=dummy)
        assert run(*lan, "status", secret=secret)["ssidHex"] == encoded
    for raw in ("ff", "c0af", "e282", "eda080", "f4908080"):
        fields = dict(ssidHex=raw)
        assert run(*lan, "status", secret=secret)["ssidHex"] == raw
    for bad in (None, 42, "", "6", "6g", "6A", "61" * 33):
        fields = dict(ssidHex=bad)
        run(*lan, "status", secret=secret, error="lan_failed")
    mode = "ssid_reflection"
    fields = dict(ssidHex=reflection.decode())
    run(*lan, "status", secret=reflection + b"\n", error="lan_failed")
    mode = "wifi_action"
    for op in ("wifiOff", "forgetNetwork"):
        command = dict(op=op, confirmed=True)
        fields = dict(device=device, wifiAction=op, key="synthetic-test-key", token=token.decode())
        assert run(*lan, json.dumps(command), secret=secret) == dict(event="complete", device=device, wifiAction=op)
        count = len(operations)
        for bad in (dict(op=op), dict(command, confirmed=False), dict(command, confirmed="true"),
                    dict(command, confirmed=1), dict(command, extra=True)):
            run(*lan, json.dumps(bad), secret=secret, error="command_rejected")
        run(*lan, '{"op":"' + op + '","confirmed":false,"confirmed":true}', secret=secret, error="command_rejected")
        assert len(operations) == count
        for ack in (None, "other", True):
            fields = dict(device=device, **({} if ack is None else dict(wifiAction=ack)))
            run(*lan, json.dumps(command), secret=secret, error="sync_unconfirmed")
        fields = dict(device="b" * 32, wifiAction=op)
        run(*lan, json.dumps(command), secret=secret, error="lan_failed")
    for mode in ("status", "weekday", "ok"):
        frame = run(*lan, "weather", secret=secret)["frame"]
        assert frame.get("night") is (True if mode == "ok" else None)
        assert frame.get("weekday") == (None if mode == "status" else 4)
    mode = "status"
    run(*lan, "weather-auto", secret=secret, error="data_unavailable")
    mode = "web"
    assert "browserCode" not in run(*lan, "status", secret=secret)
    invitation = run(*lan, '{"op":"allow","client":"phone"}', secret=secret)
    assert invitation["browserCode"] == 123456 and invitation["hour12"] and invitation["signal"] == 3
    mode = "adaptive"
    saved = run(*lan, '{"op":"preferences","save":true}', secret=secret)
    assert saved["firmware"] == "0.8.7-dev" and "saveFailed" not in saved
    mode = "extended"
    reply_size = 1024
    for version in ("0.8.8-dev", "0.8.9-dev", "0.9.0-dev", "0.9.1-dev", "0.9.2-dev", "0.9.3-dev", "0.9.4-dev", "0.9.5-dev", "1.0.0"):
        extended = dict(firmware=version, lockFollow=True, locked=False, saveFailed=True, resumeIntervals=[5,10,15,30])
        if version in ("0.9.0-dev", "0.9.1-dev", "0.9.2-dev", "0.9.3-dev", "0.9.4-dev", "0.9.5-dev", "1.0.0"):
            extended.update(mode=1, workspaceSeconds=10, viewToken=1, rotation=0)
        for command in [dict(op="lock", locked=True), dict(op="lock", locked=False), dict(op="preferences", lockFollow=False)]:
            fields = dict(extended, **{k: v for k, v in command.items() if k != "op"})
            result = run(*lan, json.dumps(command), secret=secret)
            assert fields.items() <= result.items()
        command = dict(op="hello")
        for missing in extended.keys() - {"firmware"}:
            fields = extended.copy()
            del fields[missing]
            run(*lan, "status", secret=secret, error="lan_failed")
    target = dict(op="view", target=2, page=1, viewToken=1)
    for command in [dict(target, page=2), dict(target, mode=0), dict(target, mode=1), dict(target, mode=2),
                    *(dict(target, mode=2, seconds=n) for n in (5,10,30,60))]:
        display_mode = command.get("mode", 1)
        seconds = command.get("seconds", 10)
        fields = dict(extended, workspace=2, mode=display_mode, workspaceSeconds=seconds,
                      viewToken=2147483647, rotation=seconds if display_mode == 2 else 0,
                      viewIndex=command["page"], viewCount=2, viewKind=0)
        assert fields.items() <= run(*lan, json.dumps(command), secret=secret).items()
    command = dict(op="hello")
    for bad in [dict(mode=-1), dict(mode=3), dict(mode=True), dict(mode="1"), dict(mode=1.5),
                dict(workspaceSeconds=0), dict(workspaceSeconds=15), dict(workspaceSeconds="10"),
                dict(viewToken=0), dict(viewToken=-1), dict(viewToken=2147483648), dict(viewToken=1.5),
                dict(viewToken=True), dict(viewToken="1"), dict(rotation=5), dict(mode=0, rotation=5),
                dict(mode=2, rotation=0), dict(mode=2, rotation=30)]:
        fields = dict(extended, **bad)
        run(*lan, "status", secret=secret, error="lan_failed")
    fields = dict(extended, firmware="99.0.0-dev")
    run(*lan, "status", secret=secret, error="wifi_firmware_required")
    for bad in [dict(op="lock"), dict(op="lock", locked=0), dict(op="lock", locked=True, extra=True),
                dict(op="preferences", lockFollow="true")]:
        run(*lan, json.dumps(bad), secret=secret, error="command_rejected")
    command = dict(op="hello")
    for bad in [dict(lockFollow=1), dict(locked="false"), dict(saveFailed=None), dict(resumeIntervals=[5,10,15]),
                dict(resumeIntervals=[0,5,10,15]), dict(resumeIntervals=[5,10,20,30]), dict(resumeIntervals=[5,10,15,"30"])]:
        fields = dict(extended, **bad)
        run(*lan, "status", secret=secret, error="lan_failed")
    fields = extended
    reply_size = 1025
    run(*lan, "status", secret=secret, error="lan_failed")
    mode = "font"
    run(*lan, *profile, secret=secret, error="sync_unconfirmed")
    mode = "stale"
    run(*lan, "75", secret=secret, error="sync_unconfirmed")
    mode = "view"
    run(*lan, '{"op":"view","rotation":30}', secret=secret)
    assert operations[-1] == "view"
    prefs = '{"op":"viewPrefs","target":2,"layout":2,"interval":10,"visible":3}'
    changed = run(*lan, prefs, secret=secret)
    assert changed["layouts"] == [0,2,1,1] and changed["intervals"][1] == 10 and changed["visible"][1] == 3
    assert changed["viewIndex"] == 1 and changed["viewCount"] == 2 and changed["duo"] and not changed["preview"]
    run(*lan, '{"op":"webPreview","enabled":false}', secret=secret)
    assert operations[-1] == "webPreview"
    mode = "save_error"
    run(*lan, prefs, secret=secret, error="settings_save_failed")
    mode = "view"
    run(*lan, '{"op":"forgetWifi"}', secret=secret, error="command_rejected")
    assert run("discover","auto","127.0.0.1")["device"] == device
    assert run("challenge",device,"127.0.0.1")["pairing"] == 119
    run("challenge","b"*32,"127.0.0.1",error="lan_failed")
    for mode, error in [("closed","pairing_busy"),("legacy","wifi_firmware_required"),("old","wifi_firmware_required"),("busy","pairing_busy"),("wrong","pairing_failed")]:
        run("challenge",device,"127.0.0.1",error=error)
    mode = "view"
    paired_lan = run("pair","auto","127.0.0.1",secret=b"163498\n")
    assert paired_lan["device"] == device and "ssidHex" not in paired_lan
    mode = "ok"
    agents = run(*lan, "agents", secret=secret)
    assert agents["agentPages"] == 2 and len(agents["frame"]) == 3 and agents["frame"][0].startswith("cursor|")
    assert operations[-2:] == ["agents", "agents"]
    run(*lan, '{"op":"view","workspace":2}', secret=secret)
    run(*lan, '{"op":"view","target":2,"viewStep":1}', secret=secret)
    server.shutdown()
    worker.join()

# Exercise the launcher with a stub, not a real helper or the desktop runtime.
with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    script = Path(__file__).resolve().parents[2] / "plugin/maintenance.sh"
    launcher = root / script.name
    launcher.write_bytes(script.read_bytes())
    stub = root / "omavibetv-helper"
    stub.write_text("#!/usr/bin/bash\nprintf '%s\\n' '{\"event\":\"complete\"}'\n")
    stub.chmod(0o700)
    launcher_env = dict(env, XDG_RUNTIME_DIR=work, XDG_STATE_HOME=str(root / "state"))

    def launch(*args, error=None):
        p = sp.run(["bash", launcher, *args], env=launcher_env, capture_output=True, timeout=3)
        assert not p.stderr
        assert json.loads(p.stdout) == (dict(event="complete") if error is None else dict(event="error", code=error))
        assert p.returncode == (0 if error is None else 1)

    usb_on = ["wifi-on", "/dev/ttyUSB0", device, "--confirm-wifi-on"]
    lan_off = [*lan, r'{"confirmed":true,"\u006fp":"wifi\u004fff"}']
    lan_forget = [*lan, '{"op":"forgetNetwork","confirmed":true}']
    for action in (usb_on, lan_off, lan_forget):
        launch(*action)
    launch("wifi-on", "/dev/ttyS0", device, "--confirm-wifi-on", error="invalid_port")
    launch(*usb_on[:-1], error="confirmation_required")
    log = root / "omavibetv/restore.jsonl"
    with log.with_suffix(".jsonl.lock").open("w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        for action in (usb_on, lan_off, lan_forget):
            launch(*action, error="port_busy")
        launch(*lan, '{"op":"view","rotation":30}')
    log.touch()
    for action in (usb_on, lan_off, lan_forget):
        launch(*action, error="port_busy")

if len(sys.argv) > 2:
    p = sp.run([sys.argv[2], "--http"], input=token + b"".join(frames), capture_output=True, timeout=5)
    assert not p.returncode and not p.stderr
    request = [b"204 75 1 1", b"200 75 1 1"]  # Discovery followed by authenticated control.
    assert p.stdout.splitlines() == [b"204 20 0 0", b"200 75 0 0", b"204 75 0 0", b"200 75 0 0", b"200 75 1 1"] + \
        request + request + [b"200 75 1 1"] + request * 2  # Weather, two Agents frames, two views.
    print("PASS: firmware parsed actual helper HTTP traffic")
print("PASS: USB provisioning and Wi-Fi controls, session privacy, discovery, brightness and automatic profile")
