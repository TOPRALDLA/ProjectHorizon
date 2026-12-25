# Assets

`fixed-8x16.psf` is the `Uni2-Fixed16` console font from the Debian
`console-setup` package, built from the X11 "misc-fixed" family. Its copyright
file states that all console fonts are public domain. The file is a 512-glyph
PSF1 font with a Unicode table and is embedded in the kernel unchanged.

`miyabi.fnt` contains pre-rendered glyphs of Miyabi Sans, a modified Noto Sans,
under the SIL Open Font License 1.1 (`OFL-MiyabiSans.txt`). `glyphs.txt` holds
the 16x16 icons drawn for Project Horizon. `tools/build-assets.py` generates `miyabi.fnt`
and `include/ttos/glyphs.h` from the font files and `glyphs.txt`.
