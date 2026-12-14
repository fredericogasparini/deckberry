#!/usr/bin/env python3
"""handoff/rx3-bt.py with a stand-in bluetoothctl (PC only, no Bluetooth needed): search, pair, connect, the sound,
forget, off, and the remembered speaker.

    python3 pc/test-bt.py
"""
import contextlib, fcntl, json, os, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = tempfile.mkdtemp(prefix='rx3-test-bt-')
os.mkdir(ROOT + '/tmp'); os.mkdir(ROOT + '/bin')
BOX, PHONE = 'AA:BB:CC:DD:EE:01', 'AA:BB:CC:DD:EE:02'
FAKE = '''#!%s
import fcntl, json, os, sys, time
db, log = %r, %r
a = sys.argv[1:]
while a[0].startswith('--'):
    a = a[2:]
lock = open(db + '.lock', 'w'); fcntl.flock(lock, fcntl.LOCK_EX)     # several run at once
d = json.load(open(db))
def save():
    with open(db, 'w') as f: json.dump(d, f)
    lock.close()
if a[0] not in ('info', 'devices', 'show', 'pairable'):
    open(log, 'a').write(' '.join(a) + chr(10))
power = db + '.power'
if a[0] == 'show':
    print('\\tPowered: ' + ('yes' if open(power).read() == 'on' else 'no'))
elif a[0] == 'power':
    open(power, 'w').write(a[1])
elif a[0] == 'devices':
    for m, v in d.items(): print('Device', m, v['name'])
elif a[0] == 'info' and os.path.exists(db + '.mute'):
    pass                                # as when it does not answer in time
elif a[0] == 'info':
    v = d.get(a[1])
    if v:
        print('Device %%s (public)' %% a[1])
        if v['icon']: print('\\tIcon: ' + v['icon'])
        for k in ('Paired', 'Trusted', 'Connected'): print('\\t%%s: %%s' %% (k, 'yes' if v.get(k) else 'no'))
elif a[0] == 'scan':
    d.setdefault(%r, dict(name='Caixa \\u00c1udio', icon='audio-card', Paired=False, Connected=False))
    d.setdefault(%r, dict(name='Phone', icon='phone', Paired=False, Connected=False))
    d.setdefault('AA:BB:CC:DD:EE:03', dict(name='AA-BB-CC-DD-EE-03', icon='audio-card', Paired=False, Connected=False))
    save(); time.sleep(1)
elif a[0] == 'trust' and a[1] in d:
    d[a[1]]['Trusted'] = True; save()
elif a[0] == 'connect' and a[1] in d and d[a[1]].get('slow'):
    lock.close(); time.sleep(1)         # out of reach
elif a[0] == 'pair' and d.get(a[1], {}).get('nopair'):
    pass                                # earbuds that connect without keeping a pairing
elif a[0] in ('pair', 'connect', 'disconnect') and a[1] in d:
    d[a[1]]['Paired' if a[0] == 'pair' else 'Connected'] = a[0] != 'disconnect'; save()
elif a[0] == 'remove':
    d.pop(a[1], None); save()
''' % (sys.executable, ROOT + '/db', ROOT + '/calls', BOX, PHONE)
with open(ROOT + '/bin/bluetoothctl', 'w') as f: f.write(FAKE)
os.chmod(ROOT + '/bin/bluetoothctl', 0o755)
with open(ROOT + '/bin/rfkill', 'w') as f: f.write('#!/bin/sh\n')
os.chmod(ROOT + '/bin/rfkill', 0o755)
json.dump({}, open(ROOT + '/db', 'w'))
open(ROOT + '/db.power', 'w').write('off')
env = dict(os.environ, PATH=ROOT + '/bin:' + os.environ['PATH'], RX3_ROOT=ROOT, RX3_BT_FILE=ROOT + '/saved',
           RX3_BT_RETRY='2', RX3_BT_PLAY="sh -c '[ ! -e %s/no-alsa ] && cat >>%s/{mac_}.raw'" % (ROOT, ROOT))


@contextlib.contextmanager
def devices():
    """The stand-in's devices, to change."""
    with open(ROOT + '/db.lock', 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        with open(ROOT + '/db') as f: d = json.load(f)
        yield d
        with open(ROOT + '/db', 'w') as f: json.dump(d, f)


def start():
    return subprocess.Popen([sys.executable, HERE + '/../handoff/rx3-bt.py'], env=env, stdout=open(ROOT + '/log', 'a'),
                            stderr=subprocess.STDOUT)


def wait(what, ok, seconds=6):
    global fails
    t = time.monotonic() + seconds
    while time.monotonic() < t:
        try:
            if ok():
                return
        except OSError:
            pass
        time.sleep(0.05)
    fails += 1
    print('FAIL', what, state() if os.path.exists(ROOT + '/tmp/rx3-bt') else '')


def state(): return open(ROOT + '/tmp/rx3-bt', encoding='latin-1').read().splitlines()[1:]
def link(): return open(ROOT + '/tmp/rx3-bt', encoding='latin-1').readline().split()[1]
def power(): return open(ROOT + '/db.power').read()
def calls(): return open(ROOT + '/calls').read().splitlines() if os.path.exists(ROOT + '/calls') else []
def saved(): return open(ROOT + '/saved').read().strip()


def send(line):
    fd = os.open(ROOT + '/tmp/rx3-bt-cmd', os.O_WRONLY | os.O_NONBLOCK)
    os.write(fd, (line + '\n').encode())
    os.close(fd)


def sound(sample, blocks=40):
    """What the player shim writes: 64 frames at a time, S24_LE stereo."""
    fd = os.open(ROOT + '/tmp/rx3-bt-audio', os.O_RDWR | os.O_NONBLOCK)
    for _ in range(blocks):
        try: os.write(fd, sample * 128)
        except BlockingIOError: pass
        time.sleep(0.003)
    os.close(fd)


fails = 0
p = start()
try:
    wait('ready, off', lambda: link() == 'OFF' and state() == ['S '])
    wait('nothing remembered, nothing tried', lambda: calls() == [])
    send('open')
    wait('opening turns it on and searches', lambda: power() == 'on' and 'W' in state())
    wait('only the speaker is listed, its name readable', lambda: [l for l in state() if l[0] == 'D'] == ['D %s - Caixa \xc1udio' % BOX])
    wait('on, nothing connected', lambda: link() == 'DISCONNECTED')
    send('stop')
    wait('closed with nothing connected: off', lambda: power() == 'off' and link() == 'OFF')
    send('open'); send('tap junk'); send('rm -rf /'); send('tap ' + BOX)
    wait('paired, trusted, connected', lambda: [c for c in calls() if c.split()[0] in ('pair', 'trust', 'connect')]
         == ['pair ' + BOX, 'connect ' + BOX, 'trust ' + BOX])
    connected = ['S ', 'D %s C Caixa \xc1udio' % BOX]
    wait('shown connected', lambda: state() == connected and link() == 'CONNECTED')
    wait('remembered', lambda: saved() == BOX)
    raw = ROOT + '/AA_BB_CC_DD_EE_01.raw'
    wait('the player is started', lambda: os.path.exists(raw))
    sound(b'\x00\x00\x40\x00')
    wait('the master reaches it', lambda: os.path.getsize(raw) == 40 * 512)
    send('scan')
    wait('no search over music', lambda: state()[0] == 'S Stop the music, then REFRESH to search')
    time.sleep(2.2)
    send('scan')
    wait('search once it stops', lambda: state()[:2] == ['S ', 'W'])
    send('stop')
    wait('closing with a speaker: stays on', lambda: 'W' not in state() and link() == 'CONNECTED' and power() == 'on')
    # The speaker goes away: not chased while music plays, then reconnected.
    n = calls().count('connect ' + BOX)
    sound(b'\x00\x00\x40\x00', 400)
    with devices() as d: d[BOX]['Connected'] = False
    sound(b'\x00\x00\x40\x00', 1800)
    wait('not reconnected over music', lambda: calls().count('connect ' + BOX) == n, 0.1)
    wait('reconnected when it is quiet', lambda: calls().count('connect ' + BOX) > n and link() == 'CONNECTED', 12)
    # A restart reconnects to it.
    p.terminate(); p.wait(5)
    with devices() as d: d[BOX]['Connected'] = False
    os.unlink(ROOT + '/tmp/rx3-bt')       # a new start of the player has an empty /tmp
    p = start()
    wait('reconnected at start', lambda: link() == 'CONNECTED')
    # BlueZ does not answer for a while: the speaker is still there. The player ends by itself: said, and tried again.
    open(ROOT + '/db.mute', 'w').close(); send('open'); time.sleep(2.5)
    wait('no answer is not a disconnect', lambda: link() == 'CONNECTED', 0.1)
    send('stop'); time.sleep(0.5); os.unlink(ROOT + '/db.mute')
    wait('nor a reason to turn it off', lambda: saved() == BOX and power() == 'on', 0.1)
    open(ROOT + '/no-alsa', 'w').close(); subprocess.run(['pkill', '-P', str(p.pid)])
    wait('no sound is said', lambda: state()[0].startswith('S No sound'))
    os.unlink(ROOT + '/no-alsa')
    wait('and it comes back', lambda: state()[0] == 'S ', 10)
    send('open'); send('disconnect ' + BOX)
    wait('disconnected, still mine', lambda: saved() == '' and link() == 'DISCONNECTED' and 'D %s P Caixa \xc1udio' % BOX in state())
    send('stop')
    wait('then closing turns it off', lambda: power() == 'off' and link() == 'OFF' and calls()[-1] == 'power off')
    n = len(calls()); time.sleep(2.5)
    wait('and it is left alone', lambda: len(calls()) == n, 0.1)
    send('open'); send('forget ' + BOX)
    wait('forgotten', lambda: 'remove ' + BOX in calls() and not any(' P ' in l for l in state()))
    # Earbuds that connect without keeping a pairing: still mine afterwards. One that does not answer: never mine.
    def device(mac, **how):
        with devices() as d: d[mac] = dict(name=mac[-2:], icon='audio-headset', Paired=False, Connected=False, **how)
    buds, far = 'AA:BB:CC:DD:EE:04', 'AA:BB:CC:DD:EE:05'
    device(buds, nopair=True); device(far, nopair=True, slow=True)
    send('tap ' + buds)
    wait('connected without a pairing', lambda: link() == 'CONNECTED')
    send('disconnect ' + buds)
    wait('still mine after DISCONNECT', lambda: 'D %s P 04' % buds in state())
    send('tap ' + far)
    wait('dots on the row while connecting', lambda: 'W ' + far in state())
    wait('and never mine when it fails', lambda: state()[0] == 'S Could not connect' and 'D %s - 05' % far in state())
finally:
    p.kill()
print('test-bt: ok' if not fails else '%d check(s) failed (log: %s/log)' % (fails, ROOT))
sys.exit(fails > 0)
