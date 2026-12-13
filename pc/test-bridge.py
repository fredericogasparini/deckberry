#!/usr/bin/env python3
"""Feed MIDI to controller-bridge.py and check the player keys it sends (PC only, no controller and no player).

    python3 pc/test-bridge.py
"""
import json, os, struct, subprocess, sys, tempfile, time

BRIDGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'handoff', 'controller-bridge.py')


def run(profile, *messages):
    """The (key, operation, channel, value) records the bridge writes for these MIDI messages, and its saved state."""
    root = tempfile.mkdtemp(prefix='rx3-bridge-test-')
    os.mkdir(root + '/dev'); os.mkdir(root + '/tmp'); os.mkfifo(root + '/dev/rx3-control')
    fifo = os.open(root + '/dev/rx3-control', os.O_RDWR | os.O_NONBLOCK)
    env = {k: v for k, v in os.environ.items() if not k.startswith('RX3_')}
    env.update(RX3_ROOT=root, RX3_CONTROLLER=profile, RX3_MIDI_OUT=root + '/midi-out', RX3_RMX='0')
    p = subprocess.Popen([sys.executable, '-B', BRIDGE, '-'], env=env, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
    try:
        for m in messages:
            p.stdin.write(bytes(m)); p.stdin.flush(); time.sleep(0.05)
        time.sleep(0.6)
        assert p.poll() is None, 'the bridge stopped with %s' % p.returncode
        data = b''
        while True:
            try: data += os.read(fifo, 65536)
            except BlockingIOError: break
        try:
            with open(root + '/tmp/rx3-bridge-state') as f: state = json.load(f)
        except OSError: state = {}
        return [r[:4] for r in struct.iter_unpack('<iiiifi', data)], state
    finally:
        p.kill(); p.wait(); os.close(fifo)


PLAY, CUE, RELOOP, JOG, LOAD = 0x4101, 0x4102, 0x410e, 0x4305, 0x4311
for profile in ('flx4', 'ddj400', 'grv6', 'flx6'):
    keys, _ = run(profile, (0x90, 0x0B, 127), (0x80, 0x0B, 0), (0x91, 0x0C, 127), (0x91, 0x0C, 0),
                  (0x90, 0x4D, 127), (0x90, 0x4D, 0), (0x96, 0x47, 127), (0x96, 0x47, 0))
    for want in ((PLAY, 0, 1, 0), (PLAY, 2, 1, 0), (CUE, 0, 2, 0), (CUE, 2, 2, 0), (RELOOP, 0, 1, 0), (RELOOP, 2, 1, 0),
                 (LOAD, 0, 2, 0), (LOAD, 2, 2, 0)):
        assert want in keys, (profile, want, keys)

# The dead zone: single ticks back and forth of an untouched jog move nothing; a turn does.
keys, _ = run('flx4', *[(0xB0, 0x21, v) for v in (65, 63) * 4])
assert not [k for k in keys if k[0] == JOG], keys
keys, _ = run('flx4', *[(0xB0, 0x21, 70)] * 3)
assert [k for k in keys if k[0] == JOG and k[3] > 0], keys

# Pad mode changes, one after the other, are remembered per deck.
_, state = run('flx4', (0x90, 0x6D, 127), (0x90, 0x1B, 127), (0x91, 0x20, 127), (0x90, 0x6D, 127))
assert state['pad_mode'] == {'1': 0x6D, '2': 0x20}, state
print('test-bridge: ok')
