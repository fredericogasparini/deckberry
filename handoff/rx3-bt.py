#!/usr/bin/env python3
"""rx3-bt.py -- the Bluetooth speaker: what the SETTINGS window asks for, and the master playing on it.

Started by rx3-start.sh as unit rx3-bt (as root; pc/run.sh starts it on the PC). In the chroot's /tmp:
  rx3-bt-audio  FIFO, the player shim's copy of the master (bt-tee.h), S24_LE stereo at 44.1 kHz
  rx3-bt-cmd    FIFO, from the touch bridge: open, stop, scan, tap MAC, disconnect MAC, forget MAC
  rx3-bt        what the window and the list show (settings-ui.h bt_read): "B <CONNECTED|DISCONNECTED|OFF>",
                "S <what went wrong>", "W" while turning on or searching, "W <MAC>" while connecting, then "D <MAC> <C|P|-> <name>"
It talks to BlueZ with bluetoothctl and plays through BlueALSA; the controller's outputs are not touched.
Opening the window turns Bluetooth on and searches; closing it with no speaker connected turns it off. The speaker
in use is remembered in RX3_BT_FILE and connected again at the next start. It never searches while music plays, and
does not reconnect by itself while music plays or while the window is open (a try on an absent speaker would hold up
the taps).
RX3_BT_PLAY replaces the command that plays ({mac}, {mac_}: with underscores), as pc/run.sh does.
"""
import fcntl
import itertools
import os
import re
import select
import shlex
import shutil
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import termios
import threading
import time

MAC = re.compile(r'([0-9A-F]{2}:){5}[0-9A-F]{2}')
PLAY = os.environ.get('RX3_BT_PLAY') or ('aplay -q -D bluealsa:DEV={mac},PROFILE=a2dp -t raw -f S24_LE -c 2 -r 44100'
                                         ' --buffer-time=100000')
PIPE = 16384            # of the FIFO and of the player's stdin: about 45 ms each
# shortcut: the speaker's clock is not the controller's, so what piles up past this is thrown away (a click now and
# then). If that is heard on the Pi, resample instead.
LAG = 12288
RETRY = float(os.environ.get('RX3_BT_RETRY', '20'))     # seconds between tries to reach the remembered speaker
SCAN_S = 12
INFO_S = 5              # how often BlueZ is asked about the speaker while the window is closed: each time is a new process
NO_SOUND = 'No sound: is BlueALSA running?'


class Bt:
    def __init__(self, root, saved_file):
        tmp = root + '/tmp'
        self.state_file, self.saved_file = tmp + '/rx3-bt', saved_file
        self.audio, self.cmd = self.fifo(tmp + '/rx3-bt-audio'), self.fifo(tmp + '/rx3-bt-cmd')
        try:
            self.saved = open(saved_file).read().strip()
        except OSError:
            self.saved = ''
        if not MAC.fullmatch(self.saved):
            self.saved = ''
        self.found = {}             # MAC -> (name, paired, connected), in the order first seen
        self.window = self.connected = self.powered = False
        self.next_power = 0
        self.scanning = self.player = None
        self.note = ''          # what went wrong, shown in the window
        self.busy = False       # turning on or connecting: the window animates dots
        self.last_loud = -1e9
        self.next_try = self.next_play = self.next_info = self.play_since = 0
        self.not_audio = set()      # phones, watches...: not asked about again
        self.written = None
        try:
            fcntl.fcntl(self.audio, fcntl.F_SETPIPE_SZ, PIPE)
        except OSError:
            pass

    @staticmethod
    def fifo(path):
        try:
            os.mkfifo(path, 0o600)
        except FileExistsError:
            pass
        fd = os.open(path, os.O_RDWR | os.O_NONBLOCK | os.O_NOFOLLOW)
        if not stat.S_ISFIFO(os.fstat(fd).st_mode):
            sys.exit('rx3-bt: %s is not a FIFO' % path)
        if os.geteuid() == 0:       # the chroot's /tmp belongs to the player's account, which writes these
            owner = os.stat(os.path.dirname(path))
            os.fchown(fd, owner.st_uid, owner.st_gid)
        return fd

    @staticmethod
    def write_file(path, text):
        """A new file moved into place: root never writes through a link someone else made."""
        fd, tmp = tempfile.mkstemp(dir=os.path.dirname(path))
        os.write(fd, text.encode('latin-1', 'replace'))
        os.fchmod(fd, 0o644)
        os.close(fd)
        os.replace(tmp, path)

    # ---- BlueZ ----
    @staticmethod
    def ctl(*args, timeout=15):
        try:
            return subprocess.run(['bluetoothctl', *args], capture_output=True, text=True, errors='replace',
                                  timeout=timeout).stdout
        except (OSError, subprocess.TimeoutExpired):
            return ''

    def info(self, mac):
        d = {}
        for line in self.ctl('info', mac, timeout=5).splitlines():
            k, _, v = line.strip().partition(': ')
            d.setdefault(k, []).append(v)
        return d

    def is_connected(self, mac):
        d = self.info(mac)
        return d.get('Connected') == ['yes'] if d else self.connected and mac == self.saved     # no answer: as it was

    def radio_on(self):
        if shutil.which('rfkill'):
            subprocess.run(['rfkill', 'unblock', 'bluetooth'], capture_output=True)
        self.ctl('power', 'on')
        self.check_power()
        return self.powered

    def radio_off(self):
        self.stop_play()
        self.ctl('power', 'off')
        self.check_power()
        self.connected = False
        self.found = {m: (d[0], d[1], False) for m, d in self.found.items()}

    def check_power(self):
        self.powered = 'Powered: yes' in self.ctl('show', timeout=5)
        self.next_power = time.monotonic() + 5

    def refresh(self):
        """The audio devices BlueZ knows: paired ones, and those a search has turned up."""
        seen = set()
        for line in self.ctl('devices', timeout=5).splitlines():
            part = line.split(' ', 2)
            if len(part) < 3 or part[0] != 'Device' or not MAC.fullmatch(part[1]):
                continue
            seen.add(part[1])
            if part[2] == part[1].replace(':', '-') or part[1] in self.not_audio:
                continue        # without a name yet, or not a speaker
            d = self.info(part[1])
            if d.get('Icon', [''])[0].startswith('audio-') or any(u.startswith('Audio Sink') for u in d.get('UUID', [])):
                name = ''.join(c for c in part[2] if c.isprintable())[:32]
                self.found[part[1]] = (name, 'yes' in d.get('Paired', []) + d.get('Trusted', []),
                                       d.get('Connected') == ['yes'])
            elif 'Icon' in d or 'UUID' in d:
                self.not_audio.add(part[1])
        if seen:                # BlueZ forgets what a search found after a while: a tap on it would only fail
            self.found = {m: d for m, d in self.found.items() if d[1] or m in seen}

    def stop_scan(self):
        if self.scanning:
            self.scanning.terminate()
            self.scanning.wait()
            self.scanning = None

    def remember(self, saved):
        self.saved = saved
        self.write_file(self.saved_file, saved + '\n')

    # ---- the window's commands ----
    def command(self, line):
        verb, _, mac = line.partition(' ')
        with_mac = verb in ('tap', 'disconnect', 'forget')
        if not (with_mac or verb in ('open', 'stop', 'scan')) or with_mac != bool(MAC.fullmatch(mac)):
            return
        self.note = ''
        if verb == 'open':
            self.window = True
            self.scan()
        elif verb == 'scan':
            self.scan()
        elif verb == 'stop':
            self.close()
        elif verb == 'disconnect':
            self.ctl('disconnect', mac)
            if self.saved == mac:
                self.remember('')
            self.stop_play()
            self.connected = False
            self.refresh()
        elif verb == 'forget':
            self.ctl('remove', mac)
            self.found.pop(mac, None)
            if self.saved == mac:
                self.remember('')
        else:
            self.tap(mac)

    def scan(self):
        """The window came up, or REFRESH: Bluetooth on, and a new search unless music plays."""
        self.stop_scan()
        self.busy = True
        self.publish()
        on = self.radio_on()
        self.busy = False
        if not on:
            self.note = 'Could not turn Bluetooth on'
            return
        self.found = {m: d for m, d in self.found.items() if d[1]}
        self.refresh()
        if self.playing():
            self.note = 'Stop the music, then REFRESH to search'
            return
        self.scanning = subprocess.Popen(['bluetoothctl', '--timeout', str(SCAN_S), 'scan', 'on'],
                                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def close(self):
        """The window was closed: with no speaker connected, Bluetooth goes off and stays off."""
        self.window = False
        self.stop_scan()
        self.refresh()
        here = [m for m, d in self.found.items() if d[2]]
        if MAC.fullmatch(self.saved) and self.is_connected(self.saved):
            return
        if here:                    # it connected by itself
            self.remember(here[0])
            return
        self.remember('')
        self.radio_off()

    def tap(self, mac):
        self.stop_scan()
        self.busy = mac                     # dots on its row at once
        self.publish()
        ok = self.connect(mac) if self.radio_on() else False
        self.busy = False
        if ok:
            self.ctl('trust', mac)          # only what did connect: it is listed as mine from now on
            self.remember(mac)
            self.connected = True
        else:
            self.note = 'Could not connect' if self.powered else 'Could not turn Bluetooth on'
        self.refresh()

    def connect(self, mac):
        if self.is_connected(mac):
            return True
        if MAC.fullmatch(self.saved) and self.saved != mac and self.is_connected(self.saved):
            self.ctl('disconnect', self.saved)
        if self.info(mac).get('Paired') != ['yes']:
            self.ctl('pairable', 'on')      # without it BlueZ keeps no key, and the pairing is lost
            self.log('pair', self.ctl('--agent', 'NoInputNoOutput', 'pair', mac, timeout=25))
        self.log('connect', self.ctl('connect', mac, timeout=20))
        return self.is_connected(mac)

    @staticmethod
    def log(what, out):
        """BlueZ's last word, for rx3-bt.log: why a speaker did not pair or connect."""
        lines = [x for x in out.splitlines() if x.strip()]
        print('rx3-bt: %s: %s' % (what, lines[-1] if lines else 'no answer'), flush=True)

    # ---- the sound ----
    def playing(self):
        return time.monotonic() - self.last_loud < 2

    def pump(self):
        """Its own thread: always reads the FIFO, so it knows whether music plays, and hands it to the player."""
        while True:
            select.select([self.audio], [], [])
            p = self.player
            time.sleep(0.005 if p else 0.03)    # gather blocks: the shim writes some 700 small ones a second
            try:
                queued = struct.unpack('i', fcntl.ioctl(self.audio, termios.FIONREAD, b'\0\0\0\0'))[0]
                if p and queued > LAG:
                    os.read(self.audio, (queued - LAG // 3) // 8 * 8)
                data = os.read(self.audio, 4096 if p else PIPE)
            except BlockingIOError:             # someone else read it
                continue
            if data[2::4].translate(None, b'\x00\xff'):     # louder than about -42 dB: the top byte of a sample
                self.last_loud = time.monotonic()
            if p:
                try:
                    p.stdin.write(data)
                except (OSError, ValueError):
                    pass                                    # it is gone: tick() starts another

    def start_play(self):
        mac = self.saved
        try:
            p = subprocess.Popen(shlex.split(PLAY.format(mac=mac, mac_=mac.replace(':', '_'))), stdin=subprocess.PIPE,
                                 bufsize=0)
            fcntl.fcntl(p.stdin, fcntl.F_SETPIPE_SZ, PIPE)
        except OSError as e:
            print('rx3-bt: cannot play: %s' % e, flush=True)
            return
        self.player = p

    def stop_play(self):
        p, self.player = self.player, None
        if p:
            p.kill()
            p.wait()

    # ---- the loop ----
    def tick(self):
        now = time.monotonic()
        if now >= self.next_power:
            self.check_power()
        if self.scanning and self.scanning.poll() is not None:
            self.scanning = None
        dead = self.player and self.player.poll() is not None      # also how a speaker that went away shows first
        if self.window or dead or now >= self.next_info:
            self.next_info = now + INFO_S
            self.connected = bool(MAC.fullmatch(self.saved)) and self.is_connected(self.saved)
        if self.connected:
            if dead and self.note != NO_SOUND:
                self.note = NO_SOUND
                print('rx3-bt: the player ended by itself; trying again', flush=True)
            elif self.note == NO_SOUND and not dead and now - self.play_since > 2:
                self.note = ''
            if (not self.player or dead) and now >= self.next_play:
                self.next_play = now + 2
                self.play_since = now
                if self.note != NO_SOUND:
                    print('rx3-bt: the master plays on %s' % self.saved, flush=True)
                self.start_play()
        else:
            if self.note == NO_SOUND:
                self.note = ''
            if self.player:         # it may have held the pump up: let that hear whether music plays before a try
                self.next_try = max(self.next_try, now + 3)
            self.stop_play()
            if MAC.fullmatch(self.saved) and now >= self.next_try and not self.window and not self.playing():
                self.next_try = now + RETRY
                self.radio_on()
                self.ctl('connect', self.saved, timeout=20)
                self.next_info = 0
        if self.window:
            self.refresh()
        self.publish()

    def publish(self):
        link = 'CONNECTED' if self.connected else 'DISCONNECTED' if self.powered else 'OFF'
        error = self.note if shutil.which('bluetoothctl') else 'Bluetooth is not available'
        text = 'B %s\nS %s\n' % (link, error)
        if isinstance(self.busy, str):
            text += 'W %s\n' % self.busy    # connecting to this one
        elif self.busy or self.scanning:
            text += 'W\n'
        for mac, (name, paired, connected) in sorted(self.found.items(), key=lambda i: not i[1][1]):
            text += 'D %s %s %s\n' % (mac, 'C' if connected else 'P' if paired else '-', name)
        if text != self.written:
            self.write_file(self.state_file, text)
            self.written = text

    def run(self):
        threading.Thread(target=self.pump, daemon=True).start()
        buf = b''
        due = 0
        while True:
            if select.select([self.cmd], [], [], max(0, due - time.monotonic()))[0]:
                buf += os.read(self.cmd, 4096)
                *lines, buf = buf.split(b'\n')
                for line, _ in itertools.groupby(lines):    # impatient taps on one row count once
                    self.command(line.decode('ascii', 'replace'))
                    self.publish()
                buf = buf[-64:]
            if time.monotonic() >= due:
                self.tick()
                due = time.monotonic() + 1


def main():
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(0))
    here = os.path.dirname(os.path.abspath(__file__))
    bt = Bt(os.environ['RX3_ROOT'], os.environ.get('RX3_BT_FILE') or here + '/rx3-bluetooth')
    print('rx3-bt: ready%s' % (', speaker %s' % bt.saved if bt.saved else ''), flush=True)
    try:
        bt.run()
    finally:
        bt.stop_scan()
        bt.stop_play()


if __name__ == '__main__':
    main()
