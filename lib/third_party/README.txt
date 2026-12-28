Third-party code vendored into libfrog (unmodified copies)
==========================================================

stb/stb_image.h        stb_image v2.34, public domain or MIT (stb/LICENSE).
                       Compiled into libfrog by src/frog_stb.c (PNG and JPEG
                       decoders plus the zlib inflater used by frog_zip).
stb/stb_image_write.h  stb_image_write v1.19, public domain or MIT
                       (stb/LICENSE).  TEST ONLY: the unit tests use it to
                       make PNG/JPEG fixtures and deflate streams for zip
                       fixtures.  It is never linked into libfrog.
  Source: https://github.com/nothings/stb, commit
  21866938dc8288aec83f31bb02e655a0d3847cd7.

spleen/spleen-8x16.bdf, spleen/spleen-12x24.bdf
                       Spleen 2.3.0 bitmap fonts by Frederic Cambus,
                       BSD-2-Clause (spleen/LICENSE).  Converted to C at build
                       time by tools/bdf2c.py (no font file on the SD card).
  Source: https://github.com/fcambus/spleen, commit
  64aa9c9e106206d4b37d132d1dc6ee4336bf917e.

Linked but not vendored: the frog2k GE library (hcge_linux.c, hcge_node.c,
ge_api.h, hcge_node.h; LGPL-2.1-or-later) is compiled by build.sh from
frog2k-linux/ge into the separate archive libhcge.a, so programs that use
frog_fb link "libfrog.a libhcge.a" and the LGPL objects stay replaceable.
hcge/LICENSE is the GNU LGPL 2.1 text (no source is vendored there); it is
here so that the SD card's licence folder carries it with the others.

Copy stb/LICENSE, spleen/LICENSE and hcge/LICENSE to /system/licenses/ on
the SD card.
