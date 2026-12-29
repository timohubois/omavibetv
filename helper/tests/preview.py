"""Synthetic snapshots only. No desktop, telemetry collection or device."""
import base64
import json
import struct
import subprocess as sp
import sys
import zlib

helper, simulated = sys.argv[1:]
env = dict(TZ="UTC", XDG_CONFIG_HOME="/nonexistent", OMARCHY_LANGUAGE_FILE="/dev/null")
system = dict(kind="request", op="system", cpu=42, ram=27, temp=56, down=4000, up=-1)
weather = dict(kind="request", op="weather", place="Example", unit="C", now=-4, code=71,
               forecast="-9,1,71,-5,2,61,-2,7,0")
cards = ["cursor|Cursor|Pro|Monthly,30,61|Auto,82,3600", "local|Local||Today 120k|",
         "sample|Sample||Session,20,1,50|"]
base = dict(workspace=1, rotation=0, agentPage=1, agents=cards, agentAge=0, system=system,
            weather=weather, colors="123456aabbccFFFFFF778899", clock=0, hour12=False,
            font=0, signal=4, clockSet=False, layouts=[0]*4, intervals=[0,10,10,15],
            visible=[7,3,7,3], viewIndex=1)


def payload(**changes):
    return json.dumps(base | changes).encode() + b"\n"


def run(data, *args, exe=helper, error=None, date="dd MMM", titles=None):
    p = sp.run([exe, "preview", *args], env=dict(env, OMAVIBETV_CLOCK=date), input=data,
               capture_output=True, timeout=5)
    assert not p.stderr and len(p.stdout.splitlines()) == 1
    result = json.loads(p.stdout)
    if error:
        assert p.returncode > 0 and result == {"event": "error", "code": error}
        return
    assert not p.returncode and result.keys() == {"event", "png", "titles"} and result["event"] == "complete"
    assert 1 <= len(result["titles"]) <= 128 and all(0 < len(t) <= 48 for t in result["titles"])
    if titles is not None:
        assert result["titles"] == titles, result["titles"]
    png = base64.b64decode(result["png"], validate=True)
    assert png[:16] == b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR"
    assert struct.unpack_from(">IIBB", png, 16) == (480, 480, 8, 2)
    offset, compressed = 8, b""
    while offset < len(png):
        length, kind = struct.unpack_from(">I4s", png, offset)
        if kind == b"IDAT":
            compressed += png[offset+8:offset+8+length]
        offset += length + 12
    pixels = zlib.decompress(compressed)
    assert len(pixels) == 480 * (1 + 480 * 3)
    # The upper-left pixel is the background, quantized through firmware RGB565.
    assert pixels[1:4] == bytes([2 * 255 // 31, 13 * 255 // 63, 10 * 255 // 31])
    return pixels


def render(**changes):
    return run(payload(**changes))


overview, agents, stats, forecast = [render(workspace=i) for i in range(1, 5)]
assert len({overview, agents, stats, forecast}) == 4
for code in (0, 1, 2, 3, 45, 48, 51, 65, 71, 95, 98):
    # Current firmware acknowledges both forecast metadata fields together.
    day = dict(weather, code=code, weekday=4, night=False)
    night = dict(day, night=True)
    for workspace in (1, 4):
        options = dict(workspace=workspace, agents=[])
        assert (render(**options, weather=day) != render(**options, weather=night)) == (code in (0, 1, 2, 45, 48))
    assert render(workspace=4, viewIndex=2, weather=day) == render(workspace=4, viewIndex=2, weather=night)
full_weather = dict(weather, weekday=4, night=True)
assert render(workspace=4, viewIndex=2, weather=full_weather) != render(
    workspace=4, viewIndex=2, weather=dict(full_weather, weekday=5))
run(payload(weather=full_weather, viewCount=3),
    titles=["Cursor - Monthly", "Sample - Session", "Clock + Weather"])
run(payload(workspace=3, weather=full_weather, viewCount=2), titles=["CPU + Memory", "Download"])
run(payload(workspace=4, weather=full_weather, viewCount=2), titles=["Current weather", "Forecast"])
run(payload(weather=dict(full_weather, extra=True)), error="invalid_preview")
run(payload(weather=dict(full_weather, night=1)), error="invalid_preview")
assert run(payload(workspace=1, viewCount=4, viewIndex=4),
           titles=["Cursor - Monthly", "Sample - Session", "Clock + Weather", "Clock"]) == render(layouts=[1,0,0,0])
run(payload(workspace=3, viewCount=2), titles=["CPU + Memory", "Download"])
run(payload(workspace=3, viewCount=3), error="invalid_preview")
# Auto selects real renderings, not just a status label.
assert overview == render(layouts=[2,0,0,0]) != render(layouts=[1,0,0,0])
assert render(agents=[], weather=None) == render(layouts=[1,0,0,0], agents=[], weather=None)
assert stats == render(workspace=3, layouts=[0,0,2,0])
assert forecast == render(workspace=4, layouts=[0,0,0,2])
for wide in [dict(weather, place="Very Long Example City"), dict(weather, now=-15)]:
    assert render(workspace=4, weather=wide) == render(workspace=4, weather=wide, layouts=[0,0,0,1])
    assert render(workspace=4, weather=wide, viewIndex=2) != render(workspace=4, weather=wide)
long_model = ["summary|All agents||Top Very Long Model Name|Busiest 2024-12-25"]
assert render(workspace=2, agents=long_model) == render(workspace=2, agents=long_model, layouts=[0,1,0,0])
assert render(workspace=2, agents=long_model, viewIndex=2) != render(workspace=2, agents=long_model)
model = ["local|Inkling 2 Mini|Shared*|Status Running|Benchmark 23 tok/s",
         "local|Inkling 2 Mini|Shared*|Context 128K tokens|Memory 12 GiB"]
for face in range(3):
    def page(i, layout):
        return render(workspace=2, agents=model, viewIndex=i, layouts=[0,layout,0,0], font=face)
    assert page(1,0) == page(1,2) != page(2,0) == page(2,2)
    assert len({page(i,1) for i in range(1,5)}) == 4
    assert page(1,0) != page(1,1)
for layout in range(3):
    def filtered(rows, mask):
        return render(workspace=2, agents=["codex|Codex|Plus|" + rows], visible=[7,mask,7,3], layouts=[0,layout,0,0])
    mixed = "Weekly,50,-1|Balance $12.50"
    assert filtered(mixed,1) == filtered("Weekly,50,-1|",3)
    assert filtered(mixed,2) == filtered("Balance $12.50|",3)
for left in (11, 10, 1, 0):
    card = [f"codex|Codex||5h,{left},120,36|"]
    for space in (1, 2):
        def sample(urgent):
            return render(workspace=space, agents=card, layouts=[2,0,0,0], colors=base["colors"]+urgent)
        assert (sample("fa789a") != sample("ffffff")) == (left <= 10)
assert render(workspace=3, system=dict(system, cpu=99)) != stats
assert render(workspace=4, weather=dict(weather, now=12)) != forecast
assert render(workspace=3, font=2) != stats != render(workspace=3, signal=0)
details = ["summary|All agents||Week 14.5K tokens|Today 1.5K tokens",
           "summary|All agents||Today 38 prompts|Today 6 sessions",
           "summary|All agents||Top Opus 4.8|Busiest 2024-12-25",
           "openrouter|OpenRouter||Balance $35.50|"]
for face in range(3):
    assert len({render(workspace=2, agents=[card], font=face) for card in details}) == len(details)
assert render(workspace=2, agentAge=1) != agents
assert render(workspace=2, viewIndex=2) != agents
assert render(workspace=2, layouts=[0,1,0,0]) != agents
assert render(workspace=4, visible=[7,3,7,2]) != forecast
assert render(workspace=1, intervals=[5,10,10,15], agentAge=6) == overview
assert render(workspace=2, agents=cards[:1]*64, viewIndex=128, layouts=[0,1,0,0])
assert render(workspace=2, viewIndex=2, rotation=5) != render(workspace=2, rotation=5)
assert render(workspace=2, agents=cards[:1] * 64, agentPage=32, viewIndex=64, agentAge=89)
assert render(agentAge=90) == render(agents=[], agentPage=0) != overview
assert render(agents=[], weather=None, system=None, agentPage=0) != overview
assert render(clockSet=True, clock=12) != render(clockSet=True, clock=24) != overview
assert run(payload(clockSet=True), date="yyyy-MM-dd") != run(payload(clockSet=True), date="MMM dd")

for bad in [dict(workspace=2, agents=[]), dict(workspace=2, agentAge=90), dict(workspace=3, system=None),
            dict(workspace=4, weather=None), dict(workspace=2, viewIndex=5), dict(viewIndex=0),
            dict(layouts=[1]), dict(intervals=[0,10,11,15]), dict(visible=[1,4,7,3]), dict(agentPage=33),
            dict(agentAge=-1), dict(agentAge=1.5), dict(agentAge=91), dict(agents=cards[:1] * 65),
            dict(agents=[42]), dict(agents=["fake|Fake||account@example|"]), dict(agents=["malformed"]),
            dict(system=weather), dict(system=dict(system, cpu=101)), dict(system=dict(system, extra=True)),
            dict(weather=dict(weather, weekday=7)), dict(weather=dict(weather, forecast="0")), dict(weather=dict(weather, place="bad\0name")),
            dict(colors="1" * 23 + "x"), dict(colors="0" * 29 + "x"), dict(colors="123456"), dict(clock=23), dict(hour12=0),
            dict(clockSet=1), dict(font=3), dict(signal=5), dict(rotation=11), dict(workspace=0),
            dict(workspace=2**64-1), dict(pairCode=123456)]:
    run(payload(**bad), error="invalid_preview")
for bad in [b"", b"{}\n", b"[" * 8000 + b"]" * 8000 + b"\n", payload()[:-1], payload() + payload(),
            payload()[:-1] + b"\0x\n", b" " * 16384 + payload()]:
    run(bad, error="invalid_preview")
run(payload(), "extra", error="usage")
run(payload(), exe=simulated, error="usage")
for stdin, stdout in [(sp.DEVNULL, sp.PIPE), (sp.PIPE, sp.DEVNULL)]:
    p = sp.run([helper, "preview"], env=env, stdin=stdin, stdout=stdout, stderr=sp.PIPE, timeout=5)
    assert p.returncode == 1 and not p.stderr
    if stdout == sp.PIPE:
        assert json.loads(p.stdout) == {"event": "error", "code": "private_pipe_required"}
print("PASS: firmware previews, replay, expiry, private pipes and invalid snapshots")
