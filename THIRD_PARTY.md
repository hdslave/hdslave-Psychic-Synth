# Third-party parts

Psychic's own code is in `src/` (except as noted). The borrowed pieces are:

| Part | Where | Licence |
|---|---|---|
| CLAP headers (Free Audio) | `third_party/clap/` | MIT, text in `third_party/clap/LICENSE` (also `licenses/MIT-CLAP.txt` in the SP-16 ZIP) |
| Departure Mono font (Helena Zhang), the glyphs of the plug-in's other screen page (not the SP-16's) | `src/ui/font.h` | SIL Open Font License 1.1, text in `licenses/OFL-departure-mono.txt` |
| Melodee plug-in screen extension headers | `src/melodee_screen.h`, `src/sample_screen.h` | MIT, text in `licenses/MIT-melodee-screen.txt` (Kerem Kiliç, Ellic Studio) |
| SP-16 screen extension headers from sp16plugins 0.2 (`7e9603d`) | `third_party/sp16plugins/sixteen/` | MIT, see `licenses/MIT-freesp16-sdk.txt` and `licenses/MIT-sp16plugins.txt` |
| Barlow SemiBold (Jeremy Tribby), the font and the SP-16 page's glyphs baked from it | `assets/fonts/`, `src/ui/sp16_font.h` (made by `tools/sp16_font.py`) | SIL Open Font License 1.1, see `licenses/OFL-barlow.txt` |
| GCC runtime libraries in the SP-16 binary | libgcc and libstdc++ | GPL v3 with the GCC Runtime Library Exception, see `licenses/GPL-3.0.txt` and `licenses/GCC-runtime-exception.txt` |

The panel art, the masthead and the orbiting eye are original work for this plug-in.
