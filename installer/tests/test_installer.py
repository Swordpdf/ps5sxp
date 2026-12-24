#!/usr/bin/env python3
"""Host tests for the PS5SXP Installer (ASan+UBSan). Each runs the real program against a fake /data, with a local HTTPS server
standing in for GitHub (tests/server.py, its own test CA)."""
import hashlib
import io
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.environ.get('BUILD', os.path.join(os.path.dirname(HERE), 'build'))
BIN = os.path.join(BUILD, 'host', 'ps5sxp-installer')
WORK = os.path.join(BUILD, 'test-work')
PORT = None
SERVER = None
RESULTS = []

TITLE = 'PPSA99403'


# ---------------------------------------------------------------- helpers

def sh(*args, **kw):
    return subprocess.run(args, check=True, capture_output=True, text=True, **kw)


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def sha_bytes(b):
    return hashlib.sha256(b).hexdigest()


def snapshot(base, skip_work=True):
    """relative path -> ('d',) or ('f', size, sha256, mode) or ('l', target)"""
    out = {}
    for dirpath, dirnames, filenames in os.walk(base):
        rel_dir = os.path.relpath(dirpath, base)
        if skip_work and (rel_dir == 'data/PS5SXP-Installer' or rel_dir.startswith('data/PS5SXP-Installer/')):
            dirnames[:] = []
            continue
        for d in dirnames:
            p = os.path.join(dirpath, d)
            rel = os.path.normpath(os.path.join(rel_dir, d))
            if os.path.islink(p):
                out[rel] = ('l', os.readlink(p))
            elif not (skip_work and rel == 'data/PS5SXP-Installer'):
                out[rel] = ('d',)
        for f in filenames:
            p = os.path.join(dirpath, f)
            rel = os.path.normpath(os.path.join(rel_dir, f))
            if rel == 'notifications.txt':
                continue
            if os.path.islink(p):
                out[rel] = ('l', os.readlink(p))
            else:
                st = os.stat(p)
                out[rel] = ('f', st.st_size, sha(p), st.st_mode & 0o7777)
    return out


def diff(a, b):
    added = sorted(set(b) - set(a))
    removed = sorted(set(a) - set(b))
    changed = sorted(k for k in set(a) & set(b) if a[k][:3] != b[k][:3])
    return added, removed, changed


def check(cond, what):
    if not cond:
        raise AssertionError(what)


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


def set_state(**kw):
    st = {'assets_dir': os.path.join(WORK, 'assets')}
    st.update(kw)
    with open(os.path.join(WORK, 'state.json'), 'w') as f:
        json.dump(st, f)


def release_json(tag, name, data, digest=None, size=None, url=None, extra_assets=()):
    assets = list(extra_assets) + [{
        'url': 'https://api.github.com/repos/Swordpdf/ps5sxp/releases/assets/1',
        'id': 1, 'name': name, 'label': '', 'content_type': 'application/zip', 'state': 'uploaded',
        'size': len(data) if size is None else size,
        'digest': 'sha256:' + sha_bytes(data) if digest is None else digest,
        'browser_download_url': url or 'https://localhost:%d/Swordpdf/ps5sxp/releases/download/%s/%s' % (PORT, tag, name),
    }]
    return {'tag_name': tag, 'name': 'PS5SXP %s' % tag, 'draft': False, 'prerelease': False,
            'published_at': '2026-09-28T17:15:57Z', 'target_commitish': 'main',
            'body': 'Notes with · unicode, "quotes", a tab\t and \\ escapes 😀',
            'assets': assets}


def publish(tag, data, name=None, **kw):
    name = name or 'PS5SXP-%s.zip' % tag
    os.makedirs(os.path.join(WORK, 'assets'), exist_ok=True)
    with open(os.path.join(WORK, 'assets', name), 'wb') as f:
        f.write(data)
    state_kw = {k: kw.pop(k) for k in list(kw) if k in ('api_status', 'api_headers', 'api_chunked', 'redirect_to',
                                                       'asset_chunked', 'asset_truncate', 'relay_status', 'api_body')}
    set_state(release=release_json(tag, name, data, **kw), **state_kw)
    return name


def run(root, env_extra=None, timeout=300, expect_rc=0, binary=None):
    env = dict(os.environ)
    env.update({
        'PS5SXP_ROOT': root,
        'PS5SXP_TEST_CA_FILE': os.path.join(WORK, 'ca.pem'),
        'PS5SXP_TEST_API_URL': 'https://localhost:%d/repos/Swordpdf/ps5sxp/releases/latest' % PORT,
        'PS5SXP_TEST_DOWNLOAD_PREFIX': 'https://localhost:%d/Swordpdf/ps5sxp/releases/download/' % PORT,
        'PS5SXP_TEST_ALLOW_HOST': 'localhost',
        'PS5SXP_TEST_NO_LOGGER': '1',
        'ASAN_OPTIONS': 'detect_leaks=1:abort_on_error=1',
        'UBSAN_OPTIONS': 'halt_on_error=1:print_stacktrace=1',
    })
    env.update(env_extra or {})
    nf = os.path.join(root, 'notifications.txt')
    before = open(nf).read().splitlines() if os.path.exists(nf) else []
    p = subprocess.run([binary or BIN], env=env, capture_output=True, text=True, timeout=timeout)
    after = open(nf).read().splitlines() if os.path.exists(nf) else []
    notes = after[len(before):]
    if expect_rc is not None and p.returncode != expect_rc:
        print(p.stderr[-6000:])
        raise AssertionError('exit code %d (expected %d)' % (p.returncode, expect_rc))
    for bad in ('ERROR: AddressSanitizer', 'runtime error:', 'LeakSanitizer'):
        if bad in p.stderr:
            print(p.stderr[-6000:])
            raise AssertionError('sanitizer: ' + bad)
    return notes, p.stderr


def data(root, *parts):
    return os.path.join(root, 'data', *parts)


def zip_entries(zbytes):
    z = zipfile.ZipFile(io.BytesIO(zbytes))
    top = z.namelist()[0].split('/')[0]
    files = {}
    for i in z.infolist():
        if i.is_dir():
            continue
        rel = i.filename[len(top) + 1:]
        files[rel] = z.read(i)
    return top, files


def build_zip(top, files, dirs=(), mutate=None):
    """files: rel -> bytes (under top/). Directory entries for bios/ and games/ like the real zip."""
    bio = io.BytesIO()
    with zipfile.ZipFile(bio, 'w', zipfile.ZIP_DEFLATED) as z:
        for d in dirs:
            zi = zipfile.ZipInfo(top + '/' + d.rstrip('/') + '/')
            zi.external_attr = (0o40755 << 16) | 0x10
            z.writestr(zi, b'')
        for rel, content in files.items():
            zi = zipfile.ZipInfo(top + '/' + rel)
            zi.external_attr = 0o100700 << 16
            zi.create_system = 3
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, content)
        if mutate:
            mutate(z)
    return bio.getvalue()


def eboot_with(tag, filler=b''):
    return b'\x7fELF fake eboot ' + filler + b'\x00[boot] build=' + tag.encode() + b'\x00' + os.urandom(3000)


# ---------------------------------------------------------------- fake consoles

def mk_fresh(root):
    os.makedirs(data(root), exist_ok=True)



MARKER = b'PS5SXP-INSTALLER-LAUNCH-1'
BLOCK = 176
MAGIC = 0x49505853
F_RELAUNCH = 1
F_LOGGER = 2


def patched_binary(name, flags, pid, app_tag='vk-285-111', expect_tag='', binary=None, magic=MAGIC, size=BLOCK):
    """A copy of the host build with its launch block filled in, as PS5SXP fills it in the ELF it sends
    (overlay/ps5/PS5Update.cpp)."""
    blob = bytearray(open(binary or BIN, 'rb').read())
    at = -1
    pos = blob.find(MARKER)
    while pos >= 0:
        if not any(blob[pos + len(MARKER):pos + BLOCK]):
            check(at < 0, 'the launch block is there once')
            at = pos
        pos = blob.find(MARKER, pos + 1)
    check(at >= 0, 'the launch block is in the binary')
    block = (MARKER.ljust(32, b'\0') + struct.pack('<IIIi', magic, size, flags, pid) +
             app_tag.encode().ljust(64, b'\0') + expect_tag.encode().ljust(64, b'\0'))
    check(len(block) == BLOCK, 'block size')
    blob[at:at + BLOCK] = block
    path = os.path.join(WORK, name)
    with open(path, 'wb') as f:
        f.write(blob)
    os.chmod(path, 0o755)
    return path


def launched(root):
    p = os.path.join(root, 'launched.txt')
    return open(p).read() if os.path.exists(p) else ''

APP = {'eboot.bin': None, 'sce_module/libc.prx': b'libc', 'sce_sys/param.json': b'{"titleId": "PPSA99403"}',
       'PS5SXPInstaller.elf': b'installer', 'assets/ui_atlas.zim': b'atlas' * 3000, 'assets/themes/ps5sxp.ini': b'[Theme]'}


def make(tag, extra=None):
    files = {TITLE + '/' + k: v for k, v in APP.items()}
    files[TITLE + '/eboot.bin'] = eboot_with(tag, tag.encode() * 9)
    files['README.txt'] = b'read me ' + tag.encode()
    files.update(extra or {})
    return files, build_zip('PS5SXP-' + tag, files, dirs=('PS5SXP', 'PS5SXP/games', 'PS5SXP/covers'))


def fresh(name):
    root = os.path.join(WORK, name)
    shutil.rmtree(root, ignore_errors=True)
    mk_fresh(root)
    return root


def user(name, tag='sxp-0-1'):
    """A console with an installed build, games, saves and settings."""
    root = fresh(name)
    files, _ = make(tag)
    mine = {'PS5SXP/games/Game.iso': b'ISO' * 999, 'PS5SXP/PSP/SAVEDATA/ULUS1/DATA.BIN': b'save', 'PS5SXP/PSP/SYSTEM/ppsspp.ini': b'x=1',
            'PS5SXP/covers/ULUS1.jpg': b'jpg', 'PS5SXP/pid.txt': b'3999999'}
    for rel, content in list(files.items()) + list(mine.items()):
        p = data(root, 'homebrew', rel) if rel.startswith(TITLE) else data(root, rel)
        if rel == 'README.txt':
            continue
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as f:
            f.write(content)
    return root


def installed(root, files):
    for rel, content in files.items():
        if rel.startswith(TITLE + '/'):
            p = data(root, 'homebrew', rel)
            check(os.path.isfile(p) and sha(p) == sha_bytes(content), 'installed: ' + rel)


def only_app_changed(before, after):
    a, r, c = diff(before, after)
    bad = [x for x in a + r + c if not x.startswith('data/homebrew/' + TITLE + '/')]
    check(not bad, 'changed outside the app: %s' % bad[:5])


def t_fresh():
    root = fresh('fresh')
    files, z = make('sxp-0-1')
    publish('sxp-0-1', z)
    notes, _ = run(root)
    check(any('PS5SXP sxp-0-1 installed' in n for n in notes), 'done notification: %s' % notes)
    installed(root, files)
    for d in ('games', 'covers'):
        check(os.path.isdir(data(root, 'PS5SXP', d)) and not os.listdir(data(root, 'PS5SXP', d)), d + ' made, empty')
    work = data(root, 'PS5SXP-Installer')
    check(not os.path.exists(work + '/journal.txt') and not os.path.exists(work + '/staging') and not os.listdir(work + '/download'), 'cleaned up')
    check(open(work + '/release-notes/sxp-0-1/README.txt').read() == 'read me sxp-0-1', 'the text is kept')
    before = snapshot(root)
    notes, _ = run(root)
    check(any('up to date (sxp-0-1)' in n for n in notes), 'up to date: %s' % notes)
    check(diff(before, snapshot(root)) == ([], [], []), 'the second run changed nothing')


def t_update():
    root = user('update')
    before = snapshot(root)
    evil = {'PS5SXP/games/Game.iso': b'not this', 'PS5SXP/PSP/SAVEDATA/ULUS1/DATA.BIN': b'not this', 'PS5SXP/PSP/SYSTEM/ppsspp.ini': b'x=2',
            'Other/file.txt': b'?'}
    files, z = make('sxp-0-2', evil)
    publish('sxp-0-2', z)
    notes, _ = run(root)
    check(any('PS5SXP sxp-0-2 installed' in n for n in notes), 'installed: %s' % notes)
    installed(root, files)
    only_app_changed(before, snapshot(root))
    backup = [os.path.join(d, f) for d, _, fs in os.walk(data(root, 'PS5SXP-Installer', 'backup')) for f in fs]
    check(any(p.endswith('eboot.bin') and b'build=sxp-0-1' in open(p, 'rb').read() for p in backup), 'the old eboot is in the backup')
    # 0.10 is newer than 0.2, 0.1 is older
    publish('sxp-0-1', make('sxp-0-1')[1])
    before = snapshot(root)
    run(root)
    check(diff(before, snapshot(root)) == ([], [], []), 'no older release')
    publish('sxp-0-10', make('sxp-0-10')[1])
    notes, _ = run(root)
    check(any('sxp-0-10 installed' in n for n in notes), '0.10 after 0.2: %s' % notes)


def t_running():
    root = user('running')
    publish('sxp-0-2', make('sxp-0-2')[1])
    app = subprocess.Popen(['sleep', '60'])
    try:
        with open(data(root, 'PS5SXP', 'pid.txt'), 'w') as f:
            f.write(str(app.pid))
        before = snapshot(root)
        notes, _ = run(root)
        check(diff(before, snapshot(root)) == ([], [], []), 'nothing changed: %s' % notes)
        check(any('running' in n or 'close' in n.lower() for n in notes), 'says why: %s' % notes)
    finally:
        app.kill()
        app.wait()


def t_bad():
    root = user('bad')
    before = snapshot(root)
    _, z = make('sxp-0-2')
    cases = {'wrong SHA-256': dict(digest='sha256:' + '1' * 64), 'no SHA-256': dict(digest=''), 'wrong size': dict(size=len(z) + 5),
             'another address': dict(url='https://localhost:%d/else/where.zip' % PORT), 'not found': dict(api_status=404),
             'cut short': dict(asset_truncate=len(z) // 2), 'another name': dict(name='Other-sxp-0-2.zip')}
    for what, kw in cases.items():
        publish('sxp-0-2', z, **kw)
        notes, _ = run(root)
        said = {'wrong SHA-256': 'damaged', 'no SHA-256': 'no SHA-256', 'wrong size': 'size', 'another address': 'address',
                'not found': 'no build', 'cut short': 'download', 'another name': 'no PS5SXP zip'}[what]
        check(any(said in n for n in notes[1:]), '%s: says why: %s' % (what, notes))
        check(diff(before, snapshot(root)) == ([], [], []), what + ': nothing changed')
    def up(zf):
        zf.writestr('PS5SXP-sxp-0-2/../../escape.txt', b'x')
    publish('sxp-0-2', build_zip('PS5SXP-sxp-0-2', make('sxp-0-2')[0], mutate=up))
    run(root)
    check(diff(before, snapshot(root)) == ([], [], []), 'a path out of the zip: nothing changed')
    publish('sxp-0-2', z, url='https://localhost:%d/Swordpdf/PS5SXPX/releases/download/sxp-0-2/PS5SXP-sxp-0-2.zip' % PORT)
    notes, _ = run(root)
    check(any('address' in n for n in notes[1:]) and diff(before, snapshot(root)) == ([], [], []), 'another repository: %s' % notes)
    publish('sxp-0-2', z, url='https://localhost:%d/Swordpdf/PS5SXP/releases/download/sxp-0-2/PS5SXP-sxp-0-2.zip' % PORT)
    notes, _ = run(root)
    check(any('PS5SXP sxp-0-2 installed' in n for n in notes), "other capitals in the repository's name: %s" % notes)


def t_crash():
    files, z = make('sxp-0-2')
    publish('sxp-0-2', z)
    done = False
    for step in range(1, 60):
        root = user('crash')
        before = snapshot(root)
        run(root, env_extra={'PS5SXP_TEST_CRASH_AFTER': str(step)}, expect_rc=None)
        whole = b'build=sxp-0-2' in open(data(root, 'homebrew', TITLE, 'eboot.bin'), 'rb').read() if os.path.exists(data(root, 'homebrew', TITLE, 'eboot.bin')) else False
        # Only the undo: without a release nothing is installed after it.
        set_state(api_status=404)
        run(root, expect_rc=None)
        publish('sxp-0-2', z)
        after = snapshot(root)
        if diff(before, after) != ([], [], []):
            installed(root, files)  # Past the commit it's finished instead.
            check(whole, 'step %d: half an install' % step)
            done = True
        run(root)
        installed(root, files)
        only_app_changed(before, snapshot(root))
        if done:
            break
    check(done and step > 5, 'every step was cut (%d)' % step)


def t_launch():
    root = user('launch')
    files, z = make('sxp-0-2')
    publish('sxp-0-2', z)
    app = subprocess.Popen(['sleep', '60'])
    with open(data(root, 'PS5SXP', 'pid.txt'), 'w') as f:
        f.write(str(app.pid))
    binary = patched_binary('launch-1.bin', F_RELAUNCH, app.pid, 'sxp-0-1', 'sxp-0-2')
    import threading
    closer = threading.Timer(3, lambda: (app.kill(), app.wait()))
    closer.start()
    t0 = time.time()
    notes, _ = run(root, binary=binary, env_extra={'PS5SXP_TEST_EXIT_WAIT': '30'})
    check(time.time() - t0 >= 3, 'it waited')
    installed(root, files)
    check(launched(root) == TITLE + '\n', 'started again: %s' % notes)
    os.remove(os.path.join(root, 'launched.txt'))
    # A failed update isn't started again, and neither is one while PS5SXP stays open.
    publish('sxp-0-3', z, digest='sha256:' + '1' * 64)
    run(root, binary=patched_binary('launch-2.bin', F_RELAUNCH, 3999999, 'sxp-0-2'), expect_rc=None)
    check(launched(root) == '', 'a failed update: not started')
    stuck = subprocess.Popen(['sleep', '60'])
    try:
        before = snapshot(root)
        notes, _ = run(root, binary=patched_binary('launch-3.bin', F_RELAUNCH, stuck.pid, 'sxp-0-2'), env_extra={'PS5SXP_TEST_EXIT_WAIT': '2'})
        check(any("didn't close" in n for n in notes) and launched(root) == '' and diff(before, snapshot(root)) == ([], [], []), 'gives up')
    finally:
        stuck.kill()
        stuck.wait()



# ---------------------------------------------------------------- the session logger

INI = """[General]
FirstRun = False
LastRemoteISOServer = 192.168.1.44
CurrentDirectory = /mnt/usb0/Jane
[Graphics]
InternalResolution = 4
[SystemParam]
NickName = JaneDoe77
MacAddress = 78:61:f9:c2:f3:ab
PSPModel = 1
[Network]
PrimaryDNSServer = 67.222.156.250
InfrastructureUsername = janenet
[Achievements]
AchievementsUserName = JaneCheevos
[Recent]
FileName0 = /data/PS5SXP/games/Secret Game.iso
[PlayTime]
ULUS00001 = 123,456
"""


class Logger:
    """The installer as PS5SXP sends it at its start, and sessions for it to watch."""

    def __init__(self, name, **extra):
        self.name = name
        self.root = user(name)
        self.pc = data(self.root, 'PS5SXP')
        self.relay = os.path.join(WORK, 'relay')
        shutil.rmtree(self.relay, ignore_errors=True)
        os.makedirs(os.path.join(self.pc, 'PSP', 'SYSTEM'), exist_ok=True)
        with open(os.path.join(self.pc, 'PSP', 'SYSTEM', 'ppsspp.ini'), 'w') as f:
            f.write(INI)
        with open(os.path.join(self.pc, 'PSP', 'SYSTEM', 'ULUS10041_ppsspp.ini'), 'w') as f:
            f.write('[Graphics]\nInternalResolution = 7\n')
        for old in ('pid.txt', 'boot.log', 'boot.1.log'):
            if os.path.exists(os.path.join(self.pc, old)):
                os.remove(os.path.join(self.pc, old))
        self.env = dict(os.environ, PS5SXP_ROOT=self.root, PS5SXP_TEST_CA_FILE=os.path.join(WORK, 'ca.pem'),
                        PS5SXP_TEST_ALLOW_HOST='localhost', PS5SXP_TEST_RELAY_URL='https://localhost:%d/v1/logs' % PORT,
                        ASAN_OPTIONS='detect_leaks=0:abort_on_error=1', UBSAN_OPTIONS='halt_on_error=1', **extra)
        self.binary = patched_binary(name + '.bin', F_LOGGER, 1, 'sxp-0-1')
        self.err = os.path.join(WORK, name + '.stderr')
        self.start()

    def start(self):
        self.p = subprocess.Popen([self.binary], env=self.env, stderr=open(self.err, 'w'))

    def session(self, *lines):
        log = os.path.join(self.pc, 'boot.log')
        if os.path.exists(log):
            os.replace(log, os.path.join(self.pc, 'boot.1.log'))
        g = subprocess.Popen(['sleep', '120'])
        with open(log, 'w') as f:
            f.write('[main] PS5SXP 0.1\n[boot] build=sxp-0-1\n[boot] pid=%d\n%s' % (g.pid, ''.join(l + '\n' for l in lines)))
        with open(os.path.join(self.pc, 'pid.txt'), 'w') as f:
            f.write('%d\n' % g.pid)
        return g

    def count(self):
        return len([x for x in os.listdir(self.relay) if x.endswith('.json')]) if os.path.isdir(self.relay) else 0

    def report(self, n, timeout=40):
        end = time.time() + timeout
        while self.count() <= n:
            check(time.time() < end, 'report %d reaches the relay' % n)
            time.sleep(0.2)
        time.sleep(0.3)
        h = {k.lower(): v for k, v in json.load(open(os.path.join(self.relay, '%03d.json' % n))).items()}
        return h, open(os.path.join(self.relay, '%03d.body' % n), 'rb').read().decode('utf-8', 'replace')

    def log(self):
        return open(data(self.root, 'PS5SXP-Installer', 'installer.log'), errors='replace').read()

    def stop(self):
        open(data(self.root, 'PS5SXP-Installer', 'no-log-upload'), 'w').close()
        try:
            check(self.p.wait(timeout=20) == 0, 'switched off, it leaves')
        finally:
            if self.p.poll() is None:
                self.p.kill()
        err = open(self.err).read()
        check('AddressSanitizer' not in err and 'runtime error' not in err, 'sanitizer clean: ' + err[-2000:])


def end(g):
    g.kill()
    g.wait()


def t_logger():
    l = Logger('logger')
    try:
        # The shelf only: not sent. Then a game, which says how many weren't.
        time.sleep(1)
        g = l.session('[main] first frame', '[main] closing (0)')
        time.sleep(6)
        end(g)
        time.sleep(10)
        check(l.count() == 0 and 'the shelf only' in l.log(), 'the shelf only: not sent')
        g = l.session('[game] start: ULUS10041 : Grand Theft Auto: Liberty City Stories', 'login JaneCheevos at 192.168.1.44', 'mac 78:61:f9:c2:f3:ab',
                      '[main] closing (0)')
        time.sleep(6)
        end(g)
        h, body = l.report(0)
        check(body.startswith('PS5SXP session report\n'), 'the first line')
        check(h.get('x-ps5sx2-game', '').startswith('ULUS10041 : Grand') and h.get('x-ps5sx2-end') == 'ok' and h.get('x-ps5sx2-build') == 'sxp-0-1', str(h))
        check('Not sent since the last report: 1 session' in body, 'counts the ones not sent')
        check('InternalResolution = 4' in body and 'InternalResolution = 7' in body and 'PSPModel = 1' in body, 'the settings')
        for private in ('JaneDoe77', 'janenet', 'JaneCheevos', '192.168.1.44', '67.222', '78:61', 'Secret Game', 'Jane', 'ULUS00001'):
            check(private not in body, 'not in the report: ' + private)
        # A crash on the shelf. The next session has begun before the logger looks: its log is boot.1.log by then.
        a = l.session('[crash] signal 11, address 0', 'CRASHED-ONE')
        time.sleep(7)
        end(a)
        b = l.session('[game] start: ULUS10509 : Next', 'NEXT-ONE')
        h, body = l.report(1)
        check(h.get('x-ps5sx2-end') == 'crash' and 'CRASHED-ONE' in body and 'NEXT-ONE' not in body, "a crash, with its own log")
        check('Ended: crash - [crash] signal 11' in body, 'what happened')
        end(b)
        h, body = l.report(2)
        check('NEXT-ONE' in body and 'closed from outside' in body, 'the next one, killed')
        # A second logger leaves at once.
        second = subprocess.run([l.binary], env=l.env, capture_output=True, timeout=20)
        check(second.returncode == 0 and 'another copy is already running' in l.log(), 'one logger')
        nf = os.path.join(l.root, 'notifications.txt')
        check(not os.path.exists(nf) or 'log' not in open(nf).read(), 'no notifications')
    finally:
        l.stop()
    again = subprocess.run([l.binary], env=l.env, capture_output=True, timeout=20)
    check(again.returncode == 0 and 'the logger is switched off' in l.log(), 'off: it leaves at once')


def t_logger_offline():
    """The relay is down, or the console shuts down: the report waits."""
    flag = os.path.join(WORK, 'shutting-down')
    l = Logger('logger-offline', PS5SXP_TEST_SHUTDOWN_FILE=flag)
    try:
        set_state(relay_status=503)
        g = l.session('[game] start: ULUS10041 : Waits')
        time.sleep(6)
        end(g)
        l.report(0)
        time.sleep(1)
        outbox = data(l.root, 'PS5SXP-Installer', 'outbox')
        check(any(x.endswith('.txt') for x in os.listdir(outbox)), 'kept')
        set_state()
        g = l.session('[game] start: ULUS10041 : Second')
        time.sleep(6)
        open(flag, 'w').close()
        end(g)
        time.sleep(9)
        check(l.count() == 1, 'nothing is sent while the console shuts down')
        os.remove(flag)
        l.report(2)
        time.sleep(1)
        check(not any(x.endswith('.txt') for x in os.listdir(outbox)), 'both are sent then')
    finally:
        if os.path.exists(flag):
            os.remove(flag)
        l.stop()


def main():
    global PORT, SERVER
    os.makedirs(WORK, exist_ok=True)
    for f in ('requests.log', 'state.json', 'server.ready'):
        if os.path.exists(os.path.join(WORK, f)):
            os.remove(os.path.join(WORK, f))
    # test CA and server certificate for localhost
    sh('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '3', '-subj', '/CN=PS5SXP test CA',
       '-keyout', os.path.join(WORK, 'ca.key'), '-out', os.path.join(WORK, 'ca.pem'),
       '-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign,cRLSign')
    sh('openssl', 'req', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN=localhost',
       '-keyout', os.path.join(WORK, 'server.key'), '-out', os.path.join(WORK, 'server.csr'))
    with open(os.path.join(WORK, 'ext.cnf'), 'w') as f:
        f.write('subjectAltName=DNS:localhost\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n')
    sh('openssl', 'x509', '-req', '-in', os.path.join(WORK, 'server.csr'), '-CA', os.path.join(WORK, 'ca.pem'),
       '-CAkey', os.path.join(WORK, 'ca.key'), '-CAcreateserial', '-days', '3', '-out', os.path.join(WORK, 'server.pem'),
       '-extfile', os.path.join(WORK, 'ext.cnf'))
    PORT = free_port()
    SERVER = subprocess.Popen([sys.executable, os.path.join(HERE, 'server.py'), WORK, str(PORT)],
                              stdout=subprocess.DEVNULL, stderr=open(os.path.join(WORK, 'server.stderr'), 'w'))
    for _ in range(100):
        if os.path.exists(os.path.join(WORK, 'server.ready')):
            break
        time.sleep(0.1)
    try:
        tests = [
            ('fresh install, then up to date', t_fresh),
            ('update: files replaced, the user\'s kept, older releases refused', t_update),
            ('refuses while PS5SXP runs', t_running),
            ('bad downloads and GitHub problems change nothing', t_bad),
            ('cut off at any step: undone at the next start', t_crash),
            ('sent by PS5SXP: waits, installs, starts it again', t_launch),
            ('logger: sends games and crashes, without anything private', t_logger),
            ('logger: keeps what can\'t be sent', t_logger_offline),
        ]
        only = os.environ.get('ONLY')
        failed = 0
        for name, fn in tests:
            if only and not any(o in name for o in only.split('|')):
                continue
            t0 = time.time()
            try:
                fn()
                print('PASS  %-75s %5.1fs' % (name, time.time() - t0), flush=True)
            except Exception as e:  # noqa
                failed += 1
                print('FAIL  %-75s %s' % (name, e), flush=True)
                import traceback
                traceback.print_exc()
        print('%d failed' % failed)
        return 1 if failed else 0
    finally:
        SERVER.kill()


if __name__ == '__main__':
    sys.exit(main())
