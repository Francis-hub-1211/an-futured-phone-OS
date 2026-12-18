"""Regenerates tests/mcr/jpeg_fixture.h: small synthetic JPEGs and what Pillow
decodes them to, for the mre_jpeg tests. Needs Pillow and numpy.
    python3 tools/mkjpegfixture.py
"""
import io
from PIL import Image
import numpy as np

yy, xx = np.mgrid[0:7, 0:9]
gray = Image.fromarray(((xx * 25 + yy * 9) % 256).astype(np.uint8), 'L')
yy, xx = np.mgrid[0:10, 0:13]
rgb = Image.fromarray(np.stack([(xx * 19) % 256, (yy * 23) % 256, ((xx + yy) * 11) % 256], -1).astype(np.uint8))
solid = Image.new('RGB', (24, 16), (200, 60, 120))


def enc(im, **kw):
    b = io.BytesIO()
    im.save(b, 'JPEG', **kw)
    return b.getvalue()


fx = {'gray': enc(gray, quality=95), 'rgb444': enc(rgb, quality=95, subsampling=0),
      'solid420': enc(solid, quality=90, subsampling=2), 'prog': enc(rgb, quality=80, progressive=True)}
out = ['/* Test JPEGs for mre_jpeg (tests/mcr/mcr_test.c), made with Pillow from',
       ' * synthetic pictures by tools/mkjpegfixture.py. ref_* is what Pillow decodes',
       ' * them to; mre_jpeg must be within 2 levels (no chroma subsampling there). */',
       '#ifndef JPEG_FIXTURE_H', '#define JPEG_FIXTURE_H', '']


def arr(name, data):
    out.append('static const unsigned char %s[%d] = {' % (name, len(data)))
    for i in range(0, len(data), 16):
        out.append('    ' + ', '.join('0x%02x' % b for b in data[i:i + 16]) + ',')
    out.append('};')


for k, v in fx.items():
    arr('jpg_' + k, v)
arr('ref_gray', np.asarray(Image.open(io.BytesIO(fx['gray']))).tobytes())
arr('ref_rgb444', np.asarray(Image.open(io.BytesIO(fx['rgb444'])).convert('RGB')).tobytes())
out += ['', '#endif', '']
open('tests/mcr/jpeg_fixture.h', 'w').write('\n'.join(out))
