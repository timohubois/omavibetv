"""Build the display and preview masks without importing branded art."""
import gzip
import json
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, features


# Order is the persisted Font ID. UI symbols never depend on the text face.
FONTS = [
    '/usr/share/fonts/TTF/JetBrainsMonoNerdFont-Regular.ttf',
    '/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf',
    '/usr/share/fonts/liberation/LiberationMono-Regular.ttf',
]


# Visible cap height -> nominal font sizes, in FONTS order. Measure each face
# at the requested density; nominal sizes alone give visibly different baselines.
CAPS = {12: (16, 15, 18), 16: (21, 21, 23), 24: (33, 32, 36), 40: (54, 54, 59)}


def load_font(path, size):
    return ImageFont.truetype(path, size, layout_engine=ImageFont.Layout.RAQM)


def letters(chars, cap, width, height, baseline, scale):
    for face, size in zip(FONTS, CAPS[cap], strict=True):
        font = load_font(face, size * scale)
        ref = '0' if cap >= 24 else 'H'
        ratio = cap * scale / -font.getbbox(ref, anchor='ls')[1]
        h = round(120 * scale * ratio)
        w = round(100 * scale * min(ratio, (width - 2) * scale / font.getlength('0')))
        for char in chars:
            raw = Image.new('L', (100 * scale, 120 * scale))
            ImageDraw.Draw(raw).text((50 * scale, 80 * scale), char, 255, font=font, anchor='ms')
            raw = raw.resize((w, h), Image.Resampling.LANCZOS)
            mask = Image.new('L', (width * scale, height * scale))
            # Fit tall punctuation without moving ordinary glyphs off their baseline.
            _, top, _, bottom = raw.getbbox() or (0, 0, 0, 0)
            y = max(-top, min(baseline * scale - round(80 * scale * ratio), mask.height - bottom))
            mask.paste(raw, ((mask.width - w) // 2, y))
            yield mask


# These are text abbreviations, not outlines from the provider logo files.
# Keep the keys stable for telemetry. New providers use the robot fallback.
marks = {
    'agy': 'AG', 'claude': 'CL', 'codex': 'CX', 'copilot': 'CP', 'cursor': 'CU',
    'deepseek': 'DS', 'devin': 'DV', 'fireworks': 'FW', 'grok': 'GK', 'grokbot': 'GB',
    'hermes': 'HE', 'kimchi': 'KC', 'kimi': 'KM', 'local': None, 'minimax': 'MM',
    'muse': 'MU', 'ollama': 'OL', 'opencode': 'OC', 'openrouter': 'OR',
    'qwen': 'QW', 'synthetic': 'SY', 'vibe': 'VB', 'zai': 'ZA',
}


# Omarchy Weather's Open-Meteo glyphs in display.cpp Icon order.
# Clear, partly cloudy, overcast, fog, rain, snow, storm; night: clear, partly cloudy, fog.
weather = '\ue30d\ue302\ue33d\ue313\ue318\ue31a\ue31d\ue32b\ue32e\ue346'


def symbols(chars, sizes, width):
    font = load_font(FONTS[0], 160)
    for char, size in zip(chars, sizes, strict=True):
        mask = Image.new('L', (400, 400))
        ImageDraw.Draw(mask).text((200, 200), char, 255, font=font, anchor='mm')
        assert mask.getbbox(), 'Missing icon'
        mask = mask.crop(mask.getbbox())
        mask.thumbnail((size, size), Image.Resampling.LANCZOS)
        slot = Image.new('L', (width, width))
        slot.paste(mask, (width // 2 - mask.width // 2, width // 2 - mask.height // 2))
        yield slot


def icons(scale):
    # TV, active workspace, laptop, USB, offline, Wi-Fi, down/up, weather and fallback.
    yield from symbols('\U000f07f4󱓻󰌢󰕓󰤮󰤯󰤟󰤢󰤥󰤨󰁅󰁝' + weather + '󰚩',
                       [scale * s for s in ([16, 12] + [16] * 10 + [20] * (len(weather) + 1))], 24 * scale)
    font = load_font(FONTS[0], 60)
    for initials in marks.values():
        if initials is None:
            yield from symbols('\U000f061a', [20 * scale], 24 * scale)
            continue
        badge = Image.new('L', (120, 120))
        pen = ImageDraw.Draw(badge)
        pen.rounded_rectangle((10, 10, 109, 109), radius=16, fill=255)
        pen.text((60, 60), initials, 0, font=font, anchor='mm', stroke_width=1)
        yield badge.resize((24 * scale, 24 * scale), Image.Resampling.LANCZOS)


def generate(path, scale):
    def face(chars, *metrics):
        return letters(chars, *metrics, scale)

    lines = ['// Generated from local fonts, generic symbols and text badges. Two alpha samples per byte.',
             'namespace assets {']
    chars = ''.join(map(chr, range(32, 127))) + '°·'
    numbers = '0123456789-.%°CFKMBT'
    for name, masks in [
        ('digits', face('0123456789:-', 40, 38, 52, 46)),
        ('large', face(numbers, 40, 34, 48, 44)),
        ('medium', face(numbers, 24, 22, 32, 28)),
        ('text', face(chars, 16, 14, 24, 20)),
        ('compact', face(chars, 12, 12, 24, 18)),
        ('icons', icons(scale)),
        ('weather', symbols(weather, [40 * scale] * len(weather), 50 * scale)),
    ]:
        lines.append(f'alignas(4) static const uint8_t {name}[] PROGMEM = {{')
        for mask in masks:
            samples = mask.tobytes()
            packed = [(a & 240) | (b >> 4) for a, b in zip(samples[::2], samples[1::2])]
            for i in range(0, len(packed), 24):
                lines.append('    ' + ','.join(map(str, packed[i:i+24])) + ',')
        lines.append('};')
    lines.append('static const char agentIds[][17] PROGMEM = {' + ','.join(map(json.dumps, marks)) + '};')
    presets = re.findall(rb"'[^']+':'([0-9a-f]{30})'", themes)
    assert presets and len(presets) == themes.count(b"':'")
    lines.append('static const tv::Palette presets[] PROGMEM = {')
    for preset in presets:
        roles = re.findall('.{6}', preset.decode())
        lines.append('    {' + ','.join(f'tv::rgb565(0x{role})' for role in roles) + '},')
    lines.extend(['};', '}'])
    data = '\n'.join(lines) + '\n'
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_text() != data:
        path.write_text(data)


Import('env')  # PlatformIO/SCons
from SCons.Script import COMMAND_LINE_TARGETS

if any(t.startswith(('upload', 'erase', 'program')) for t in COMMAND_LINE_TARGETS):
    raise RuntimeError('Build only: generic flash operations bypass the device and recovery checks')

# Pillow can silently fall back to BASIC, changing the glyphs and firmware checksum.
if not features.check_feature('raqm'):
    raise RuntimeError('Firmware assets require Pillow with RAQM support. On Arch, install fribidi and retry.')

target = Path(env.subst('$BUILD_DIR')) / 'generated'
firmware = Path(env.subst('$PROJECT_DIR'))
page = firmware / 'web' / 'index.html'
themes = (firmware.parent / 'plugin' / 'Themes.js').read_bytes()
generate(target / 'assets.h', 1)
# Only the desktop preview target includes this higher-density atlas.
generate(target / 'preview' / 'assets.h', 2)
# Store a self-contained, deterministic compressed page in flash, not RAM.
tag = b'<script src="../../plugin/Themes.js"></script>'
html = page.read_bytes()
assert html.count(tag) == 1 and b'</script' not in themes.lower()
packed = gzip.compress(html.replace(tag, b'<script>' + themes + b'</script>'), compresslevel=9, mtime=0)
assert len(packed) <= 18 * 1024
header = target / 'page.h'
data = 'alignas(4) static const uint8_t page[] PROGMEM = {\n' + ',\n'.join(
    ','.join(map(str, packed[i:i+32])) for i in range(0, len(packed), 32)) + '\n};\n'
if not header.exists() or header.read_text() != data:
    header.write_text(data)
env.Append(CPPPATH=[str(target)])
