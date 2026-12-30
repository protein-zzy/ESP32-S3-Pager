"""Run in firmware/ with the published unifont_all-16.0.04.hex.gz saved as unifont.hex.gz."""
import gzip
from pathlib import Path
ranges = [(0, 128), (0x2000,0x2070), (0x3000,0x3100), (0x4e00,0xa000), (0xff00,0xfff0)]
glyphs = {}
with gzip.open('unifont.hex.gz','rt') as f:
    for row in f:
        code, bits = row.strip().split(':')
        raw = bytes.fromhex(bits)
        if len(raw)==16:
            raw = bytes(v for b in raw for v in (b,0))
        if len(raw)==32:
            glyphs[int(code,16)]=raw
assert all(ord(c) in glyphs for c in '信铃同步提醒')
Path('main/glyphs.bin').write_bytes(b''.join(glyphs.get(c,glyphs[63]) for a,b in ranges for c in range(a,b)))
