# VoxBlu — Design Document

**Date:** 2026-12-30  
**Status:** Ready for approval  
**License:** MIT (with Apache-2.0 attribution for `tinyasr` and `TelegramMessenger/TinyASR` models)  
**Planned Public Repository:** `https://github.com/Vassity/voxblu` (GitHub-wide search verified 0 existing repos named `voxblu`)  
**Local Project Path:** standalone `voxblu/` directory (separate from all other projects)

> **My calls vs. user decisions:**  
> **User decided:** Name **`VoxBlu`**, public open-source STT-only tool (no voice cloning), zero personal info/folders, Handy-style easy dashboard, cutting-edge models including Telegram's TinyASR (~35 MB), upgraded animation inspired by local Voxtype, type/paste into whatever field is focused, built in the **Blood** programming language (`anomalyco/blood`), public GitHub repo + images + descriptions + website, **Approach 2** (pure Blood, TinyASR built in for v1.0 with engine slots ready for v1.1 heavy models).  
> ***(my call)*** items (override any before approving): MIT license, public git identity (`Vassity` / `285090859+Vassity@users.noreply.github.com` / GitHub Private Vulnerability Reporting in `SECURITY.md`), stop-and-review locally right before `gh repo create --public` (or confirm below to publish immediately once verified), single-process tray-less lifecycle, `libcurl` HTTPS downloads, Wayland compositor scope (wlroots + KDE + X11 full; GNOME degraded), XDG storage paths, Linux x86-64 release tarball, electric-blue default accent, static HTML/CSS/JS site, and original SVG promo visuals.

---

## 1. Intent and the Why

People who want fast, private, offline speech-to-text dictation that replaces typing in any chat box or editor currently have to choose between heavier webview/Electron apps (like Handy), Linux daemon-only tools (like Voxtype), or large multi-hundred-MB models that require a GPU.

**VoxBlu** is a public, open-source, native GPU desktop dictation app built in **Blood** (`anomalyco/blood`). Pressing a hotkey opens a fluid, voice-reactive floating overlay above whatever window is focused; speaking streams live words into the overlay via Telegram's **TinyASR** (~30–38 MiB INT4 Zipformer models, 75 languages, pure CPU, Apache 2.0), and releasing runs TinyASR's full-context second pass (`beam=4`) before cleanly pasting/typing the polished text straight into the active input field.

---

## 2. Goals, Non-Goals, and Anti-Goals

### Goals (v1.0)
- **Public, clean, zero-personal-info repository:** No personal usernames, home paths, local configs, API keys, personal emails, or personal recordings anywhere in code, docs, website, git history, or assets.
- **Public git & license identity ***(my call — confirm on approval)***:** Commits authored as `Vassity <285090859+Vassity@users.noreply.github.com>`, MIT `LICENSE` copyright holder `Vassity`, and `SECURITY.md` directing reports to GitHub Private Vulnerability Reporting.
- **Native Blood app (`pkg/ui` + `pkg/audio`):** Handy-style simple dashboard + GPU-rendered floating overlay using Blood's `ui.Window.open_layer` (`zwlr_layer_shell_v1` `OverlayHud` on Wayland, X11 fallback on Linux, portable backend boundary for macOS/Windows).
- **TinyASR built directly in via C FFI:** Static `libtinyasr.a` (`tinyasr.h` + `tinylid.h`, Apache 2.0) — live streaming partials, end-of-turn detection, Silero VAD, punctuation & capitalization, optional `tinypar` paragraph formatting, `tinylid` spoken language ID (78 languages), and context biasing (custom dictionary words).
- **Reliable text injection into any focused app:** Default stop → second-pass polish → clipboard-preserving paste (`wl-copy` + `wtype` on Wayland, `xclip`/`xdotool` fallback on X11, safe save/restore of previous clipboard); optional direct typing mode.
- **Upgraded Voxtype-inspired animations:** 5 GPU-rendered, spring-smoothed presets (Waveform Pill, Flowing Strands, Living Dots, Pulse Orb, Radial HUD) with live streaming caption line and clear state transitions (`listening` → `polishing` → `pasted` → `error`), zero focus steal, and click-through.
- **Model Manager with future engine slots:** One-click download, gunzip, validation, delete, and default-pack switching for `TelegramMessenger/TinyASR` language packs + `silero_vad.onnx`, `tinylid.bin`, and `tinypar.tpar`. Clean `Engine` interface and UI slots displaying upcoming v1.1 packs (`Whisper Large v3 Turbo`, `Parakeet TDT 0.6B v3`, `Qwen3-ASR 1.7B`) clearly labeled "Planned (v1.1)".
- **Public GitHub launch & website:** Polished `README.md` with original SVG/vector banner, architecture diagram, overlay preset gallery, dashboard illustration, model comparison table, install/build instructions, `LICENSE`, `CONTRIBUTING.md`, `SECURITY.md`, GitHub Actions CI + release tarball, and a clean static website (`site/`) deployed to GitHub Pages.

### Non-Goals (v1.0)
- No voice cloning, TTS, or speech generation of any kind.
- No cloud APIs, telemetry, accounts, or analytics.
- No bundled model weights inside the git repo or release tarball (downloaded on demand from `TelegramMessenger/TinyASR` on Hugging Face into `$XDG_DATA_HOME/voxblu/models/`).
- No meeting diarization or long-form video editing UI in v1.0.
- Heavy sidecar engines (`Whisper Large v3 Turbo`, `Parakeet TDT 0.6B v3`, `Qwen3-ASR 1.7B`) are deferred to v1.1 (UI slots and trait interface ship in v1.0).
- Signed macOS/Windows installer distribution is deferred past v1.0 (Linux x86-64 Wayland/X11 is the v1.0 verified target; platform abstractions stay clean so macOS/Windows can follow).

### Anti-Goals (failures even if code compiles)
- Stealing window focus when the overlay opens (breaks typing into the user's chat/editor).
- Clobbering the user's clipboard permanently after dictation.
- Any personal path, username, email, or screenshot leaking into the public repo, git history, or website.
- Pretending v1.1 models already work when they don't (must be visibly marked Planned, never fake buttons).
- Crashing when no mic, no model pack, or no `wtype`/`wl-copy` is present — always degrade gracefully with a clear UI status message.

---

## 3. Constraints

- **Blood compiler maturity:** `anomalyco/blood` is early pre-alpha (`no backward compatibility before 1.0`). Pin the exact Blood compiler version in the repo (CI workflow + README) and document exact install commands.
- **Blood TLS warning (verified from `anomalyco/blood` README):** Blood's built-in cryptography/TLS is explicitly unaudited ("Do not use them in production"). ***(my call)*** All HTTPS model downloads from Hugging Face go through system `libcurl` (or `curl`) in the C shim — never Blood's unaudited TLS.
- **Linux graphics/UI & compositor stack:** Blood `pkg/ui` requires `clang >= 19` (`clang 23.1.5` available locally), `wgpu-native v29` (`v29.0.1.1` available locally), Vulkan ICD, Wayland dev libs, XCB, xkbcommon, FreeType, HarfBuzz, Fontconfig. ***(my call)*** v1.0 officially targets **wlroots Wayland (Hyprland/Sway), KDE Wayland, and X11**. **GNOME Wayland** lacks `zwlr_layer_shell_v1` and `zwp_virtual_keyboard_manager_v1` and does not expose key-release shortcuts natively, so GNOME Wayland is explicitly documented as degraded in v1.0 (toggle-only, copy-only unless `ydotool` is installed, no non-focus-stealing layer-shell overlay).
- **Build & packaging prerequisites:** Building from source requires Blood (pinned), Clang 19+, Rust/Cargo (to compile `dkaraush/tinyasr` into `libtinyasr.a` via `scripts/build-tinyasr.sh` at a pinned commit), `wgpu-native v29`, `zlib`, `libcurl`, and PipeWire/ALSA dev headers. ***(my call)*** GitHub Actions also ships a Linux x86-64 release tarball bundling `voxblu`, `libwgpu_native.so`, `LICENSE`, `THIRD-PARTY-NOTICES.md`, and `install.sh` (no model weights bundled).
- **TinyASR API constraint (verified from `tinyasr.h`):** **One language per recognition.** `tinyasr_session_new` and `tinyasr_file_new` reject `NULL`, `""`, or comma-separated lists like `"en,ru"`. When the user chooses **Auto** language detection, VoxBlu must buffer opening speech (~1.2 s voiced audio or until stopped), run `tinylid_detect(lid, pcm, n, installed_lang_codes, ...)` once to select a single code from installed packs, and then start/feed the `tinyasr_session` with that buffered audio.
- **Model downloads:** Hugging Face serves compressed `.tzf.gz`, `silero_vad.onnx.gz`, `tinylid.bin.gz`, `tinypar.tpar.gz`. TinyASR's `tinyasr_load_file` expects **uncompressed** `.tzf`, `.onnx`, `.bin`, `.tpar` files on disk, so our downloader must stream-decompress `.gz` atomically into `$XDG_DATA_HOME/voxblu/models/` (`*.tmp` → rename).
- **Licensing:** TinyASR code and models are **Apache 2.0**. VoxBlu itself is **MIT** ***(my call)*** with a `THIRD-PARTY-NOTICES.md` file crediting `dkaraush/tinyasr`, `TelegramMessenger/TinyASR`, Silero VAD, and `anomalyco/blood`.
- **Visual asset rule:** All repo/website artwork, banners, diagrams, and preset previews are clean vector SVGs or programmatically generated graphics (no personal screenshots, and no reading/viewing image files during automated workflows).

---

## 4. Approaches Considered

1. **Pure Blood app — TinyASR built in + optional heavy-model sidecar runner in v1.0:**  
   Delivers both TinyASR and heavy GPU models at launch via sidecar binaries. *Rejected for v1.0:* multiplies build/packaging complexity (`whisper.cpp` / `onnxruntime` / `llama.cpp` CUDA/Vulkan matrices) and delays getting a clean, verified public release out the door.
2. **Pure Blood app — TinyASR built in for v1.0, heavy engines in v1.1 *(Selected)*:**  
   Single native Blood executable + `libtinyasr.a` + minimal C audio/injection/IPC/curl/gz shim. Fastest path to a rock-solid, truly working, tiny-footprint public v1.0 showcasing Blood + TinyASR, with a clean `Engine` interface and visible v1.1 slots for Whisper Large v3 Turbo, Parakeet TDT 0.6B v3, and Qwen3-ASR 1.7B.
3. **Blood backend daemon + JS/TS/Tauri dashboard:**  
   Easier CSS styling, *rejected* because it splits the project across two toolchains and loses the pure-Blood identity and footprint.

---

## 5. Architecture & Design

```text
voxblu/
├── package.blood              # Blood manifest (deps: ui, audio, motion, json, toml, ...)
├── LICENSE                    # MIT
├── THIRD-PARTY-NOTICES.md     # Apache-2.0 notices (tinyasr, TinyASR models, Silero, Blood)
├── README.md                  # Public landing README with SVG banner, preview grid, install, models
├── CONTRIBUTING.md
├── SECURITY.md
├── docs/
│   ├── specs/2026-12-30-voxblu-design.md
│   └── assets/                # Clean SVG banner, architecture diagram, overlay presets, dashboard illustration
├── src/
│   ├── main.blood             # Entrypoint: GUI + CLI subcommands
│   ├── config.blood           # XDG TOML config load/save + validation
│   ├── state.blood            # Core dictation state machine (Idle, Detecting, Listening, Polishing, Pasted, Error)
│   ├── engine/
│   │   ├── mod.blood          # Pluggable `SttEngine` interface + catalog metadata (TinyASR live, v1.1 planned slots)
│   │   └── tinyasr.blood      # Safe Blood wrapper over extern `tinyasr` / `tinylid` C API
│   ├── models/
│   │   ├── catalog.blood      # Curated TinyASR language packs + helper files (verified HF URLs & sizes)
│   │   └── manager.blood      # Download (via libcurl), gunzip, atomic install, delete, active pack selection
│   ├── audio/
│   │   └── capture.blood      # Wraps C PipeWire/ALSA mic capture + pkg/audio level/RMS/peak/ring meter
│   ├── input/
│   │   └── injector.blood     # Clipboard-preserving paste & direct-type adapter + IPC control socket client/server
│   ├── history.blood          # Local JSONL transcript history store (opt-out toggle, search, copy, delete, clear)
│   └── ui/
│       ├── theme.blood        # Clean dark/light tokens, electric-blue default accent (#3B82F6 / #38D8FF)
│       ├── dashboard.blood    # Handy-style native GPU dashboard (sidebar + 8 views)
│       ├── overlay.blood      # Floating Wayland layer-shell HUD window (never steals focus)
│       └── visuals.blood      # 5 upgraded Voxtype-inspired GPU animated renderers + spring physics
├── native/
│   ├── voxblu_host.h          # Minimal C ABI between Blood and OS audio/IPC/clipboard/input/download
│   ├── voxblu_audio.c         # PipeWire (preferred) / ALSA fallback 16 kHz mono f32 capture + device list
│   ├── voxblu_inject.c        # wl-copy / wtype / xclip / xdotool safe paste & restore + Wayland/X11 detection
│   ├── voxblu_ipc.c           # Unix socket ($XDG_RUNTIME_DIR/voxblu/control.sock) + state file ($XDG_RUNTIME_DIR/voxblu/state)
│   └── voxblu_dl.c            # System libcurl HTTPS streaming download + zlib gunzip atomic extractor
├── scripts/
│   ├── build-tinyasr.sh       # Clones pinned dkaraush/tinyasr commit & builds libtinyasr.a (Apache-2.0)
│   ├── privacy-audit.sh       # Regex scan blocking personal usernames/paths/emails before publish
│   └── install.sh             # Installs release tarball into ~/.local/bin & ~/.local/lib/voxblu
├── third_party/
│   └── tinyasr/               # Pin file (commit SHA) + README pointing to build-tinyasr.sh (no vendored source)
├── tests/                     # Pure-Blood unit tests using fake Services (state machine, catalog, history, config, partial merging)
├── site/                      # Static public website (GitHub Pages: index.html, styles.css, app.js, assets/)
└── .github/workflows/
    ├── ci.yml                 # Blood check/test + C shim build + privacy audit + site check
    ├── release.yml            # Builds Linux x86-64 tarball (voxblu + libwgpu_native.so + notices) on tag push
    └── pages.yml              # Deploy site/ to GitHub Pages
```

### 5.1 Process Lifecycle, CLI & Core Dictation Pipeline

- **Process architecture ***(my call)***:** **Single process** with single-instance Unix socket (`$XDG_RUNTIME_DIR/voxblu/control.sock`). Hosting Dashboard + Overlay + PipeWire audio + TinyASR (~120 MiB RAM preloaded while idle for instant triggers) in one process avoids duplicating streaming IPC across binaries.
- **Window-close & tray-less lifecycle ***(my call)***:** Closing the Dashboard keeps VoxBlu running in the background by default (`close_to_background = true`) so global hotkeys keep working; users can switch `close_to_background = false` in Settings to quit on close. Re-running `voxblu` (or `voxblu show`) reopens/focuses the existing instance's Dashboard.
- **CLI subcommands:**
  - `voxblu` — launch (or reopen existing Dashboard)
  - `voxblu daemon` — start headless (no Dashboard window, ready for hotkeys)
  - `voxblu show` — open/focus Dashboard on running instance
  - `voxblu toggle [--launch]` — toggle recording (`--launch` starts daemon if absent; otherwise prints clear hint)
  - `voxblu start` / `voxblu stop` — push-to-talk press/release hooks
  - `voxblu status` — print JSON/text state (`idle`, `listening`, `polishing`, `error`)
  - `voxblu quit` — clean shutdown (stops capture, flushes history, removes socket/state)
  - `voxblu transcribe <file.wav>` — offline CLI transcription (also used for smoke testing)

1. **Trigger:** User presses global hotkey (compositor binding calling `voxblu toggle` / `voxblu start` / `voxblu stop` — Hyprland/Sway/KDE snippets provided in Dashboard — OR clicks Start/Stop inside the Dashboard). Modes: **Toggle** (default) and **Push-to-talk**.
2. **Capture:** `voxblu_audio.c` opens the selected mic at **16 kHz mono float32** via PipeWire (ALSA fallback), pushes chunks into a lock-free ring buffer, and updates per-frame peak/RMS/dBFS levels + rolling 3 s history ring for the overlay animation. Missing mic → `Error("No microphone found")` for 3 s, return to `Idle`.
3. **Language Resolution (`tinyasr` single-language rule):**
   - Pinned language (e.g. `en`, `pt`, `es`, `ru`, `de`, `fr`, `ja`, etc.) → open `tinyasr_session_new` immediately for zero-latency streaming.
   - **Auto** → buffer audio while showing `Listening (detecting language...)`; once ~1.2 s of voiced audio arrives (or on stop), call `tinylid_detect(lid, buf, n, installed_codes, lang_out, 32, &p)` (falling back to preferred/first installed pack on no-speech or low confidence), then create `tinyasr_session` and replay the buffered PCM so **no opening words are lost**.
4. **Live Streaming + Second-Pass Polish:**
   - Feed ~40–80 ms chunks to `tinyasr_session_push`, parsing JSON events (`commit`, `partial`, `eou`, `replace`).
   - Show committed + open partial words inside the overlay caption strip (optional in minimal mode).
   - Pass Settings → Dictionary entries into `tinyasr_session_set_context(s, terms, NULL, NULL, score)`.
   - On stop: transition overlay to `Polishing`, call `tinyasr_session_finish(s)` (full-context `beam=4` + optional `tinypar` paragraph formatting), apply optional trim/trailing-space/replacements.
5. **Output / Typing Into Focused App:**
   - **Clipboard-preserving paste (default):** Save current clipboard (`wl-paste -n` / `xclip -o -selection clipboard`), copy transcript (`wl-copy` / `xclip`), wait `paste_delay_ms` (default 30 ms), send `Ctrl+V` (`wtype -M ctrl -k v -m ctrl` on Wayland; `Shift+Insert` option for terminals; `xdotool key --clearmodifiers ctrl+v` on X11), wait ~180 ms, restore previous clipboard.
   - **Direct type mode (optional):** `wtype --` (or `xdotool type`) without touching clipboard.
   - **Copy-only mode (optional):** Copy to clipboard and flash `"Copied"`.
   - *Safety fallback:* If `wtype`/`xdotool` is missing or fails, keep transcript in clipboard and show `"Copied (install wtype to auto-paste)"`.
6. **History & State File:** Append `{ id, timestamp, duration_ms, language, model_id, text, output_mode }` to `$XDG_DATA_HOME/voxblu/history.jsonl` (if enabled). Flash `Pasted` (~900 ms) then smoothly fade/hide. Write state (`idle`, `listening`, `polishing`, `error`) to `$XDG_RUNTIME_DIR/voxblu/state` for status bars.

### 5.2 Handy-Style Dashboard (Native Blood `pkg/ui`)

```text
┌──────────────────────────────────────────────────────────────────────┐
│  ● VoxBlu              │                                             │
│                        │  Ready to dictate                           │
│  ▸ Home                │  ┌───────────────────────────────────────┐  │
│    Models              │  │  ● Listening engine: TinyASR (en)     │  │
│    Overlay             │  │    Press Super+Ctrl or click below    │  │
│    History             │  │         [ Start Dictation ]           │  │
│    Hotkeys & Typing    │  └───────────────────────────────────────┘  │
│    Dictionary          │                                             │
│    Settings            │  Mic: Default Input   [====|------] -24 dB  │
│    About               │  Overlay: Strands · Bottom-center  [Test]   │
│                        │  Recent:                                    │
│  v1.0.0 · Local Only   │  • "Let's ship the update..."    2m ago [⧉] │
└──────────────────────────────────────────────────────────────────────┘
```

- **Home:** Status card, active engine/language badge, big Start/Stop button, live mic input meter, quick overlay test button, last 3 transcripts with copy.
- **Models:** First-run banner if no pack is installed; one-click download/progress/delete/activate for verified `TelegramMessenger/TinyASR` packs (`en-es-it-pt`, `en-ru-uk`, `fr-de`, `nl-sv-no-da-is-af`, `pl-cs-sk`, `ja`, `ko`, `ar`, `hi-mr-ur`, `id-ms`, `zh`, etc.) plus companion toggles (`silero_vad.onnx` required, `tinylid.bin` Auto-Detect, `tinypar.tpar` Auto-Paragraphs). Below a divider: **Planned (v1.1)** read-only cards for `Whisper Large v3 Turbo`, `Parakeet TDT 0.6B v3`, and `Qwen3-ASR 1.7B`.
- **Overlay:** 5 preset cards with live animated mini-previews rendered by the same `visuals.blood` code, position (`bottom-center`, `top-center`, `bottom-left`, `bottom-right`, `top-right`), size (`compact` / `standard` / `wide`), accent theme (`Electric Blue` default, `Cyan Pulse`, `Blood Coral`, `Aurora`, `Mono`), live streaming caption toggle, opacity, and **Preview Overlay** button (4 s simulated envelope).
- **History:** Searchable list with timestamp, language, duration, copy, delete, clear all, and "Save history" toggle.
- **Hotkeys & Typing:** Mode (`Toggle` / `Push-to-talk`), ready-to-copy compositor snippets (Hyprland, Sway, KDE Wayland, plus GNOME degraded-mode note), output mode (`Smart Paste`, `Terminal Shift+Insert`, `Direct Type`, `Clipboard Only`), paste delay ms, auto-restore clipboard toggle, trailing space/newline, max recording duration safety cap.
- **Dictionary:** Custom words/names/tech terms (`tinyasr_session_set_context` biasing + optional simple word replacements).
- **Settings:** Mic selector + refresh + live meter, beam width (`Fast / Greedy (1)` vs `Balanced (4)`), low-CPU flag, `close_to_background` toggle, theme (`Dark` / `Light`), reset config.
- **About:** Version, MIT license, TinyASR & Blood credits, storage paths, GitHub repo & website links.

### 5.3 Upgraded Voxtype-Inspired GPU Overlay (`visuals.blood`)

Taking Voxtype's core signal math (dB perceptual mapping `-52 dBFS` → `-6 dBFS`, loudest-bucket peak sampling for punchy syllables, center-out delayed dot ripples, multi-strand ribbons with independent smoothing rates, vsync frame ticks, calm travelling shimmer during polishing) and elevating it on Blood's GPU `pkg/ui` canvas:

1. **Waveform Pill** *(upgraded Voxtype `compact`)*: Rounded dark glass pill, 96-column mirrored dB envelope, 3-tap spatial smoothing, edge taper, soft baseline glow, spring peak attack, state accent border.
2. **Flowing Strands** *(default; upgraded Voxtype `capsule`)*: Three phase-shifted harmonic silk ribbons with independent attack/release springs, horizontal edge-fade, luminous center strand, morphing into a smooth iridescent pulse while polishing.
3. **Living Dots** *(upgraded Voxtype `aura` / `shell-dots`)*: 7 capsule dots with center-out ~60 ms syllable ripple, breathing floor during silence, travelling wave bounce while polishing, animated border glow.
4. **Pulse Orb** *(upgraded Voxtype `halo`)*: Circular badge with concentric voice-reactive energy rings, orbiting indicator dot, inner flowing strand, expanding shockwave ring on `Pasted`.
5. **Radial HUD** *(upgraded Voxtype `aegis-hud`)*: Circular futuristic reticle with rotating tick marks, voice-reactive polar arc bars, telemetry state pill, smooth state color morphing (`listening` → `polishing` → `pasted` → `error`).

**Upgrades beyond Voxtype:** spring scale-in/out choreography, crisp `Pasted` confirmation flash, optional expandable live streaming caption strip (muted open partials + bright committed words), unified Dashboard/Overlay renderer, and Wayland `zwlr_layer_shell_v1` `OverlayHud` (`keyboard: .None`, empty `overlay_hits` click-through).

### 5.4 Public Website (`site/`) & GitHub Repo Presentation

- **Static site (`site/`):** Plain HTML/CSS/vanilla JS (zero bundler, instant GitHub Pages deploy):
  - Hero with interactive HTML5 Canvas replicating all 5 **VoxBlu** overlay presets reacting to synthetic speech (switchable live right in the hero!).
  - Feature highlights (32 MiB offline models, 75 languages, live streaming + 2nd pass, zero focus steal, pure Blood native GPU).
  - Model comparison table (citing published `TelegramMessenger/TinyASR` benchmarks + upcoming v1.1 GPU options).
  - Install / build quickstart + Hyprland/Sway/KDE hotkey snippets with copy buttons.
  - Release tarball CTA + GitHub link + MIT footer.
- **GitHub repo artwork (`docs/assets/`):** Custom vector SVGs (zero personal screenshots):
  - `banner.svg` — hero header for README
  - `architecture.svg` — pipeline flow diagram (Audio → TinyASR → Overlay & Smart Paste)
  - `presets.svg` — 5-preset overlay showcase across listening/polishing/pasted states
  - `dashboard-preview.svg` — clean vector mockup of the Handy-style dashboard

---

## 6. Verification Plan

1. **Pure-Blood unit tests (`blood test`):** Config TOML round-trip, state machine transitions (including Auto language buffering + fallback when `tinylid` detects no speech), catalog URL/filename sanity, partial+commit+replace JSON event merging, history JSONL CRUD & opt-out, dictionary replacement rules.
2. **TinyASR C FFI integration test:** Build `libtinyasr.a` via `scripts/build-tinyasr.sh`, run `voxblu transcribe <sample.wav>` against a real downloaded TinyASR pack + Silero VAD, verify accurate non-empty English transcription, timestamps, and `tinylid` detection.
3. **C shim checks:** Compile `voxblu_audio.c`, `voxblu_inject.c`, `voxblu_ipc.c`, `voxblu_dl.c` with `-Wall -Wextra -Werror`; test `.gz` atomic extraction, IPC socket round-trip (`status`/`toggle`/`start`/`stop`/`quit`), and mic enumeration.
4. **Desktop & Overlay verification:** Compile full `voxblu` binary against `wgpu-native v29.0.1.1`; verify clean startup, headless render smoke (exit 0), state transitions via `voxblu` CLI IPC, and `overlay.uses_layer_shell()` on Wayland (zero focus steal).
5. **Website & Privacy verification:** Validate `site/` HTML/CSS/JS syntax and asset links; run `scripts/privacy-audit.sh` across the entire repo & git log confirming zero personal paths, usernames, or private emails before publishing.

---

## 7. Publishing & Remaining Calls *(confirm on approval)*

- **Name & repo:** **`VoxBlu`** (`https://github.com/Vassity/voxblu`).
- **Git identity & license:** `Vassity <285090859+Vassity@users.noreply.github.com>`, MIT `LICENSE` copyright `Vassity`, `SECURITY.md` using GitHub Private Vulnerability Reporting.
- **Publish gate:** ***(my call)*** Build and verify everything locally first (including `scripts/privacy-audit.sh`), then run `gh repo create Vassity/voxblu --public`, push, and enable GitHub Pages only after your explicit green light — or tell me right now to publish automatically once all checks and the privacy audit pass.
