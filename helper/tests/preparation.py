"""Exercise the stock-only reader and private store without linking physical USB into the reader."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from zipfile import ZipFile


def suite(root, reader, helper, reference):
    state = root / 'state'
    app = state / 'omavibetv'
    directory = app / 'recovery'
    with ZipFile(reference) as archive:
        version = json.loads(archive.read('manifest.json'))['firmwareVersion']
        digest = hashlib.sha256(archive.read("firmware.bin")).hexdigest()
    device = '0123456789abcdef0123456789abcdef'
    key = f'{device}-{digest}-{version}'
    package = directory / f'omavibetv-stock-{key}.zip'
    theme = directory / 'mini-classic.json'
    env = dict(os.environ, HOME=str(root), XDG_STATE_HOME=str(state))

    def run(*args, error=None):
        proc = subprocess.run(args, env=env, capture_output=True, timeout=15)
        last = json.loads(proc.stdout.splitlines()[-1])
        assert not proc.stderr and proc.returncode == (1 if error else 0), (proc.returncode, last)
        if error:
            assert last == {'event': 'error', 'code': error}, last
        return last

    def prepare(mode, error=None, sessions=1, checks=None, reads=None, restarts=None):
        result = run(reader, reference, mode)
        assert result.get('error') == error and result['sessions'] == sessions, (mode, result)
        assert checks is None or result['checks'] == checks, (mode, result)
        assert reads is None or result['reads'] == reads, (mode, result)
        assert restarts is None or result['restarts'] == restarts, (mode, result)
        if not error:
            assert result['recoveryReady'] and result['operation'] == 'prepare'
            assert result['firmware'] == version and result['restarts'] == 1, result
            assert result['device'] == device and result['recoveryKey'] == key
            assert package.stat().st_mode & 0o777 == 0o600
            with ZipFile(reference) as expected, ZipFile(package) as actual:
                assert sorted(actual.namelist()) == sorted(expected.namelist())
                assert all(expected.read(name) == actual.read(name) for name in ('firmware.bin','littlefs.bin'))
                meta = json.loads(actual.read('manifest.json'))
                assert meta['format'] == 2 and meta['device'] == device and meta['applicationSha256'] == digest
                assert meta['firmwareVersion'] == version
            assert run(helper, 'simulate-restore', package)['verifiedBytes'] == 4194304
        assert not list(directory.glob('.stock-*'))

    # No real port is ever supplied to the production command.
    run(helper, 'prepare', '/dev/null', '0' * 32, error='confirmation_required')
    run(helper, 'prepare', '/dev/null', 'invalid', '--confirm-prepare', error='invalid_device_id')
    assert not state.exists()
    for mode, error, n in [('swap', 'wrong_device', 0), ('custom', 'stock_required', 0),
                           ('length', 'unknown_firmware', 0), ('unknown', 'unknown_firmware', 1),
                           ('unstable', 'readback_mismatch', 2), ('reset', 'reset_unconfirmed', 6),
                           ('transfer', 'read_failed', 3), ('padding', 'stock_assets_unavailable', 6)]:
        prepare(mode, error, reads=n)
    for index in range(1, 5):
        prepare(f'mismatch{index}', 'stock_assets_unavailable', checks=index, reads=2)
        prepare(f'corrupt{index}', 'stock_assets_unavailable', checks=4)
    assert not list(directory.iterdir())
    assert directory.stat().st_mode & 0o777 == 0o700
    theme.write_bytes(b'{}')
    prepare('swap', 'wrong_device', reads=0)
    prepare('custom', 'stock_required', reads=0)
    prepare('stock', 'stock_assets_unavailable', checks=0)
    theme.unlink()
    theme.symlink_to(reference)
    prepare('stock', 'stock_assets_unavailable', checks=0)
    theme.unlink()
    pack = reference.parent.parent / 'recovery-inputs' / 'mini-classic.json'
    if pack.is_file():
        shutil.copyfile(pack, theme)
        prepare('stock', checks=0, reads=2)
        package.unlink()
        theme.unlink()
    else:
        print('Optional local theme not present; skipping JSON fallback success case')
    package.write_bytes(b'damaged')
    package.chmod(0o600)
    prepare('swap', 'wrong_device', reads=0)
    prepare('stock', 'recovery_exists_invalid', checks=0, reads=2, restarts=1)
    assert package.read_bytes() == b'damaged'
    package.unlink()
    package.symlink_to(reference)
    prepare('stock', 'recovery_exists_invalid', checks=0, reads=2, restarts=1)
    package.unlink()
    directory.rmdir()
    directory.symlink_to(root)
    prepare('stock', 'unsafe_recovery_state', sessions=0)
    directory.unlink()
    generated = run(reader, reference, 'synthetic')
    assert generated['firmware'] == '1.0.54' and generated['reads'] == 6 and generated['checks'] == 4
    unseen = directory / ('omavibetv-stock-' + generated['recoveryKey'] + '.zip')
    assert run(helper, 'simulate-restore', unseen)['recoveryKey'] == generated['recoveryKey']
    assert run(helper, 'detect')['recoveryKeys'] == [generated['recoveryKey']]
    unseen.unlink()
    prepare('stock', checks=4, reads=6)
    assert list(directory.iterdir()) == [package]
    before = package.stat()
    prepare('swap', 'wrong_device', reads=0)
    prepare('custom', 'stock_required', reads=0)
    prepare('unknown', 'unknown_firmware', checks=0, reads=1)
    prepare('reset', 'reset_unconfirmed', checks=0, reads=2, restarts=1)
    prepare('reuse', checks=0, reads=2)
    assert list(directory.iterdir()) == [package]
    assert (before.st_ino, before.st_mtime_ns) == (package.stat().st_ino, package.stat().st_mtime_ns)
    package.chmod(0o644)
    prepare('stock', 'recovery_exists_invalid', checks=0, reads=2, restarts=1)
    print(f'PASS: {version} stock ranges, no unapproved reads, clean ZIP, reset, private state and no overwrite')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        suite(Path(work), *map(Path, sys.argv[1:]))
