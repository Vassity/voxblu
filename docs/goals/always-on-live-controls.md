# Goal: always-on-live-controls
Condition: Add Always-On overlay HUD, continuous Always-On dictation mode, Antigravity-style real-time rolling word feedback (in HUD & Dashboard, for TinyASR & external engines, plus HUD-Only caption mode & Studio 2-line caption size), Pause/Resume, 1-click Experience Profiles (Precision/Live Flow/Hands-Free/Studio), History Markdown export, and instant `voxblu-ctl` remote-control IPC commands; verify tests/build/smoke/privacy audit; install locally if daemon is idle; update README, SVGs, and website; and push cleanly to `Vassity/voxblu` with zero personal info leaked.
Check: `blood check && blood test && blood build voxblu.main -o build/voxblu && cc -std=c11 -Wall -Wextra -Werror -O2 native/voxblu_ctl.c -o build/voxblu-ctl && clang -std=c23 -Wall -Wextra -Werror -O2 native/voxblu_audio.c native/voxblu_inject.c native/voxblu_ipc.c native/voxblu_dl.c native/voxblu_extras.c native/tests_shim.c -Inative $(pkg-config --cflags --libs alsa libcurl zlib) -lpthread -lm -o build/tests_shim && ./build/tests_shim && ./build/voxblu --headless-smoke && ./scripts/privacy-audit.sh && node --check site/app.js && python3 -c "import xml.etree.ElementTree as ET, glob; [ET.parse(p) for p in glob.glob('docs/assets/*.svg') + glob.glob('site/assets/*.svg')]; print('SVGs OK')" && git status --porcelain` (empty after push) and remote HEAD matches local HEAD.
Constraints:
- Keep existing `config.toml` keys backward-compatible; default new fields safely.
- Never call `read_file` on images or take screenshots (user global rule).
- Zero personal info leaks (`scripts/privacy-audit.sh` must pass; never commit local usernames, paths, hardware device names, or API keys); keep noreply git author.
- Keep all `ui.canvas` painters strictly under `CTX_STROKES = 256`.
- Keep Midnight & Warm Paper themes + all 5 accents meeting WCAG AA contrast, zero violet/lavender hues.
- Keep C code clean across Linux/macOS/Windows CI (`-std=c11` / `-std=c23` `-Wall -Wextra -Werror`).
Status: met
Turn: 2

## Progress log
- [turn 1] Audited codebase (`src/`, `native/`, `site/`, `docs/assets/`, `tests/`). Identified missing controls: no `overlay_always_on`, no continuous `AlwaysOn` dictation mode, no `CaptionOnly` HUD-only mode, no `Studio` 2-line caption size, no UTF-8 rolling tail truncation on overlay caption, no live transcript feed on Start hero, external engines omitted `rt.live_emitted` from live display text, no Pause/Resume or Cancel button, no 1-click Experience Profiles, no `voxblu-ctl` remote-control commands, no History Markdown export.
- [turn 2] Implemented all features across `src/{config,state,hotkey,history,main}.blood`, `src/ui/{theme,icons,visuals,overlay,dashboard}.blood`, `native/voxblu_ctl.c`, `tests/core_tests.blood`, `README.md`, `site/{index.html,styles.css,app.js}`, and `docs/assets/{banner,dashboard-preview}.svg`. Added polish: Studio switches orb presets to FlowingStrands, tightened Compact rolling caption chars with timer badge, verified `reopen_overlay` on preset changes. All checks passed: `blood check` OK, `15/15` Blood tests passed, `build/voxblu` built, `voxblu-ctl` (`-std=c11 -Wall -Wextra -Werror`) built, `tests_shim` (`-std=c23 -Wall -Wextra -Werror`) ALL PASSED, headless smoke OK (9 tabs x 3 widths x 2 themes + 5 overlay presets x 2 themes + Studio/Paused), 19/19 live isolated `voxblu-ctl` IPC tests passed, `privacy-audit: PASS (0 leaks found)`, `node --check site/app.js` OK, SVGs XML OK, updated local binaries installed and running cleanly (`idle`).

## Negative knowledge
- Linux `text_linux.c` does not set FreeType variable font axes; keep static font slot probing.
- `ui.kit.*` leaks default red accent; always use `src/ui/controls.blood`.
- Do not touch `native/voxblu_asr.c` `_DARWIN_C_SOURCE` guard (fixed in `11ef8c9` for macOS CI).
- `push_history_entry` borrow parameters must `.clone()` into owned `Entry` struct fields in Blood.
- `deliver_transcript` takes `keep_listening: bool` (update every call site including post-process polling).
