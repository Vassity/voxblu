<div align="center">

<img src="docs/assets/banner.svg" alt="VoxBlu — Offline Speech-to-Text in Blood" width="100%">

<p>
  <strong>Fast, private, open-source speech-to-text dictation that types directly into any focused window.</strong><br>
  Built in <a href="https://github.com/anomalyco/blood">Blood</a> · Powered by <a href="https://huggingface.co/TelegramMessenger/TinyASR">Telegram TinyASR</a> · Inspired by <a href="https://github.com/cjpais/Handy">Handy</a> &amp; <a href="https://github.com/peteonrails/voxtype">Voxtype</a>
</p>

<p>
  <a href="https://vassity.github.io/voxblu/">Website</a> ·
  <a href="#features">Features</a> ·
  <a href="#overlay-presets">Overlay Presets</a> ·
  <a href="#models">Models</a> ·
  <a href="#install--build">Install &amp; Build</a> ·
  <a href="#roadmap">Roadmap</a>
</p>

</div>

---

## Why VoxBlu?

Instead of typing into a chat box, editor, or terminal, press a hotkey, speak naturally, and let VoxBlu paste clean, punctuated text right where your cursor is — **100% locally**, with **zero cloud accounts**, **zero telemetry**, and **no GPU required**.

- **Tiny binary + optional heavy engines:** Compiles to a **~5 MB native executable** linked against [`dkaraush/tinyasr`](https://github.com/dkaraush/tinyasr) (~31–39 MB CPU packs across 75 languages) — **plus 1-click installable `sherpa-onnx v2.0.4` engines** (**Parakeet TDT 0.6B v3**, **Whisper Large v3 Turbo**, **Qwen3-ASR 0.6B**, **SenseVoice Small**, and **Moonshine Tiny EN**) with a CPU / CUDA provider toggle.
- **Speed & Quality meters on every model:** Every pack and engine displays **5-pip Speed (`× RT`)**, **Quality (published WER/CER)**, and **RAM hints** — plus live measured latency (`ms · × RT`) on your own hardware in the Dashboard and History.
- **Complete Handy-class speech-to-text workflow & deep customization:**
  - **Always-On HUD & `Studio` 2-line caption bar:** Keep the floating voice visual pinned on screen even while idle (`On Speak`, `Always On`, or `Hidden`), with live breathing Blu, elapsed timer & word count (`0:08 · 16w`), UTF-8-safe **rolling tail captions** so words never clip off screen, and a wide **`Studio`** 2-line live caption size built for demos, streams, and video recordings.
  - **4 live writing modes (`On Stop`, `Live Words`, `Live Stream`, `HUD Only`):** Watch words appear in real time as you speak — `Live Stream` computes minimal UTF-8 backspace/type diffs token-by-token right at your cursor (phrase-on-pause on ONNX engines), `Live Words` streams TinyASR's stabilized `open` words live at your cursor with low flicker (~0.5s, never waiting for sentence end), `On Stop` shows live HUD words and pastes the clean final transcript when you finish, and `HUD Only` displays pure live subtitles without touching your clipboard or focused app.
  - **4 trigger modes (`Toggle`, `Hold / PTT`, `Hands-Free`, `Always-On`):** Tap once to start/stop, hold to talk, go **Hands-Free** with automatic silence stop (default `3s`), or enable continuous **Always-On** listening that commits each utterance on pauses and keeps listening seamlessly without shutting off the mic.
  - **1-click Experience Profiles & live Start controls:** Switch instantly right on the **Start** screen between **Precision**, **Live Flow**, **Hands-Free**, and **Studio / Video** — complete with an in-app **Live Transcript Feed**, **Pause / Resume**, **Stop**, **Cancel**, and **Copy** controls.
  - **Instant remote-control CLI (`voxblu-ctl`):** Toggle Always-On HUD, pause/resume, switch trigger/writing modes, or jump into any experience profile in `< 0.4 ms` from any window-manager keybind or script.
  - **Responsive layout at every screen size:** Fluidly adapts between full-screen (`228pt` sidebar), medium tiled splits (`168pt` rail), and narrow floating windows (`440×420` compact top pill navigation + stacked cards and tables) with zero letter-wrapping or overflow.
  - **Input & Output Device Selection:** Pick the exact **microphone** and **speaker/headphones** by friendly name across PipeWire/Pulse (incl. USB mics, Bluetooth headsets, and virtual sources like `Easy Effects Source`), macOS CoreAudio, and Windows (`waveIn`/`waveOut`) — with live **input gain** (`75%–250%`), **auto-stop on silence** (`Off`, `2s`, `3s`, `5s`, `8s`), and a **Test sound** button for playback chimes.
  - **Personalized Hotkey Builder:** Record shortcuts live *or* type any custom combination manually with clickable modifier chips (`Super`/`Cmd`, `Ctrl`, `Alt`, `Shift`) — supports `F1–F24`, punctuation (`;`, `` ` ``, `/`, …), `CapsLock`, `RightAlt`/`RightCtrl`, `Mouse4`/`Mouse5`, plus 4 independent slots (**Toggle**, **Hold/PTT**, **Cancel**, **Paste Last**).
  - **Clean, scannable Models browser:** Compact active-engine summary with language picker (works for both **TinyASR** *and* **Parakeet/Whisper/SenseVoice/Qwen3**!), filter tabs (`All`, `Installed`, `Pro`, `TinyASR`), live search, 2-column Pro engine cards, compact tabular TinyASR list, expandable **Specs** toggle, and configurable **CPU threads** (`Auto` / `2` / `4` / `6` / `8`).
  - **5 paste methods & text formatting:** `Smart Paste` (auto-switches `Ctrl+V` in chats/editors vs. `Ctrl+Shift+V` in terminals on Hyprland), `Ctrl+Shift+V`, `Shift+Insert`, `Direct Type`, and `Copy Only`; optional **Auto-Enter** (send immediately), configurable **clipboard restore delay** (`300–2500 ms`), **auto-capitalize**, and instant local **filler-word removal** (`um`, `uh`, `erm`, `er`, `ah`, `hmm`).
  - **Reliable modifier-chord PTT pasting:** Explicitly releases held modifiers (`Alt`/`Super`/`Shift`/`Ctrl`) before sending chords and adds a `220 ms+` settle delay for modifier Push-to-Talk hotkeys (like `Ctrl+Alt+Space`) so Electron/Chromium chats never drop the paste.
  - **Audio cues & focus:** 4 synthesized chime styles (`Marimba`, `Soft Pop`, `Bell`, `Click`) with adjustable volume, targeted mute-output-while-recording, Silero VAD, and a `Hidden` overlay option.
  - **Optional LLM post-processing (OFF by default):** Clean filler words or adjust punctuation using local Ollama (`127.0.0.1`) or any HTTPS OpenAI-compatible endpoint (`${output}` template), falling back cleanly to the raw transcript on error.
  - **Startup, data & privacy:** Launch on login (XDG autostart `--hidden`), start hidden, close to background, custom dictionary/replacements, **history retention limit** (`50`–`1000` / Unlimited), one-click **Config & Models folder** buttons, and **zero-PII Diagnostics copy**.
- **Privacy-safe update notifier:** Optionally checks public GitHub Releases (`api.github.com/repos/Vassity/voxblu/releases/latest`) with a generic `VoxBlu/<version>` User-Agent — **no telemetry, no machine IDs, no personal data**. Toggleable (`check_updates`) with a quiet dismissible banner and manual Check now button.
- **Speech-to-text only:** No voice cloning, no TTS, no accounts.

---

## Overlay Presets

<img src="docs/assets/presets.svg" alt="VoxBlu 5 GPU Overlay Animation Presets" width="100%">

Every preset uses a perceptual decibel scale (`-52 dBFS` → `-6 dBFS`), peak-attack smoothing, and state-aware transitions (`Listening` → `Detecting` → `Polishing` → `Pasted` → `Error`). The Dashboard previews and live Wayland HUD share the exact same renderer (`src/ui/visuals.blood`).

---

## Dashboard Preview

<img src="docs/assets/dashboard-preview.svg" alt="VoxBlu v2.6 Dashboard Layout Preview" width="100%">

Calm, customer-ready studio UI inspired by [Handy](https://github.com/cjpais/Handy), Linear, Raycast, Wispr Flow, and Craft — with **Midnight** (warm velvet slate) & **Warm Paper** (cream linen) themes, 5 WCAG-tuned accents (**Sky Blu**, **Seafoam**, **Coral**, **Matcha**, **Ink**), Apple-style squircle surfaces, crisp vector icons, bespoke themed controls, and **Blu** — VoxBlu's tiny state-aware companion:
1. **Start** — Live Blu + waveform hero, **in-app Live Transcript Feed** with timer/word count + **Pause / Resume / Stop / Cancel**, **1-click Experience Profiles** (`Precision`, `Live Flow`, `Hands-Free`, `Studio / Video`), quick Trigger / Writing / HUD visibility controls, **last paste status & live speed (`ms · × RT`)**, `X of 4 ready` setup checklist, and recent transcripts.
2. **Models** — Compact **Active Engine + Language picker** (works for TinyASR *and* Pro ONNX engines), **filter tabs (`All` / `Installed` / `Pro` / `TinyASR`) + search + Specs toggle**, **2-column Pro Engine cards** (`sherpa-onnx v2.0.4`, CUDA toggle, CPU threads), **scannable TinyASR table** with language badges & 5-pip Speed/Quality meters, and 3-column companion modules (`Silero VAD`, `TinyLID`, `TinyPar`).
3. **Audio** — **24-bar segmented VU meter** with live 3-second dBFS test, **input gain** (`75%–250%`), **silence auto-stop**, **friendly Microphone & Speaker/Headphone selectors** (+ **Test sound** button), **4 chime styles + volume**, **targeted mute while recording**, and `Fast` / `Accurate` / **CPU threads** controls.
4. **Hotkey** — **Writing mode** (`On Stop`, `Live Words`, `Live Stream`, `HUD Only`), **Paste method & clipboard handling** (`Smart`, `Ctrl+Sh+V`, `Shift+Ins`, `Type`, `Copy`, restore clipboard + delay cycle, **Auto-Enter**, trailing space, max duration), **Trigger mode** (`Toggle`, `Hold / PTT`, `Auto`, `Always-On`), **Personalized Hotkey Builder** (4 slots: `Toggle` / `PTT` / `Cancel` / `Paste Last`, live recorder + manual custom chord editor + clickable modifier chips, `F1–F24`, punctuation, `RightAlt`/`CapsLock`), live **Test Area**, and auto-generated `voxblu-ctl` snippets (incl. pause, HUD toggle, studio profile, cancel & paste-last).
5. **Overlay** — Prominent **HUD visibility** (`On Speak`, `Always On`, `Hidden`), 5 presets, positions, 4 sizes (`Compact`, `Standard`, `Wide`, **`Studio` 2-line video captions**), opacity (`60%–100%`), live rolling captions, **timer & word count toggle**, and accent palette.
6. **Dictionary** (with **Auto-capitalize** & local **Remove filler words** toggles) · **Post-Process** (Ollama / OpenAI / Groq presets, `${output}` prompt, off by default) · **History** (measured latency + **Copy All / Export `.md`**) · **Settings** (**Updates**, Launch on login, Start hidden, **History retention limit**, **Config/Models folder openers**, **Copy diagnostics**, theme studio, About).

---

## Architecture

<img src="docs/assets/architecture.svg" alt="VoxBlu Architecture Pipeline" width="100%">

- **Native app:** Written in Blood `0.0.28` with `pkg/ui` (wgpu-native Vulkan/Metal/D3D12 + Wayland layer-shell).
- **Minimal C host shim (`native/`):** ALSA/PipeWire 16 kHz mono capture (cached format, condvar open, non-blocking wake-pipe stop), safe `fork`/`execvp` paste & injection (never shell strings, async clipboard restore), Unix domain socket IPC (`0600`) with a ~17 KB zero-dependency `voxblu-ctl` helper (< 0.4 ms daemon wake), auto-scaled TinyASR threads (4–8), and **system `libcurl` + `zlib`** HTTPS model downloads (avoiding Blood's unaudited TLS).
- **Speech engine:** Static `libtinyasr.a` built cleanly from pinned commit `c2e03f26442ab2e4b9e14c3919a85eede2f86d84` (`third_party/tinyasr/PIN`).

---

## Models

All models are downloaded on demand into `$XDG_DATA_HOME/voxblu/models/` (never bundled inside the repo or release tarball). Estimates below match the **Speed** & **Quality** meters inside VoxBlu (typical laptop CPU, 3-second clip).

### Built-In TinyASR Packs (`TelegramMessenger/TinyASR`, CPU INT4, live streaming)

| Pack | Languages | Download | RAM | Speed (est.) | Quality (est.) |
| --- | --- | ---: | ---: | --- | --- |
| `en-es-it-pt` *(Default)* | English, Spanish, Italian, Portuguese | 32.2 MB | ~120 MB | `~18× RT` (~0.17s) | `~7.8% EN WER` |
| `en-ru-uk` | English, Russian, Ukrainian | 33.4 MB | ~125 MB | `~18× RT` (~0.17s) | `~5.1% RU · 6.5% UK` |
| `fr-de` | French, German | 32.3 MB | ~120 MB | `~18× RT` (~0.17s) | `~8.0% est. WER` |
| `nl-sv-no-da-is-af` | Dutch, Swedish, Norwegian, Danish, Icelandic, Afrikaans | 38.3 MB | ~140 MB | `~15× RT` (~0.20s) | `~8.5% est. WER` |
| `pl-cs-sk` | Polish, Czech, Slovak | 31.8 MB | ~120 MB | `~18× RT` (~0.17s) | `~8.2% est. WER` |
| `ja` | Japanese | 38.8 MB | ~140 MB | `~15× RT` (~0.20s) | `~7.9% est. CER` |
| `ko` | Korean | 37.8 MB | ~135 MB | `~15× RT` (~0.20s) | `~8.0% est. CER` |
| `zh` | Chinese (Mandarin) | 37.2 MB | ~135 MB | `~15× RT` (~0.20s) | `~7.5% est. CER` |
| `ar` | Arabic | 31.3 MB | ~120 MB | `~18× RT` (~0.17s) | `~8.8% est. WER` |
| `hi-mr-ur` | Hindi, Marathi, Urdu | 31.8 MB | ~120 MB | `~18× RT` (~0.17s) | `~8.6% est. WER` |
| `tr-az` | Turkish, Azerbaijani | 31.3 MB | ~120 MB | `~18× RT` (~0.17s) | `~8.1% est. WER` |
| `id-ms` | Indonesian, Malay | 31.3 MB | ~120 MB | `~18× RT` (~0.17s) | `~5.9% ID WER` |
| `vi` | Vietnamese | 36.8 MB | ~135 MB | `~15× RT` (~0.20s) | `~8.3% est. WER` |

Companion files:
- `silero_vad.onnx` (**1.9 MB**, required for TinyASR) — Voice activity detection
- `tinylid.bin` (**3.9 MB**, optional) — 78-language spoken language identification
- `tinypar.tpar` (**0.7 MB**, optional) — Automatic paragraph formatting on stop

### Installable Pro & Heavy Engines (`sherpa-onnx v2.0.4`, 1-click install, optional `43 MB` runtime)

| Engine | Languages | Download | RAM | Speed (est.) | Quality (est.) | License |
| --- | --- | ---: | ---: | --- | --- | --- |
| **Parakeet TDT 0.6B v3** (INT8) | 25 European langs · auto-detect | 465 MB | ~900 MB | `~12× RT` (~0.25s) | `~6.3% EN WER` | CC-BY 4.0 |
| **Whisper Large v3 Turbo** (INT8) | 99 languages · digits | 537 MB | ~1.1 GB | `~5× RT` (~0.60s) | `~5.8% EN WER` | MIT |
| **Qwen3-ASR 0.6B** (INT8) | Multilingual & accents | 837 MB | ~1.6 GB | `~3× RT` (~1.0s) | `~5.5% est. WER` | Apache 2.0 |
| **SenseVoice Small** (INT8) | EN, ZH, JA, KO, YUE · ITN | 158 MB | ~400 MB | `~24× RT` (~0.12s) | `~7.2% est. WER` | MIT / Apache 2.0 |
| **Moonshine Tiny EN** (Quantized) | English only | 28 MB | ~180 MB | `~28× RT` (~0.11s) | `~9.1% EN WER` | MIT |

Published TinyASR English FLEURS WER is **~7.8%** (Russian **5.1%**, Ukrainian **6.5%**, Indonesian **5.9%** — see [full TinyASR benchmarks](https://dkaraush.github.io/tinyasr/benchmark.html)).

---

## Install & Build

### Platform Support Matrix

| Platform | GPU Renderer | Audio Capture | Auto-Paste / Typing | IPC | Status |
| --- | --- | --- | --- | --- | --- |
| **Linux (Hyprland / Sway / River / Niri / KDE Wayland)** | Vulkan (`wgpu-native`) + `zwlr_layer_shell_v1` | ALSA / PipeWire | `wl-copy` + `wtype` | Unix socket | **Verified** |
| **Linux (X11)** | Vulkan (`wgpu-native`) | ALSA / PipeWire | `xclip` + `xdotool` | Unix socket | Supported |
| **Linux (GNOME Wayland)** | Vulkan (`wgpu-native`) | ALSA / PipeWire | Copy-only (or `ydotool`) | Unix socket | Degraded* |
| **macOS (Apple Silicon, 15+)** | Metal | CoreAudio (`AudioQueue`) | `pbcopy` + `CGEvent` (`Cmd+V`) | Unix socket | **CI build** |
| **Windows 10/11 (x86-64)** | Direct3D 12 | `winmm` (`waveInOpen`) | Native Win32 Clipboard + `SendInput` | Named Pipe | **CI build** |
| **iOS / Android / Web (WASM)** | Blood `pkg/ui` mobile/web | Platform / WebAudio | — | — | Planned (v1.2) |

*\*GNOME Wayland (Mutter) does not implement `zwlr_layer_shell_v1` or `zwp_virtual_keyboard_manager_v1` and lacks native key-release bindings.*

### Build from Source

Prerequisites on all OSes:
- [Blood `0.0.28`](https://blood-lang.org)
- Rust & Cargo (to compile `libtinyasr.a` / `tinyasr.lib`)

#### Linux x86-64
Also requires Clang 19+, `wgpu-native v29.0.1.1` in `/usr/local/{include/webgpu,lib}`, and dev packages (`wayland-client`, `wayland-cursor`, `xcb`, `xkbcommon`, `freetype2`, `harfbuzz`, `fontconfig`, `alsa`, `libpipewire-0.3`, `libcurl`, `zlib`).
```sh
git clone https://github.com/Vassity/voxblu.git && cd voxblu
./scripts/build-tinyasr.sh
blood test
blood build voxblu.main -o build/voxblu
cc -std=c11 -Wall -Wextra -O2 native/voxblu_ctl.c -o build/voxblu-ctl
./build/voxblu --headless-smoke
```

#### macOS (Apple Silicon)
Requires Xcode Command Line Tools 16.3+.
```sh
git clone https://github.com/Vassity/voxblu.git && cd voxblu
./scripts/build-tinyasr.sh
blood build voxblu.main -o build/voxblu
cc -std=c11 -Wall -Wextra -O2 native/voxblu_ctl.c -o build/voxblu-ctl
./build/voxblu --headless-smoke
```
*(Grant Microphone permission, and Accessibility permission in System Settings → Privacy & Security for automatic `Cmd+V` paste.)*

#### Windows 10/11 (x86-64, PowerShell)
No external clipboard, typing, `curl`, or `zlib` DLLs required — uses native Win32, `WinHTTP`, and Blood's built-in `std.compress.gzip`.
```powershell
git clone https://github.com/Vassity/voxblu.git; cd voxblu
./scripts/build-tinyasr.ps1
blood build voxblu.main -o build/voxblu.exe
./build/voxblu.exe --headless-smoke
```

### Usage & Hotkey Binding

```sh
voxblu                     # Open Dashboard (or focus running instance)
voxblu daemon              # Start headless in background for hotkeys
voxblu toggle --launch          # Toggle recording (auto-launches daemon if absent)
voxblu start / stop             # Push-to-talk press / release
voxblu pause                    # Pause or resume active recording without losing text
voxblu cancel                   # Cancel active recording without pasting
voxblu paste-last               # Re-paste the most recent transcript
voxblu hud-toggle               # Pin/unpin Always-On floating HUD instantly
voxblu hud-always-on | hud-auto | hud-hide
voxblu mode-toggle | mode-ptt | mode-hands-free | mode-always-on
voxblu live-on-stop | live-words | live-stream | live-caption
voxblu profile-precision | profile-live-flow | profile-hands-free | profile-studio
voxblu status                   # Print idle | detecting | listening | paused | polishing | pasted | error
voxblu transcribe file.wav      # Offline WAV transcription [--lang en|auto|...]
voxblu quit                     # Clean shutdown
```

**Hyprland** (`~/.config/hypr/hyprland.conf`) — use `voxblu-ctl` for instant sub-millisecond triggering (or `voxblu` directly):
```conf
bind = SUPER, H, exec, voxblu-ctl toggle --launch
# Or push-to-talk:
bind  = , F9, exec, voxblu-ctl start
bindr = , F9, exec, voxblu-ctl stop
```

**Hyprland Lua** (`hl.bind`):
```lua
hl.bind("CTRL + ALT + SPACE", hl.dsp.exec_cmd("voxblu-ctl start"), { description = "VoxBlu start" })
hl.bind("CTRL + ALT + SPACE", hl.dsp.exec_cmd("voxblu-ctl stop"), { release = true, ignore_mods = true, transparent = true, non_consuming = true, description = "VoxBlu stop" })
```

**Sway** (`~/.config/sway/config`):
```conf
bindsym $mod+h exec voxblu-ctl toggle --launch
```

> **Key order note:** Compositor bindings ignore **modifier** order (e.g. `Ctrl→Alt→Space` and `Alt→Ctrl→Space` both work), and `ignore_mods = true` handles releasing a modifier before `Space`. Pressing a regular key like `Space` *before* its modifiers is not supported by pure Wayland compositor binds — for strict any-order chords, use a single key (e.g. `F9`) or an opt-in low-level key watcher.

---

## Privacy & Update Checker

- Config files (including any optional post-processing API key) are written atomically with mode **`0600`**.
- Post-processing is **OFF by default**, restricts plain `http://` strictly to `127.0.0.1` / `localhost` (e.g. Ollama), requires `https://` elsewhere, and falls back to your raw transcript on any error.
- The update notifier only hits `https://api.github.com/repos/Vassity/voxblu/releases/latest` with a generic `VoxBlu/<version>` User-Agent — no telemetry, no IP tracking beyond standard HTTPS, no machine IDs. Disable anytime in **Settings → Updates** (`check_updates = false`).
- Active window class checks for terminal-aware `Ctrl+Shift+V` happen transiently in memory and are never logged or persisted.

---

## Roadmap

- **v1.0 (Current):** Native Blood dashboard (9 tabs), 5 GPU overlay presets + `Hidden` mode, TinyASR streaming + `beam=4`, **5 installable `sherpa-onnx v2.0.4` engines** (Parakeet v3, Whisper Turbo, Qwen3-ASR 0.6B, SenseVoice, Moonshine), **Speed & Quality meters**, full **Handy parity** (smart paste, modifier release, `850 ms` clipboard restore, chimes, auto-mute, post-processing, autostart), **opt-in GitHub release update notifier**, static website.
- **v1.1 (Planned):** Automated CUDA runtime downloader option & in-app one-click model benchmark runner.
- **v1.2 (Planned):** Signed macOS (Metal) & Windows (D3D12) releases, plus in-browser TinyASR WebAssembly demo on the website.

---

## License & Credits

- **VoxBlu:** [MIT License](LICENSE) © 2026 Vassity
- **Third-party notices:** See [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) (`dkaraush/tinyasr`, `TelegramMessenger/TinyASR`, Silero VAD, `anomalyco/blood`, `wgpu-native`).
- **Inspiration:** Dashboard clarity inspired by [Handy](https://github.com/cjpais/Handy); perceptual waveform scaling and layer-shell OSD inspired by [Voxtype](https://github.com/peteonrails/voxtype).
