# Goal: visual-redesign
Condition: Redesign VoxBlu's native Blood GPU app (theme, fonts, custom controls, Blu brand mark, icons, dashboard, floating overlay) plus website, SVG assets, and README so it looks cool, slightly cute, warm, cohesive, and customer-ready — then verify all checks and push to GitHub (Vassity/voxblu).
Check: `blood check && blood test && blood build voxblu.main -o build/voxblu && cc -std=c23 -Wall -Wextra -Werror -O2 native/voxblu_ctl.c -o build/voxblu-ctl && ./build/voxblu --headless-smoke && ./scripts/privacy-audit.sh && node --check site/app.js && python3 -c "import xml.etree.ElementTree as ET, glob; [ET.parse(p) for p in glob.glob('docs/assets/*.svg') + glob.glob('site/assets/*.svg')]; print('SVGs OK')" && git status --porcelain` (empty after push) and remote HEAD matches local HEAD.
Constraints:
- Do not break existing dictation, IPC, TinyASR, config.toml compatibility, or native C host behavior.
- Never call read_file on images or take screenshots (user global rule).
- Zero personal info leaks (scripts/privacy-audit.sh must pass); keep noreply git author.
- No violet/lavender hues in app/site design; meet WCAG AA contrast across Dark (Midnight) and Light (Warm Paper) themes and all 5 accent palettes.
- Every ui.canvas painter stays strictly below CTX_STROKES = 256.
Status: met
Turn: 3

## Progress log
- [turn 1] Audited codebase, Blood pkg/ui v0.0.28 shaders/font/style APIs (found ui.kit red-accent clash, unused Window.font, WGSL squircle/gradient/elevation support, and CTX_STROKES=256), researched top dictation/desktop apps (Wispr Flow, Aqua Voice, Monologue, Things 3, Bear, Craft, Amie, Raycast, Linear). Designing cohesive Midnight Velvet + Warm Paper themes, Sky Blu/Seafoam/Coral/Matcha/Ink accents, Blu companion mark, crisp vector icons, custom VoxBlu controls, dynamic font probing, and refreshed site + SVGs.
- [turn 2] Implemented src/ui/{theme,icons,controls,visuals,overlay,dashboard}.blood, updated src/{config,main}.blood, package.{blood,lock}, tests/core_tests.blood, site/{index.html,styles.css,app.js}, docs/assets/*.svg, site/assets/architecture.svg, and README.md. Fixed privacy-audit false positives on CSS custom property names.
- [turn 3] Deepened Light subtle (#6E655C, 4.76:1 on sidebar) and polishing (#9A5D06, 5.24:1 on card) for strict WCAG AA, tightened core_tests.blood, ran full verification suite (check, 10/10 tests, build 5.4 MB binary, headless smoke 8x2 + 5x2, privacy-audit PASS, node --check, 5 SVGs XML OK, zero violet, zero ui.kit code calls).

## Negative knowledge
- Linux `text_linux.c` does not set FreeType variable font axes (`FT_Set_Var_Design_Coordinates`), so prefer static-weight font families per `FACE_USER` slot.
- `ui.kit.button`/`switch`/`segments`/`badge` hardcode Blood's default red accent (`kit_theme`), clashing with VoxBlu's palette — replace with bespoke `src/ui/controls.blood` components.
- `ui_icons.h` falls back to crude ASCII/Unicode glyphs on Linux — use crisp `ui.canvas` rounded-stroke vector icons in `src/ui/icons.blood`.
