#!/usr/bin/env bash
# Internal allowlist and reproducibility check. Public releases use the tagged GitHub source.
set -euo pipefail
umask 077
cd -P "$(dirname "$0")/.."
source tools/package-common.sh
prepare_package source

# Only ship listed files, never the entire working tree.
files=(
  LICENSE README.md manifest.json preview.png images/{remote,settings}.png
  firmware/{check.sh,platformio.ini,tools/assets.py,web/index.html,tests/web/run.sh,tests/web/startup.cpp}
  firmware/src/{date,display,http,network,remote,settings,usb,views}.{cpp,h}
  firmware/src/{main.cpp,ota.h,preview.h} firmware/tests/{host.cpp,image.py,ota.cpp,profile.cpp,remote.cpp,views.cpp}
  helper/CMakeLists.txt
  helper/src/{agents,date,preview,stock,stock_extract,stock_image,telemetry,vault}.{cpp,hpp}
  helper/src/{identity,info,main,network,prepare,serial,stock_package,stock_pins,stock_read,stock_simulator,usb_restore}.cpp
  helper/src/{maintenance,private_pipe,stock_catalog,stock_layout,usb,usb_access}.hpp
  helper/tests/{agents-native.mjs,fixture.cpp,preparation.cpp,simulated.cpp,stock.cpp,stock_image.cpp,stock_image_fixture.hpp,telemetry.cpp,usb-access.cpp}
  helper/tests/{network,ota,preparation,preview,stock,usb,vault}.py
  "${plugin_files[@]/#/plugin/}"
  tests/plugin/{live.py,live.qml,run.sh,shell.qml,updates.sh}
  tests/runtime/{desk.sh,run.sh} tests/source/run.sh
  tools/{package-common.sh,package-local.sh,package-source.sh,recovery.py,relink-stage.py,relink.py}
)

# Copy only the bytes checked. These tripwires catch accidental substitutions;
# they do not replace manual review of the allowlist and its contents.
python3 -I - "$out/stage" "${files[@]}" <<'PY'
from pathlib import Path
import hashlib, re, sys

stage = Path(sys.argv[1])
# Only these reviewed synthetic renders may bypass the text-only gate.
screenshots = {
    'preview.png': '7e78526e2647bf53922654b19729232c194b407b0645eb7c8a94fca960879371',
    'images/remote.png': 'd443acafe783136692d34bf186b155cbe334a82bc66e4f2e42a094e145b8764b',
    'images/settings.png': '300306f7f31053c64c438784ae5e67c82e2b6d217ea4779cc5e48205d2746828',
}
vendor_spec = '405a03eb7f1b6b55ddf8bfbf1365d6b8bff6587e2129d5297a82859c43ea970e'
unsafe = re.compile(rb'''(?imx)
    [\x00-\x08\x0b\x0e-\x1f\x7f] | [a-z0-9+/]{128,} | ;base64,[a-z0-9+/]{16,}
    | -----BEGIN\ [A-Z\ ]*PRIVATE\ KEY----- | (?:gh[pousr]_|github_pat_|sk-)[\w-]{20,}
    | ^(?:export\s+)?\w*(?:PASSWORD|API_KEY|SECRET|TOKEN)=[\w./+-]{6,}$
    | /(?:home|Users)/(?!(?:me|private|tester)\b)[a-z0-9_-]+
    | \b(?:password|passwd|passphrase|api[_-]?key|secret|access[_-]?token|token)
      ["']?\s*[:=]\s*["'][^"'\r\n]{4,}["']
''')
for name in sys.argv[2:]:
    path = Path(name)
    if path.is_absolute() or any(p.startswith('.') for p in path.parts) or path.resolve() != Path.cwd() / path:
        sys.exit(f'Unsafe source path: {name}')
    limit = 262144 if name in ('plugin/NOTICE', 'preview.png') else 131072
    if not path.is_file() or path.stat().st_nlink != 1 or not 0 < path.stat().st_size <= limit:
        sys.exit(f'Missing or unexpected source file: {name}')
    data = path.read_bytes()
    target = stage / path
    target.parent.mkdir(parents=True, exist_ok=True)
    if name in screenshots:
        if hashlib.sha256(data).hexdigest() != screenshots[name]:
            sys.exit(f'Unreviewed screenshot: {name}')
        target.write_bytes(data)
        continue
    try:
        data.decode('utf-8')
    except UnicodeDecodeError:
        sys.exit(f'Non-text source file: {name}')
    # The small vendor theme spec is plain text, unlike the firmware and GIF.
    if unsafe.search(data) or hashlib.sha256(data).hexdigest() == vendor_spec:
        sys.exit(f'Possible payload or credential in: {name}')
    target.write_bytes(data)
PY

cmp manifest.json "$out/stage/manifest.json"
mv "$out/stage" "$out/omavibetv-$version"
finish_package "omavibetv-$version"
