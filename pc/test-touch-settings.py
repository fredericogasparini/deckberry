#!/usr/bin/env python3
"""Drive rx3-touch-bridge --replay through the SETTINGS screen and check what it does (PC only).

    python3 pc/test-touch-settings.py      (needs gcc)

It builds the bridge for a new temporary folder that stands in for the chroot, with a picture that has only the browse
screens' grey header, so the top bar is there. Points are firmware pixels (settings-ui.h).
"""
import os, struct, subprocess, sys, tempfile, time
SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'handoff', 'touch-bridge.c')
ROOT = tempfile.mkdtemp(prefix='rx3-test-'); TB = ROOT + '/touch-bridge'
subprocess.run(['gcc', '-O2', '-Wall', '-Wno-misleading-indentation', '-Wno-unused-function', '-DRX3_ROOT_PATH="%s"' % ROOT, '-o', TB, SRC], check=True)
os.mkdir(ROOT + '/dev'); os.mkdir(ROOT + '/tmp')
row = b'\x18\x18\x18\0' * 1280
SNAP = 1280 * 800 * 4   # fb-frame.h: the finished frame is after the live picture
open(ROOT + '/dev/fb0', 'wb').write(bytes(SNAP) + row * 50 + bytes(1280 * 750 * 4) + bytes(4096))
for f in ('/dev/rx3-control', '/touch', '/priv'): os.mkfifo(ROOT + f)
ctl, touch, priv = (os.open(ROOT + f, os.O_RDWR | os.O_NONBLOCK) for f in ('/dev/rx3-control', '/touch', '/priv'))
conf = ROOT + '/rx3-settings.conf'
env = dict(os.environ, RX3_PRIV=ROOT + '/priv', RX3_SETTINGS=conf, RX3_TEMPO_WHOLE_BPM='1', RX3_BROWSE_BACK='1', RX3_SEARCH_LATIN='1',
           RX3_QUANTIZE='on', RX3_RMX='1', RX3_JOG_SCALE='0.85', RX3_JOG_DEADZONE='5', RX3_FILTER='', RX3_FB='/nonexistent',
           RX3_USB_WRITE='1')
env.pop('RX3_FIT', None)
p = subprocess.Popen([TB, '--replay', ROOT + '/touch'], stdin=subprocess.PIPE, stderr=open(ROOT + '/log', 'w'), env=env)
def ev(t, c, v): p.stdin.write(struct.pack('llHHi', 0, 0, t, c, v))
def syn(): ev(0, 0, 0); p.stdin.flush(); time.sleep(0.05)
def down(x, y, s=0): ev(3, 0x2f, s); ev(3, 0x35, x); ev(3, 0x36, y); ev(3, 0x39, 1); syn()
def move(x, y): ev(3, 0x2f, 0); ev(3, 0x35, x); ev(3, 0x36, y); syn()
def up(s=0): ev(3, 0x2f, s); ev(3, 0x39, -1); syn()
def tap(x, y): down(x, y); up()
def drain(fd):
    b = b''
    while True:
        try: b += os.read(fd, 65536)
        except BlockingIOError: return b
def keys(): return [r[:2] for r in struct.iter_unpack('iiiifi', drain(ctl))]
def state():
    b = open(ROOT + '/dev/rx3-ui-state', 'rb').read(); v = struct.unpack_from('IIiiiIiiiIii', b)
    return dict(hold=v[5], open=v[7], scroll=v[8], changed=v[9], text=[b[48 + 12 * i:60 + 12 * i].split(b'\0')[0].decode() for i in range(23)])
fails = 0
def check(what, ok):
    global fails
    if not ok: fails += 1; print('FAIL', what, state())
MENU, RMX, JOG, PREV, NEXT = (1145, 25), 10, 13, 1000, 1200
H = [124, 68, 68, 68, 44, 68, 68, 44, 68, 68, 68, 68, 44, 68, 68, 68, 44, 68, 44, 68, 68, 68, 68]
def y(i, scroll=0): return 80 + sum(H[:i]) + H[i] // 2 - scroll
# The player's screen, as rx3_screen() tells it: the browse header, or the size of a white title (0 lit samples: OTHER).
def screen(name):
    top = bytearray(row * 50) if name == 'browse' else bytearray(1280 * 50 * 4)
    if name in ('shortcut', 'utility'):
        top[(25 * 1280 + 50) * 4:(25 * 1280 + 50) * 4 + 3] = b'\x95\x95\x95'
        for k in range({'shortcut': 147, 'utility': 87}[name]):
            o = ((8 + 2 * (k // 50)) * 1280 + 2 * (k % 50) + 100) * 4; top[o:o + 3] = b'\xff\xff\xff'
    with open(ROOT + '/dev/fb0', 'r+b') as f: f.seek(SNAP); f.write(top)
def hold(p, s=0): down(*p, s); time.sleep(0.6); up(s)
# On the Pi the bridge gets only the settings input-hotplug.sh names.
H_ = os.path.dirname(SRC); hot = open(H_ + '/input-hotplug.sh').read()
import re
for e in re.findall(r'SET_CHOICE,0,"(\w+)"', open(H_ + '/settings-ui.h').read()): check(e + ' in input-hotplug.sh', '-E %s=' % e in hot)
time.sleep(0.3)
check('closed at start', state()['open'] == 0 and state()['text'][JOG] == '0.85'); keys()
# A finger on the player's picture is let go when MENU opens the list.
tap(*MENU); check('a tap is the player\'s MENU', state()['open'] == 0 and keys() == [(0x206, 0), (0x206, 2)])
down(600, 400); drain(touch); hold(MENU, 1); time.sleep(0.2); r = drain(touch)
check('open', state()['open'] == 1); check('MENU held sends no key', keys() == [])
check('the touch underneath is released', len(r) >= 6 and r[-6] == 0); up()
# Taps stay in the list and change a choice; back to where it was is no change at all.
drain(touch); tap(1100, y(0)); tap(200, y(0)); check('the meters are only to look at', state()['open'] == 1 and state()['changed'] == 0 and keys() == [])
down(600, 500); move(600, 400); move(600, 300); up()   # RMX is under the first screenful
tap(NEXT, y(RMX, 200)); check('RMX off', state()['text'][RMX] == 'OFF' and state()['changed'] == 1 << RMX)
check('no touch reaches the player', drain(touch) == b'')
tap(PREV, y(RMX, 200)); check('RMX back on: nothing pending', state()['changed'] == 0)
tap(300, y(RMX, 200)); check('a label is not a button', state()['changed'] == 0)
# A drag scrolls, and changes nothing.
down(NEXT, y(RMX, 200)); move(NEXT, y(RMX, 200) - 100); move(NEXT, y(RMX, 200) - 200); up()
check('drag', state()['scroll'] == 400 and state()['changed'] == 0)
tap(NEXT, y(JOG, 400)); check('a value set by hand, then AUTO', state()['text'][JOG] == 'AUTO' and state()['changed'] == 1 << JOG)
# Close and open: still pending. A short press on RESTART does nothing. DISCARD drops the change.
tap(1225, 30); check('X closes', state()['open'] == 0); hold(MENU); check('still pending', state()['changed'] == 1 << JOG)
tap(1100, 750); check('a tap on RESTART does nothing', drain(priv) == b'' and state()['open'] == 1 and not os.path.exists(conf))
down(1100, 750); time.sleep(1.2); up(); check('nor do 1.2 s', drain(priv) == b'' and state()['hold'] == 0)
tap(850, 750); check('DISCARD', state()['changed'] == 0 and state()['text'][JOG] == '0.85')
# Links, and the bar's other buttons.
SHORT, MDOWN, MUP = [(0x210, 0), (0x210, 2)], [(0x206, 0)], [(0x206, 2)]
tap(300, y(1)); check('Shortcut: the list waits for it', state()['open'] == 1 and keys() == SHORT)
screen('shortcut'); time.sleep(0.2); check('Shortcut is up', state()['open'] == 0 and keys() == [])
hold(MENU); tap(300, y(1)); time.sleep(0.2); check('Shortcut again: stays in it', state()['open'] == 0 and keys() == [])
hold(MENU); tap(*MENU); check('closing over Shortcut leaves it', state()['open'] == 1 and keys() == SHORT)
screen('browse'); time.sleep(0.2); check('and the list is gone', state()['open'] == 0 and keys() == [])
hold(MENU); tap(300, y(2)); check('Firmware settings: MENU held', state()['open'] == 1 and keys() == MDOWN)
time.sleep(1); check('until it is up', keys() == []); screen('utility'); time.sleep(0.2); check('let go', state()['open'] == 0 and keys() == MUP)
hold(MENU); tap(300, y(2)); time.sleep(0.2); check('Firmware settings again: stays', state()['open'] == 0 and keys() == [])
hold(MENU); tap(1225, 30); check('X over it: MENU held', state()['open'] == 1 and keys() == MDOWN)
screen('shortcut'); time.sleep(0.2); check('Shortcut was under it: left too', state()['open'] == 1 and keys() == MUP + SHORT)
screen('browse'); time.sleep(0.2); check('back', state()['open'] == 0 and keys() == [])
hold(MENU); tap(300, y(2)); time.sleep(2.8); check('never comes up: let go, list closed', state()['open'] == 0 and keys() == MDOWN + MUP)
hold(MENU); tap(815, 25); check('SOURCE closes the list', state()['open'] == 0 and keys() == [(0x201, 0), (0x201, 2)])
down(881, 25); time.sleep(0.8); check('BROWSE held: no SHORTCUT', keys() == []); up(); check('BROWSE', keys() == [(0x202, 0), (0x202, 2)])
# Master record: on the chosen stick, START and STOP; the shim says when it is running.
def records(): return [r[2] for r in struct.iter_unpack('iiiifi', drain(ctl)) if r[0] == 0xFFFB]
def rec_state(t):
    with open(ROOT + '/tmp/rx3-rec', 'w') as f: f.write(t + '\n')
    time.sleep(0.4)
def stick(n, there=True, rw=True):
    p = ROOT + '/tmp/rx3-labels/usb%d' % n
    if there:
        with open(p, 'w') as f: f.write('STICK%d\n' % n)
        if rw: open(p + '.rw', 'w').close()
    else:
        for q in (p, p + '.rw'):
            if os.path.exists(q): os.unlink(q)
    time.sleep(0.4)
os.mkdir(ROOT + '/tmp/rx3-labels'); DEV, REC = 5, 6
hold(MENU); time.sleep(0.4); keys()
check('no stick', state()['text'][DEV] == 'NO USB'); tap(1100, y(REC)); check('nothing to record on', records() == [])
stick(2, rw=False); tap(1100, y(REC)); check('not on one that cannot be written', records() == []); stick(2); check('the stick there is', state()['text'][DEV] == 'USB2')
stick(1); tap(NEXT, y(DEV)); time.sleep(0.4); check('the other one', state()['text'][DEV] == 'USB1' and state()['changed'] == 0)
tap(1100, y(REC)); tap(1100, y(REC)); check('START, once', records() == [1] and state()['text'][REC] == 'START')
rec_state('1'); check('recording', state()['text'][REC] == 'STOP')
tap(NEXT, y(DEV)); time.sleep(0.4); check('the stick stays while it records', state()['text'][DEV] == 'USB1')
tap(1100, y(REC)); check('STOP', records() == [0]); rec_state('0'); check('stopped', state()['text'][REC] == 'START')
tap(1100, y(REC)); time.sleep(3.4); check('it did not start', records() == [1] and state()['text'][REC] == 'FAILED')
tap(*MENU); hold(MENU); time.sleep(0.4); check('FAILED is forgotten', state()['text'][REC] == 'START'); tap(*MENU); stick(1, False); stick(2, False); keys()
# Save logs to USB: a tap asks for it, and the button shows what the script wrote; not an old result.
LOGS = 19
def result(t):
    with open(ROOT + '/tmp/new', 'w') as f: f.write(t + '\n')
    os.rename(ROOT + '/tmp/new', ROOT + '/tmp/rx3-save-logs'); time.sleep(0.4)
result('SAVED OLD'); hold(MENU); down(300, 700); move(300, 100); up(); sc = state()['scroll']; check('SAVE', state()['text'][LOGS] == 'SAVE')
tap(300, y(LOGS, sc)); check('its label is not a button', drain(priv) == b'')
tap(1100, y(LOGS, sc)); time.sleep(0.3); check('saving', drain(priv) == b'logs\n' and state()['text'][LOGS] == 'SAVING')
tap(1100, y(LOGS, sc)); check('once at a time', drain(priv) == b'')
result('SAVING'); check('still', state()['text'][LOGS] == 'SAVING'); result('SAVED USB1'); check('done', state()['text'][LOGS] == 'SAVED USB1')
tap(1100, y(LOGS, sc)); result('NO STICK'); check('again', drain(priv) == b'logs\n' and state()['text'][LOGS] == 'NO STICK')
tap(*MENU); hold(MENU); check('SAVE again', state()['text'][LOGS] == 'SAVE' and state()['changed'] == 0); tap(*MENU); keys()
# About: over the list; its X and a tap beside it go back to the list where it was, MENU closes both.
hold(MENU); down(300, 700); move(300, 100); up(); down(300, 700); move(300, 100); up(); sc = state()['scroll']; tap(300, y(22, sc)); check('About', state()['open'] == 3)
tap(600, 400); down(600, 600); move(600, 200); up(); check('nothing under it moves', state()['open'] == 3 and state()['scroll'] == sc and state()['changed'] == 0)
tap(1070, 150); check('X: back to the list', state()['open'] == 1 and state()['scroll'] == sc)
tap(300, y(22, sc)); tap(60, 400); check('beside it: the same', state()['open'] == 1 and state()['scroll'] == sc)
tap(300, y(22, sc)); keys(); tap(*MENU); check('MENU closes both', state()['open'] == 0 and keys() == [])
# Bluetooth speaker: the window sends rx3-bt.py what was tapped, by the address in the row it draws.
os.mkfifo(ROOT + '/tmp/rx3-bt-cmd'); bt = os.open(ROOT + '/tmp/rx3-bt-cmd', os.O_RDWR | os.O_NONBLOCK)
with open(ROOT + '/tmp/rx3-bt', 'w') as f: f.write('B CONNECTED\nS x\nD AA:BB:CC:DD:EE:01 C One\nD AA:BB:CC:DD:EE:02 P Two\nD AA:BB:CC:DD:EE:03 - New\n')
tap(*MENU); hold(MENU); keys()
BT, sc = 3, state()['scroll']
# Rows: my devices at 184 and 252, the others' heading, then 356 (settings-ui.h bt_row_y).
tap(300, y(BT, sc)); check('Bluetooth window', state()['open'] == 4 and drain(bt) == b'open\n')
tap(400, 214); check('the connected row disconnects', drain(bt) == b'disconnect AA:BB:CC:DD:EE:01\n')
tap(400, 282); check('a row of mine connects', drain(bt) == b'tap AA:BB:CC:DD:EE:02\n')
tap(1000, 214); check('disconnect', drain(bt) == b'disconnect AA:BB:CC:DD:EE:01\n')
tap(1050, 282); check('the bin forgets', drain(bt) == b'forget AA:BB:CC:DD:EE:02\n')
tap(1000, 384); check('not paired: a tap, no button', drain(bt) == b'tap AA:BB:CC:DD:EE:03\n')
tap(400, 484); check('an empty row', drain(bt) == b'')
tap(250, 728); check('refresh', drain(bt) == b'scan\n')
down(600, 600); move(600, 200); up(); check('nothing under it moves', state()['open'] == 4 and state()['scroll'] == sc and drain(bt) == b'')
tap(1070, 100); check('X: back to the list', state()['open'] == 1 and state()['scroll'] == sc and drain(bt) == b'stop\n')
tap(300, y(BT, sc)); drain(bt); tap(*MENU); check('MENU closes both', state()['open'] == 0 and drain(bt) == b'stop\n'); keys()
# Turn off: 3 s. It is near the end of the list.
hold(MENU); down(300, 700); move(300, 100); up(); down(300, 700); move(300, 100); up(); sc = state()['scroll']
down(1100, y(21, sc)); time.sleep(2.5); check('not at 2.5 s', drain(priv) == b''); time.sleep(0.8); up(); check('Turn off', drain(priv) == b'poweroff\n')
# RESTART: saves only what changed, then asks for the restart, and takes no more touches.
tap(*MENU); hold(MENU); down(600, 500); move(600, 300); up(); tap(NEXT, y(RMX, 200))
down(1100, 750); time.sleep(2.2); up()
check('restart', drain(priv) == b'restart\n' and state()['open'] == 2)
check('saved', os.path.exists(conf) and open(conf).read().splitlines()[1:] == ['RX3_RMX=0'])
tap(*MENU); check('waits for the restart', state()['open'] == 2)
p.stdin.close(); p.wait(5)
print('test-touch-settings: ok' if not fails else '%d check(s) failed (log: %s/log)' % (fails, ROOT)); sys.exit(fails > 0)
