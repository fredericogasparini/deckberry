#!/usr/bin/env python3
"""Put the project's logo in place of the one the player shows while no track is loaded (called by build-rootfs.sh).

  replace-logo.py ORIGINAL.DAT TARGET.DAT              write ORIGINAL with the logos of logo/ in it as TARGET
  replace-logo.py --original ORIGINAL.DAT TARGET.DAT   put the player's own artwork back

ORIGINAL is the recovered firmware's imagedata.dat (extracted/gui/pset/imagedata/), which is only read; TARGET is the
chroot's copy. The original pixels are checked first, so another firmware version is refused and nothing is written.
Restart the player to see the change. Needs python3-pil.
"""
import hashlib
import os
import struct
import sys
from PIL import Image

LOGOS = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'logo')
# imagedata.dat 1.19: the image's record, its size, and the SHA-256 of its original RGB565 pixels.
IMAGES = (
    (0x112d4, 492, 70, '5d8ea7291e4fafc5c4e68df015b43b635295a62f23b26b5ec6bf15fb43fdd519'),
    (0x0ff94, 560, 92, '02f2441a16880608e0a1cc1f96b6844300701f33a2c333a4dd28cb4522804127'),
)


def rgb565(image):
    return b''.join(struct.pack('<H', (r >> 3) << 11 | (g >> 2) << 5 | b >> 3)
                    for r, g, b in struct.iter_unpack('3B', image.tobytes()))


def replace(data):
    for record, width, height, digest in IMAGES:
        # A record holds the size at +4, the format at +0x18 (2 = RGB565) and the pixels' offset at +0x20.
        if len(data) < record + 0x24 or struct.unpack_from('<HH', data, record + 4) != (width, height) or data[record + 0x18] != 2:
            sys.exit('replace-logo: unexpected imagedata.dat (not firmware 1.19?); nothing written')
        offset = struct.unpack_from('<I', data, record + 0x20)[0]
        end = offset + width * height * 2
        if hashlib.sha256(data[offset:end]).hexdigest() != digest:
            sys.exit('replace-logo: the original logo is not where firmware 1.19 has it; nothing written')
        image = Image.open('%s/logo-%dx%d.png' % (LOGOS, width, height)).convert('RGB')
        if image.size != (width, height):
            sys.exit('replace-logo: logo-%dx%d.png has the wrong size; nothing written' % (width, height))
        data[offset:end] = rgb565(image)


def main():
    args = sys.argv[1:]
    keep = args[:1] == ['--original']
    args = args[keep:]
    if len(args) != 2 or os.path.realpath(args[0]) == os.path.realpath(args[1]):
        sys.exit(__doc__)
    original, target = args
    with open(original, 'rb') as f:
        data = bytearray(f.read())
    if not keep:
        replace(data)
    # Written beside the target and renamed, so a running player keeps the file it has open.
    with open(target + '.new', 'wb') as f:
        f.write(data)
    os.chmod(target + '.new', 0o664)
    os.replace(target + '.new', target)
    print('replace-logo: %s' % ('the original artwork is back' if keep else 'logo replaced'))


if __name__ == '__main__':
    main()
