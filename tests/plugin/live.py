"""Fake helper for live.qml. No network, USB, credentials or desktop data."""
import json
from pathlib import Path
import os
import re
import sys
import time

op, *args = sys.argv[1:]
device = '0123456789abcdef0123456789abcdef'
ip = '192.168.1.50'
token = 'ab' * 32
code = '0' + '12345'
assert token not in str(args) and code not in args
phase = os.environ['TV_LIVE_TEST']
path = Path(phase + '-state.json' if phase in ('updates', 'wifi-controls') else 'live-state.json')
state = json.loads(path.read_text()) if path.exists() else dict(
    workspace=1, mode=0, workspaceSeconds=10, rotation=0, power=True, available=1, brightness=47,
    lockFollow=True, locked=False, saveFailed=False,
    viewIndex=1, viewCount=1, viewKind=0, duo=False, preview=False,
    webRequest=0, webSession=False, sessionPreview=False,
    layouts=[0, 0, 0, 0], intervals=[0, 15, 10, 15], visible=[7, 3, 7, 3],
    resumeIntervals=[10, 15, 10, 15],
    follow=True, clock=0, fontOverride=-1, phone=True, desktop=True, pairing=0)


def error(name):
    print(json.dumps(dict(event='error', code=name)))
    sys.exit(1)


def save_state():
    # Detection and storage probes can overlap a LAN reply. They must never
    # see a partial JSON file or write their old snapshot over a newer one.
    draft = path.with_suffix('.tmp')
    draft.write_text(json.dumps(state))
    draft.replace(path)


def reply(**values):
    if op in ('lan', 'pair'):
        save_state()
    print(json.dumps(dict(event='complete', **values)))
    sys.exit(0)


if phase == 'wifi-controls':
    if op == 'vault-status':
        reply(available=True, saved=False)
    if op == 'wifi-on':
        assert args == ['/dev/ttyUSB7', device, '--confirm-wifi-on']
        if not Path('wake-failed').exists():
            Path('wake-failed').touch()
            error('wifi_unavailable')
        Path('paused').unlink()
        reply(device=device, ip=ip, wifiSaved=True)
    if op == 'lan':
        if Path('paused').exists():
            error('lan_failed')
        state['ssidHex'] = 'Studio & Café'.encode().hex()

if phase == 'updates':
    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    scenario = runtime / 'ota-case'
    ota_case = scenario.read_text() if scenario.exists() else ''
    target = re.search(r"^const omaSha256 = '([a-f0-9]{64})'", Path('Protocol.js').read_text(), re.M)[1]
    source = 'd' * 64
    pending_ota = runtime / 'uploading'
    if op in ('ota-code', 'ota'):
        ota_code = '0123456789ABCDEFGHJK'
        assert ota_code not in str(args) and token not in str(args)
        expected = [device, ip, source, target, './omavibetv.bin']
        log_path = runtime / 'ota-actions'
        if op == 'ota':
            assert ota_case in ('unconfirmed', 'done')
            assert log_path.read_text().splitlines().count('ota') == (ota_case == 'done')
        with log_path.open('a') as log:
            print(op, file=log)
        if op == 'ota-code':
            assert args == expected and sys.stdin.read() == token + '\n'
            if ota_case == 'delayed':
                time.sleep(0.35)
            if ota_case == 'recovery':
                error('ota_recovery')
            reply(operation=op, device=device)
        assert args == expected + ['--confirm-ota']
        assert sys.stdin.read() == token + '\n' + ota_code + '\n'
        pending_ota.touch()
        try:
            time.sleep(0.35)
            if ota_case == 'unconfirmed':
                error('ota_unconfirmed')
            (runtime / 'flashed').touch()
            reply(operation=op, device=device, applicationSha256=target)
        finally:
            pending_ota.unlink()
    if op == 'vault-status':
        reply(available=True, saved=False)
    if op == 'lan':
        assert not pending_ota.exists()  # No concurrent authenticated requests.
        if (runtime / 'flashed').exists():
            state.update(ota='current', applicationSha256=target)
        elif ota_case == 'usb':
            state.update(ota='usb')
        elif ota_case:
            state.update(ota='available', applicationSha256='<!malformed>' if ota_case == 'invalid' else source)


if op == 'preview':
    inputs = json.load(sys.stdin)
    assert set(inputs) == {'workspace', 'rotation', 'agentPage', 'agents', 'agentAge', 'system',
                           'weather', 'colors', 'clock', 'hour12', 'font', 'signal', 'clockSet',
                           'layouts', 'intervals', 'visible', 'viewIndex', 'viewCount'}
    # Synthetic PNG for exercising the real renderer lifecycle without a
    # built helper. The markup-shaped System label must use numbered fallback.
    titles = [['Clock'], ['Codex', 'Cursor - Monthly', 'Grok', 'Codex #2', 'Local'],
              ['<img src="untrusted">', 'Network'], ['Current']][inputs['workspace'] - 1]
    reply(png='iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=',
          titles=titles)
if op == 'detect':
    ports = ['/dev/ttyUSB7'] if phase in ('restore', 'wifi-controls') else []
    reply(candidates=ports, pending=[], recoverable=[], usbInstall=True, usbRestore=True,
          recoveryReady=True, recoveryKeys=[f"{device}-{'c' * 64}-1.0.0"], recoveryByDevice={})
if op == 'discover':
    if os.environ['TV_LIVE_TEST'] != 'opt-in' and not Path('verified').exists():
        error('lan_failed')
    reply(device=device, ip=ip, challenge=True, supported=True)
if op == 'challenge':
    assert args == [device, ip]
    reply(device=device, ip=ip, challenge=True, pairing=119)
# Test real private pipes and encrypted persistence in the isolated state
# directory when a release helper is supplied. Never give it LAN or USB work.
if op in ('vault-status', 'remember', 'recall', 'forget-token'):
    if op == 'vault-status' and os.environ['TV_LIVE_TEST'] == 'forgotten':
        reply(available=False, saved=False)
    if op in ('remember', 'forget-token') and not Path(op + '-attempted').exists():
        Path(op + '-attempted').touch()
        error('vault_unavailable')
    helper = os.environ.get('TV_VAULT_HELPER')
    if helper:
        os.execv(helper, [helper, op, *args])
    if op == 'vault-status':
        reply(available=True, saved=Path('remembered').exists())
if op == 'info':
    error('port_busy')
if op == 'sync':
    Path('verified').touch()
    assert args[:2] == ['/dev/ttyUSB7', device]
    reply(device=device, product='omavibetv', board='esp8266-smalltv-st7789', flashBytes=4194304,
          firmware='1.0.0', freeHeap=33576, synced=True, brightness=int(args[2]), wifiSaved=True,
          applicationSha256='e6a7be5289674969aa9f839f588c7b05fc0b9d1fc139d970acb79633339a95c3')
if op == 'pair':
    assert args == [device, ip]
    assert sys.stdin.read() == code + '\n'
    state['desktop'] = True
    reply(device=device, ip=ip, token=token, brightness=47)
if op == 'remember':
    assert args == [device, ip, '--confirm-save'] and sys.stdin.read() == token + '\n'
    Path('remembered').touch()
    reply(device=device)
if op == 'recall':
    assert not args
    reply(device=device, ip=ip, token=token, brightness=47)
if op == 'forget-token':
    assert not args
    Path('remembered').unlink()
    reply()
if op == 'forget-wifi':
    assert args == ['/dev/ttyUSB7', device, '--confirm-forget']
    reply(device=device)
assert op == 'lan' and args[0] == device and sys.stdin.read() == token + '\n'
action = args[2]
if phase == 'reconnect':
    if args[1] == ip:
        error('lan_failed')  # Old address unreachable, no mDNS.
    if args[1] == '192.168.1.51':
        assert action == 'status'
        reply(device='9' * 32, ip=args[1], brightness=47)
    assert args[1] == '192.168.1.52'
    ip = args[1]
    with Path('reconnect-actions').open('a') as log:
        print(action, file=log)
else:
    assert args[1] == ip
if phase == 'forgotten' and not state['desktop']:
    error('access_revoked')
automatic = action == "weather-auto"
if automatic:
    grants = json.loads((Path(os.environ["XDG_STATE_HOME"]) / "omavibetv/sharing.json").read_text())[device]
    assert grants["autoLocation"] and "weather" in grants["shared"] and grants["device"] == device
    action = "weather"
palette = 'e8f0f0484c68484c681864f0d00c38' if os.getenv("TV_TEST_THEME") == "catppuccin-latte" else '181824a8b0d0c0c8f078a0f0f07488'
extra = dict(signal=4, clockSet=True)
bits = {'system': 4, 'weather': 8, 'agents': 2}


def view_token(workspace):
    return workspace * 100 + 10 * state['layouts'][workspace - 1] + state['visible'][workspace - 1]


if action in bits:
    if action == 'agents':
        if not Path('asked-agents').exists():
            Path('asked-agents').touch()
            error('data_unavailable')
        state.update(agentPages=3, agentPage=1)
        extra['frame'] = ['codex|Codex|Plus|5h,68,8050|7d,81,335100', 'cursor|Cursor|Pro|Monthly,40,52000|',
                          'grok|Grok||Daily,45,2400|', 'codex|Codex #2||5h,32,3600|', 'local|Local||Today 120k|']
    elif action == 'system':
        extra['frame'] = dict(kind='request',op=action,cpu=24,ram=58,temp=52,down=3800,up=684)
    else:
        assert automatic
        delay = Path(os.environ["XDG_RUNTIME_DIR"]) / "weather-delay"
        if delay.exists() and delay.read_text() == "start":
            import signal
            def cancel(*_):
                delay.write_text("cancelled")
                sys.exit(0)
            signal.signal(signal.SIGTERM, cancel)
            delay.write_text("collecting")
            time.sleep(3)
            delay.write_text("sent")
        pin = Path.home() / ".local/state/omarchy/settings/weather.json"
        if not Path('asked-weather').exists():
            Path('asked-weather').touch()
            state['available'] &= ~bits[action]
            save_state()
            error('data_unavailable')
        place = json.loads(pin.read_text())['name'] if pin.exists() else 'Detected'
        extra['frame'] = dict(kind='request', op=action, place=place, unit='C', now=4, code=2,
                              forecast='1,6,2,-2,3,61,0,4,0', weekday=4, night=True)
    state['available'] |= bits[action]
elif action.startswith('{'):
    payload = json.loads(action)
    name = payload.pop('op')
    if (name == 'viewPrefs' or (name == 'webPreview' and 'client' not in payload)
            or (name == 'view' and 'page' in payload and 'mode' not in payload)):
        with Path('view-actions').open('a') as log:
            print(name, file=log)
    if name in bits:
        assert payload == {'clear': True}
        state['available'] &= ~bits[name]
        if name == 'agents':
            state.update(agentPages=0, agentPage=0)
    elif name == 'view':
        if 'viewStep' in payload:
            assert state['workspace'] == 2 and payload == {'target': 2, 'viewStep': 1}
            state['viewIndex'] += 1
        elif 'step' in payload:
            assert payload == {'step': -1}
            state.update(workspace=1, viewIndex=1)
        elif 'page' in payload:
            target = payload.pop('target')
            page = payload.pop('page')
            assert type(page) is int and 1 <= page <= 128
            if payload.pop('viewToken') != view_token(target):
                error('command_rejected')
            assert state['available'] & (1 << (target - 1))
            if payload:
                mode = payload.pop('mode')
                assert mode in (0, 1, 2)
                if 'seconds' in payload:
                    seconds = payload.pop('seconds')
                    if mode == 1:
                        assert seconds in (5, 10, 15, 30)
                        state['resumeIntervals'][target - 1] = seconds
                        if state['intervals'][target - 1]:
                            state['intervals'][target - 1] = seconds
                    else:
                        assert mode == 2 and seconds in (5, 10, 30, 60)
                        if seconds == 60:
                            error('command_rejected')
                        state['workspaceSeconds'] = seconds
                state.update(mode=mode, rotation=state['workspaceSeconds'] if mode == 2 else 0)
            assert not payload
            state.update(workspace=target, viewIndex=page)
        else:
            assert set(payload) in ({'power'}, {'workspace'})
            if 'workspace' in payload:
                assert state['available'] & (1 << (payload['workspace'] - 1))
                state.update(viewIndex=1)
            state.update(payload)
    elif name == 'viewPrefs':
        assert not state['pairing']
        if payload['target'] == 4:
            assert not state['available'] & 8
            if payload['visible'] == 3:
                assert payload == dict(target=4, layout=1, interval=15, visible=3)
                # Hold the reply until the panel has edited again, even on a slow render.
                edited = Path(os.environ['XDG_RUNTIME_DIR']) / 'edited-during-save'
                deadline = time.monotonic() + 3
                while not edited.exists():
                    assert time.monotonic() < deadline
                    time.sleep(0.01)
            else:
                assert payload == dict(target=4, layout=1, interval=15, visible=1)
                if not Path('save-failed').exists():
                    Path('save-failed').touch()
                    error('settings_save_failed')
        elif payload['layout'] == 0:
            assert state['workspace'] == 2 and state['viewIndex'] == 3 and state['mode'] == 2
            assert payload == dict(target=2, layout=0, interval=0 if state['intervals'][1] else 5, visible=3)
        else:
            assert payload == dict(target=2, layout=2, interval=5, visible=3)
            assert state['workspace'] == 3
        index = payload['target'] - 1
        for key in ('layout', 'interval'):
            state[key + 's'][index] = payload[key]
        state['visible'][index] = payload['visible']
        if payload['interval']:
            state['resumeIntervals'][index] = payload['interval']
    elif name == 'webSession':
        assert not state['pairing'] and not state['webSession'] and state['webRequest']
        assert set(payload) == {'request', 'allow'} and payload['request'] == state['webRequest']
        assert type(payload['allow']) is bool
        if payload['request'] == 333333:  # Expired just before the click reached the TV.
            state['webRequest'] = 444444
            save_state()
            error('command_rejected')
        state.update(webRequest=0, webSession=payload['allow'], sessionPreview=False)
    elif name == 'webPreview' and 'client' in payload:
        assert state['webSession'] and not state['pairing']
        assert payload == {'client': 'session', 'enabled': not state['sessionPreview']}
        state['sessionPreview'] = payload['enabled']
    elif name == 'webPreview':
        assert state['phone'] and not state['pairing']
        assert payload == {'enabled': not state['preview']}
        state['preview'] = payload['enabled']
    elif name in ('wifiOff', 'forgetNetwork'):
        assert phase == 'wifi-controls' and payload == {'confirmed': True}
        if name == 'wifiOff':
            Path('paused').touch()
        elif not Path('lost-ack').exists():
            Path('lost-ack').touch()
            reply(device='0' * 32, wifiAction=name)
        reply(device=device, wifiAction=name)
    elif name == 'otaCancel':
        assert phase == 'updates' and not payload
        if ota_case == 'delayed':
            (runtime / 'cancelled-code').touch()
    elif name == 'lock':
        assert state['desktop'] and state['lockFollow']
        assert set(payload) == {'locked'} and type(payload['locked']) is bool
        with (Path(os.environ['XDG_RUNTIME_DIR']) / 'lock-actions').open('a') as log:
            log.write('1' if payload['locked'] else '0')
        state['locked'] = payload['locked']
    elif name == 'preferences':
        assert 'save' not in payload
        if 'lockFollow' in payload:
            assert payload == {'lockFollow': not state['lockFollow']}
            state['locked'] = False
        state.update(payload)
        if 'clock' in payload:
            state['saveFailed'] = payload['clock'] == 12
        if state['follow']:
            state.pop('colors', None)
    elif name == 'allow':
        if payload['client'] == 'phone':
            extra.update(browserCode=123456, pairDesktop=False)
        state['pairing'] = {'phone': 120, 'cancel': 0}[payload['client']]
    elif name == 'revoke' and payload == {'client': 'session'}:
        assert state['webSession']
        state.update(webSession=False, sessionPreview=False)
    elif name == 'revoke':
        assert payload['client'] in ('desktop', 'phone')
        state[payload['client']] = False
        state['preview'] = False
        if phase == 'forgotten' and payload['client'] == 'desktop':
            save_state()
            error('lan_failed')
    else:
        raise AssertionError('unexpected command')
elif action.isdigit():
    state['brightness'] = int(action)
else:
    assert action in ('status', '--sync')
    browser = Path(os.environ['XDG_RUNTIME_DIR']) / 'browser-request'
    if action == 'status' and browser.exists():
        state.update(webRequest=int(browser.read_text()), webSession=False, sessionPreview=False)
        browser.unlink()
    if action == '--sync':
        assert os.environ["OMAVIBETV_URGENT"] == "#e84962"
# Match the preview renderer's first views for the synthetic frames above.
summaries = (2 if state['available'] & 2 else 0) + bool(state['available'] & 8)
state['viewCount'] = [max(1, summaries), 5, 2, 1][state['workspace'] - 1]
summary = state['workspace'] == 1 and summaries > 0
state['viewKind'] = (1 if state['available'] & 2 else 2) if summary else 0
state['duo'] = summary or state['workspace'] == 3 or (state['workspace'] == 2 and state['viewIndex'] == 1)
if 'colors' not in state:
    extra['colors'] = palette
extra['font'] = max(0, state['fontOverride'])
extra['hour12'] = state['clock'] != 24
state['viewToken'] = view_token(state['workspace'])
reply(device=device, ip=ip, firmware='1.0.0', **state, **extra)
