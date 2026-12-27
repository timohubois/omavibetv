"""Synthetic pairings in a disposable state directory. No keyring, TV or network."""
import json
import os
from pathlib import Path
import secrets
import stat
import subprocess as sp
import sys
import tempfile

helper = Path(sys.argv[1]).resolve()
id1, id2 = secrets.token_hex(16), secrets.token_hex(16)
ip1, ip2 = '192.168.10.17', '172.16.0.49'
token, other = (secrets.token_hex(32).encode() for _ in range(2))
save = ['remember', id1, ip1, '--confirm-save']


def run(*args, data=b'', error=None, stdin=None, stdout=sp.PIPE, prefix=()):
    p = sp.run([*prefix, helper, *args], env=env, input=data if stdin is None else None,
               stdin=stdin, stdout=stdout, stderr=sp.PIPE, timeout=5)
    assert not p.stderr
    if stdout != sp.PIPE:
        assert p.returncode
        return
    if args[0] != 'recall' or error:
        assert token not in p.stdout and other not in p.stdout
    result = json.loads(p.stdout)
    if error:
        assert p.returncode and result == {'event': 'error', 'code': error}, result.get('code')
    else:
        assert not p.returncode and result.pop('event') == 'complete', result.get('code')
        return result


with tempfile.TemporaryDirectory() as root:
    env = dict(PATH='/usr/bin', HOME=root, XDG_STATE_HOME=root + '/state')
    state = Path(env['XDG_STATE_HOME'])
    folder = state / 'omavibetv'
    file = folder / 'connection.enc'
    run('vault-status', '--confirm-save', error='usage')
    assert run('vault-status', stdin=sp.DEVNULL) == dict(available=True, saved=False)
    run('recall', error='no_token')
    assert run('forget-token') == {}
    run(*save[:-1], data=token + b'\n', error='confirmation_required')
    run(*save[:-1], '--other', data=token + b'\n', error='confirmation_required')
    run(*save, stdin=sp.DEVNULL, error='private_pipe_required')
    os.mkfifo(root + '/named', 0o600)
    with os.fdopen(os.open(root + '/named', os.O_RDWR), 'rb') as named:
        run(*save, stdin=named, error='private_pipe_required')
    for bad in (b'', b'bad\n', token, token + b'\n\n', b'z' * 64 + b'\n'):
        run(*save, data=bad, error='private_pipe_required')
    run('remember', id1, '203.0.113.1', '--confirm-save', data=token + b'\n', error='invalid_address')
    run('remember', 'bad', ip1, '--confirm-save', data=token + b'\n', error='invalid_device_id')
    assert not state.exists()

    assert run(*save, data=token + b'\n') == dict(device=id1)
    assert stat.S_IMODE(folder.stat().st_mode) == 0o700 and stat.S_IMODE(file.stat().st_mode) == 0o600
    assert list(folder.iterdir()) == [file]
    first = file.read_bytes()
    assert len(first) == 159 and all(x not in first for x in (id1.encode(), ip1.encode(), token))
    assert run('vault-status') == dict(available=True, saved=True) and file.read_bytes() == first
    run('recall', stdout=sp.DEVNULL)
    assert run('recall') == dict(device=id1, ip=ip1, brightness=50, token=token.decode())
    run(*save, data=token + b'\n')
    valid = file.read_bytes()
    assert valid[1:17] != first[1:17] and valid[17:29] != first[17:29] and valid[29:-16] != first[29:-16]

    # Version, salt, nonce, ciphertext and tag must all be checked before use.
    for pos in (0, 1, 17, 29, 100, -1):
        damaged = bytearray(valid)
        damaged[pos] ^= 1
        file.write_bytes(damaged)
        run('recall', error='vault_unavailable')
    for damaged in (valid[:-1], valid + b'x', b''):
        file.write_bytes(damaged)
        run('recall', error='vault_unavailable')
    assert run('forget-token') == {}
    assert not file.exists()

    # Never follow links, open special files or overwrite unsafe targets.
    def unsafe():
        for args in (['vault-status'], ['recall'], ['forget-token'], save):
            run(*args, data=token + b'\n', error='vault_unavailable')

    target = Path(root) / 'unrelated'
    target.write_bytes(b'leave alone')
    target.chmod(0o600)
    file.symlink_to(target)
    unsafe()
    file.unlink()
    os.link(target, file)
    unsafe()
    file.unlink()
    os.mkfifo(file, 0o600)
    unsafe()
    file.unlink()
    assert target.read_bytes() == b'leave alone'
    file.write_bytes(valid)
    file.chmod(0o644)
    unsafe()
    file.chmod(0o600)
    folder.chmod(0o755)
    unsafe()
    folder.chmod(0o700)
    original = state / 'original'
    folder.rename(original)
    folder.symlink_to(original)
    unsafe()
    folder.unlink()
    original.rename(folder)
    assert file.read_bytes() == valid
    assert run('remember', id2, ip2, '--confirm-save', data=other + b'\n') == dict(device=id2)
    assert run('recall') == dict(device=id2, ip=ip2, brightness=50, token=other.decode())
    assert run('forget-token') == {} and run('forget-token') == {}
    run('recall', error='no_token')
    assert not list(folder.iterdir())

    # If user namespaces are available, swap only a disposable namespace's
    # machine-id. Two unprivileged mappings also exercise the UID binding.
    ns = ['unshare', '-Urnm', '--']
    if sp.run(ns + ['true'], stderr=sp.DEVNULL).returncode == 0:
        def identity(name):
            path = Path(root) / name
            path.write_text(secrets.token_hex(16) + '\n')
            return ns + ['sh', '-ec', 'mount -n --bind "$0" /etc/machine-id; exec "$@"', path]

        a, b = identity('first'), identity('second')
        run(*save, data=token + b'\n', prefix=a)
        assert run('recall', prefix=a)['token'] == token.decode()
        run('recall', error='vault_unavailable', prefix=b)
        assert run('recall', prefix=a)['token'] == token.decode()
        run('forget-token', prefix=b)
        # Same machine, different numeric UID; both see the file as their own.
        first_uid = ['unshare', '--map-user=1233', '--map-group=1233', '--']
        other_uid = ['unshare', '--map-user=1234', '--map-group=1234', '--']
        run(*save, data=token + b'\n', prefix=first_uid)
        assert run('vault-status', prefix=other_uid) == dict(available=True, saved=True)
        run('recall', error='vault_unavailable', prefix=other_uid)
        assert run('recall', prefix=first_uid)['token'] == token.decode()
        run('forget-token', prefix=other_uid)
        print('PASS: machine and UID binding, removal after identity change')

print('PASS: private pipes, consent, encrypted storage, tampering, unsafe paths, replacement and deletion')
