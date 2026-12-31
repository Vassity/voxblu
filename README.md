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

Instead of typing into a chat box, editor, or terminal, tap a hotkey, speak naturally, and let VoxBlu paste clean, punctuated text right where your cursor is — **100% locally**, with **zero cloud APIs**, **zero telemetry**, and **no GPU required**.

- **Tiny binary & tiny models:** Compiles to a **~5 MB native executable** linked against [`dkaraush/tinyasr`](https://github.com/dkaraush/tinyasr) (Apache 2.0). Language packs are just **~30–38 MB** compressed and run pure-CPU across **75 languages & scripts**.
- **Live streaming + full-context second pass:** Shows live words in the floating overlay as you speak, then runs TinyASR's higher-accuracy `beam=4` pass (plus optional `tinypar` paragraph formatting) before pasting.
- **Auto language detection (`tinylid`):** Buffers the opening speech, detects the language from your installed packs (78 languages, ~4 MB), and replays the buffer so opening words are never dropped.
- **Never steals focus or ruins your clipboard:** Uses Wayland `zwlr_layer_shell_v1` `OverlayHud` (`keyboard: None`, click-through), saves your previous clipboard, pastes via `Ctrl+V` / `Shift+Insert`, and restores your clipboard cleanly.
- **Speech-to-text only:** No voice cloning, no TTS, no accounts.

---

## Overlay Presets

<img src="docs/assets/presets.svg" alt="VoxBlu 5 GPU Overlay Animation Presets" width="100%">

Every preset uses a perceptual decibel scale (`-52 dBFS` → `-6 dBFS`), peak-attack smoothing, and state-aware transitions (`Listening` → `Detecting` → `Polishing` → `Pasted` → `Error`). The Dashboard previews and live Wayland HUD share the exact same renderer (`src/ui/visuals.blood`).

---

## Dashboard Preview

<img src="docs/assets/dashboard-preview.svg" alt="VoxBlu v2.5 Dashboard Layout Preview" width="100%">

Calm, customer-ready studio UI inspired by [Handy](https://github.com/cjpais/Handy), Linear, Raycast, Wispr Flow, and Craft — with **Midnight** (warm velvet slate) & **Warm Paper** (cream linen) themes, 5 WCAG-tuned accents (**Sky Blu**, **Seafoam**, **Coral**, **Matcha**, **Ink**), Apple-style squircle surfaces, crisp vector icons, bespoke themed controls, and **Blu** — VoxBlu's tiny state-aware companion:
1. **Start** — Live Blu + waveform hero, `X of 4 ready` setup checklist (`Model` → `Mic` → `Hotkey` → `Overlay`), and recent transcripts.
2. **Models** — **Best All-Around** hero card with **1-click install** (auto-bundles Silero VAD), compact language packs, companion modules, and v1.1 GPU roadmap.
3. **Audio** — **24-bar segmented VU meter** with live 3-second dBFS test, device picker, and `Fast` / `Accurate` decoding toggle.
4. **Hotkey** — **Click-to-record shortcut picker** with tactile keycaps, quick presets, **live interactive Test Area**, and auto-generated compositor snippets (`Hyprland`, `Hyprland Lua`, `Sway`, `Command`).
5. **Overlay** · **Dictionary** · **History** · **Settings** (visual **Midnight / Warm Paper** theme studio cards, circular color swatch picker, background mode, and About/privacy).

---

## Architecture

<img src="docs/assets/architecture.svg" alt="VoxBlu Architecture Pipeline" width="100%">

- **Native app:** Written in Blood `0.0.28` with `pkg/ui` (wgpu-native Vulkan/Metal/D3D12 + Wayland layer-shell).
- **Minimal C host shim (`native/`):** ALSA/PipeWire 16 kHz mono capture (cached format, condvar open, non-blocking wake-pipe stop), safe `fork`/`execvp` paste & injection (never shell strings, async clipboard restore), Unix domain socket IPC (`0600`) with a ~17 KB zero-dependency `voxblu-ctl` helper (< 0.4 ms daemon wake), auto-scaled TinyASR threads (4–8), and **system `libcurl` + `zlib`** HTTPS model downloads (avoiding Blood's unaudited TLS).
- **Speech engine:** Static `libtinyasr.a` built cleanly from pinned commit `c2e03f26442ab2e4b9e14c3919a85eede2f86d84` (`third_party/tinyasr/PIN`).

---

## Models

Models are downloaded on demand from [`TelegramMessenger/TinyASR`](https://huggingface.co/TelegramMessenger/TinyASR) directly into `$XDG_DATA_HOME/voxblu/models/` (never bundled inside the repo or release tarball).

| Pack | Languages | Download Size | Notes |
| --- | --- | ---: | --- |
| `en-es-it-pt` | English, Spanish, Italian, Portuguese | 32.2 MB | Recommended default |
| `en-ru-uk` | English, Russian, Ukrainian | 33.4 MB | Strong Slavic + English accuracy |
| `fr-de` | French, German | 32.3 MB | Western European bilingual |
| `nl-sv-no-da-is-af` | Dutch, Swedish, Norwegian, Danish, Icelandic, Afrikaans | 38.3 MB | Nordic & Dutch |
| `pl-cs-sk` | Polish, Czech, Slovak | 31.8 MB | Central European |
| `ja` | Japanese | 38.8 MB | Kanji + Kana |
| `ko` | Korean | 37.8 MB | Dedicated INT4 |
| `zh` | Chinese (Mandarin) | 37.2 MB | CJK punctuation |
| `ar` | Arabic | 31.3 MB | Dedicated INT4 |
| `hi-mr-ur` | Hindi, Marathi, Urdu | 31.8 MB | South Asian trio |
| `tr-az` | Turkish, Azerbaijani | 31.3 MB | Turkic bilingual |
| `id-ms` | Indonesian, Malay | 31.3 MB | Southeast Asian bilingual |
| `vi` | Vietnamese | 36.8 MB | Dedicated INT4 |

Companion files:
- `silero_vad.onnx` (**1.9 MB**, required) — Voice activity detection
- `tinylid.bin` (**3.9 MB**, optional) — 78-language spoken language identification
- `tinypar.tpar` (**0.7 MB**, optional) — Automatic paragraph formatting on stop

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
cc -std=c23 -Wall -Wextra -O2 native/voxblu_ctl.c -o build/voxblu-ctl
./build/voxblu --headless-smoke
```

#### macOS (Apple Silicon)
Requires Xcode Command Line Tools 16.3+.
```sh
git clone https://github.com/Vassity/voxblu.git && cd voxblu
./scripts/build-tinyasr.sh
blood build voxblu.main -o build/voxblu
cc -std=c23 -Wall -Wextra -O2 native/voxblu_ctl.c -o build/voxblu-ctl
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
voxblu toggle --launch     # Toggle recording (auto-launches daemon if absent)
voxblu start / stop        # Push-to-talk press / release
voxblu status              # Print idle | detecting | listening | polishing | pasted | error
voxblu transcribe file.wav # Offline WAV transcription [--lang en|auto|...]
voxblu quit                # Clean shutdown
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

## Roadmap

- **v1.0 (Current):** Native Blood dashboard, 5 GPU overlay presets, TinyASR streaming + `beam=4` second pass, TinyLID auto-detect, TinyPar paragraphs, custom dictionary context biasing, clipboard-preserving paste, CLI/IPC, static website.
- **v1.1 (Planned):** Optional downloadable heavy GPU engine sidecars — **Qwen3-ASR 1.7B** (Apache 2.0), **Whisper Large v3 Turbo** (MIT), and **Parakeet TDT 0.6B v3** (CC-BY 4.0) — plugged cleanly into `src/engine/mod.blood`.
- **v1.2 (Planned):** Signed macOS (Metal) & Windows (D3D12) releases, plus in-browser TinyASR WebAssembly demo on the website.

---

## License & Credits

- **VoxBlu:** [MIT License](LICENSE) © 2026 Vassity
- **Third-party notices:** See [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) (`dkaraush/tinyasr`, `TelegramMessenger/TinyASR`, Silero VAD, `anomalyco/blood`, `wgpu-native`).
- **Inspiration:** Dashboard clarity inspired by [Handy](https://github.com/cjpais/Handy); perceptual waveform scaling and layer-shell OSD inspired by [Voxtype](https://github.com/peteonrails/voxtype).
