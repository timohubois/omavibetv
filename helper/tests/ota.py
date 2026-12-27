"""Exercise the OTA client against a loopback TV and synthetic recovery files."""
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
import socketserver
import subprocess as sp
import sys
import tempfile
import threading

from stock import fixture, package


def suite(helper, verify_timeout=False):
    sha = lambda data: hashlib.sha256(data).hexdigest()
    device = sha(bytes.fromhex("18fe34123456"))[:32]
    other = "b" * 32
    token = b"75" * 32
    code = b"01ABCDEFGHJKMNPQRSTV"
    auth = token + b"\n"
    secret = auth + code + b"\n"
    fixtures = fixture()

    def image(size):
        boot = fixtures[0][1][:4096]
        header = bytes.fromhex("e9050240c000104010102040b0000900") + size.to_bytes(4, "little") + bytes(4)
        return boot + header + b"X" * (size - len(boot) - len(header))

    header = (Path(__file__).resolve().parents[1] / "src" / "maintenance.hpp").read_text()
    current_size = int(re.search(r"\bomaSize\s*=\s*(\d+);", header)[1])
    raw = image(current_size)
    target, source, another_source = map(sha, (raw, image(646128), image(643728)))
    mac = hmac.new(code, (source + target).encode(), hashlib.sha256).hexdigest().encode()
    confirmation = "--confirm-ota"
    hello = dict(device=device, firmware="1.0.0", brightness=75, clockSet=True, desktop=True,
                 wifiSaved=True, locked=False, pairing=0, pairDesktop=False, setup=False, power=True,
                 saveFailed=False, webRequest=0, rotation=0, mode=1, workspaceSeconds=10,
                 viewToken=1, lockFollow=True, resumeIntervals=[5, 10, 15, 30], appSha256=source)

    class Display(socketserver.StreamRequestHandler):
        def handle(self):
            self.connection.settimeout(4)
            head = self.rfile.readline()
            headers = {}
            while (line := self.rfile.readline()) not in (b"\r\n", b""):
                name, value = line.split(b":", 1)
                headers[name.lower()] = value.strip()
            body = self.rfile.read(int(headers.get(b"content-length", 0)))
            tv = self.server
            status = 200
            if head == b"GET /api/v1/info HTTP/1.1\r\n":
                assert b"authorization" not in headers
                tv.calls.append("info")
                public_id = (other if tv.mode == "public-swap" or
                             (tv.mode == "confirmed" and tv.uploaded and tv.calls.count("info") == 2)
                             else device)
                data = dict(product="omavibetv", api=1, device=public_id)
            elif head == b"POST /api/v1/control HTTP/1.1\r\n":
                assert headers[b"authorization"] == b"Bearer " + token
                assert headers[b"content-type"] == b"application/json" and token not in body and code not in body
                request = json.loads(body)
                op = request.pop("op")
                assert request == {"kind": "request"}
                tv.calls.append(op)
                if op == "hello":
                    data = tv.hello.copy()
                    if tv.after_hello:
                        tv.after_hello()
                    if tv.mode == "unauthorized":
                        status = 401
                    if tv.uploaded:
                        if tv.mode == "confirmed" and tv.calls.count("hello") == 3:
                            data.update(device=other, appSha256=target)
                        elif tv.mode != "unconfirmed" and (tv.mode != "confirmed" or tv.calls.count("hello") >= 4):
                            data.update(appSha256=target)
                else:
                    assert op == "otaCode"
                    data = dict(device=device, otaCode=True, physicalCode=code.decode(), token=token.decode())
                    if tv.mode == "wrong-code-response":
                        data["otaCode"] = 1  # A non-boolean success must not be accepted.
            else:
                assert head == b"POST /api/v1/update HTTP/1.1\r\n"
                assert headers[b"authorization"] == b"Bearer " + token
                assert headers[b"content-type"] == b"application/octet-stream"
                assert b"expect" not in headers and b"transfer-encoding" not in headers
                assert int(headers[b"content-length"]) == len(body) == len(raw) + 128
                assert body[:64] == target.encode() and body[128:] == raw
                assert code not in body and token not in body
                tv.calls.append("update")
                if tv.mode == "wrong-code":
                    assert body[64:128] != mac
                    status, data = 403, {}
                else:
                    assert body[64:128] == mac
                    tv.uploaded = True
                    if tv.mode == "lost-ack":
                        return  # Complete request, no response: the client must verify, not replay.
                    data = dict(device=device, staged=True)
                    if tv.mode == "wrong-update-response":
                        data["device"] = other
            payload = json.dumps(data).encode()
            self.wfile.write(f"HTTP/1.1 {status} Response\r\nConnection: close\r\nContent-Length: {len(payload)}\r\n\r\n".encode() + payload)

    with tempfile.TemporaryDirectory() as work, socketserver.TCPServer(("127.0.0.1", 0), Display) as tv:
        worker = threading.Thread(target=tv.serve_forever, daemon=True)
        worker.start()
        try:
            work = Path(work)
            state = work / "state"
            env = dict(os.environ, XDG_STATE_HOME=str(state), TEST_PORT=str(tv.server_address[1]),
                       http_proxy="http://127.0.0.1:1", no_proxy="")
            recovery = state / "omavibetv" / "recovery"
            for directory in (state, state / "omavibetv", recovery):
                directory.mkdir(mode=0o700)
            backup = recovery / "omavibetv-stock-1.0.50.zip"
            stem = f"{device}-{sha(fixtures[0][1])}-{sha(fixtures[1][1])}"
            receipt = recovery / f"{stem}.installed"
            pending = recovery / f"{stem}.pending"
            app = work / "omavibetv.bin"
            app.write_bytes(raw)
            base = [device, "127.0.0.1", source.upper(), target.upper(), app]

            def run(op, *args, stdin=secret, error=None, calls=(), fd=None, timeout=9):
                tv.calls = []
                tv.uploaded = False
                proc = sp.run([helper, op, *args], env=env, stdin=fd, input=stdin,
                              capture_output=True, timeout=timeout)
                assert not proc.stderr and all(s not in proc.stdout for s in (token, code, mac))
                result = json.loads(proc.stdout)
                if error:
                    assert proc.returncode and result == {"event": "error", "code": error}, result
                else:
                    assert not proc.returncode and result["event"] == "complete", result
                if calls is not None:
                    assert tv.calls == list(calls), tv.calls
                return result

            tv.mode, tv.hello, tv.after_hello = "ok", hello.copy(), None
            lan = [device, "127.0.0.1", "status"]
            for digest, expected in ((None, "usb"), (source.upper(), "available"), (target, "current"), ("e" * 64, "unknown")):
                tv.hello = dict(hello, appSha256=digest)
                if digest is None:
                    del tv.hello["appSha256"]
                result = run("lan", *lan, stdin=auth, calls=("info", "hello"))
                assert result["ota"] == expected and result.get("applicationSha256") == (digest and digest.lower())
            tv.hello = dict(hello, firmware="9.9.9", appSha256="e" * 64)
            assert run("lan", *lan, stdin=auth, calls=("info", "hello"))["ota"] == "unknown"
            for bad in (False, None, "g" * 64, "a" * 63, token.decode()):
                tv.hello = dict(hello, appSha256=bad)
                run("lan", *lan, stdin=auth, error="lan_failed", calls=("info", "hello"))
            tv.hello = hello.copy()

            run("ota", *base, error="confirmation_required")
            run("ota", *base, "--confirm", error="confirmation_required")
            run("ota", *base, confirmation, stdin=b"bad-token\n" + code + b"\n", error="private_pipe_required")
            for bad in (code.lower(), b"I" * 20, code[:-1], code + b"\x00", code + b"\r", code + b"\nextra"):
                run("ota", *base, confirmation, stdin=auth + bad + b"\n", error="ota_failed")
            with tempfile.TemporaryFile() as nonpipe:
                nonpipe.write(auth)
                nonpipe.seek(0)
                run("ota-code", *base, stdin=None, fd=nonpipe, error="private_pipe_required")
            run("ota", *base[:2], "d" * 64, target, app, confirmation, error="ota_failed")
            run("ota", *base[:3], another_source, app, confirmation, error="ota_failed")
            run("ota", *base[:2], target, target, app, confirmation, error="ota_failed")

            run("ota-code", *base, stdin=auth, error="ota_recovery")
            package(backup, fixtures).chmod(0o600)
            pending.mkdir(mode=0o700)
            run("ota-code", *base, stdin=auth, error="ota_recovery")
            pending.rename(receipt)
            pending.mkdir(mode=0o700)
            run("ota-code", *base, stdin=auth, error="ota_recovery")
            pending.rmdir()
            backup.chmod(0o644)
            run("ota-code", *base, stdin=auth, error="ota_recovery")
            backup.chmod(0o600)
            app.write_bytes(raw[:-1] + b"!")
            run("ota-code", *base, stdin=auth, error="unapproved_image")
            app.write_bytes(raw)

            tv.mode = "public-swap"
            run("ota-code", *base, stdin=auth, error="lan_failed", calls=("info",))
            tv.mode = "unauthorized"
            run("ota-code", *base, stdin=auth, error="access_revoked", calls=("info", "hello"))
            tv.mode = "ok"
            for fields in (dict(device=other), dict(appSha256=another_source), dict(appSha256=target), dict(desktop=False),
                           dict(wifiSaved=False), dict(locked=True), dict(setup=True), dict(pairing=30),
                           dict(pairing=False), dict(saveFailed=True), dict(webRequest=123456), dict(power=False)):
                tv.hello = dict(hello, **fields)
                run("ota-code", *base, stdin=auth, error="ota_failed", calls=("info", "hello"))
            run("ota", *base, confirmation, error="ota_failed", calls=("info", "hello"))  # Still powered off.
            tv.hello = dict(hello, firmware="irrelevant")
            tv.hello.pop("appSha256")
            run("ota-code", *base, stdin=auth, error="ota_failed", calls=("info", "hello"))
            tv.hello["appSha256"] = source
            tv.after_hello = lambda: receipt.rename(pending)
            run("ota", *base, confirmation, error="ota_recovery", calls=("info", "hello"))
            tv.after_hello = None
            pending.rename(receipt)
            tv.mode = "wrong-code-response"
            run("ota-code", *base, stdin=auth, error="ota_failed", calls=("info", "hello", "otaCode"))
            tv.mode = "ok"
            code_result = run("ota-code", *base, stdin=auth, calls=("info", "hello", "otaCode"))
            assert code_result == dict(event="complete", operation="ota-code", device=device)
            tv.mode = "wrong-code"
            run("ota", *base, confirmation, stdin=auth + b"0" * 20 + b"\n", error="ota_failed",
                calls=("info", "hello", "update"))
            tv.mode = "confirmed"
            result = run("ota", *base, confirmation,
                         calls=("info", "hello", "update", "info", "info", "hello", "info", "hello", "info", "hello"))
            assert result == dict(event="complete", operation="ota", device=device, applicationSha256=target)
            for tv.mode in ("lost-ack", "wrong-update-response"):
                assert run("ota", *base, confirmation,
                           calls=("info", "hello", "update", "info", "hello")) == result
            if verify_timeout:
                tv.mode = "unconfirmed"
                run("ota", *base, confirmation, error="ota_unconfirmed", calls=None, timeout=56)
                assert tv.calls.count("update") == 1 and tv.calls.count("hello") > 2
        finally:
            tv.shutdown()
            worker.join()
    print("PASS: pinned OTA preflight, exact binary upload, and authenticated reboot without replay")


if __name__ == "__main__":
    suite(sys.argv[1], verify_timeout="--verify-timeout" in sys.argv[2:])
