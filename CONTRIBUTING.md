# Contributing to VoxBlu

Thanks for helping make offline, native GPU speech-to-text fast and open for everyone!

## Principles
- **Local-first & private:** No telemetry, no cloud APIs, no personal data or screenshots committed to git.
- **Speech-to-text only:** VoxBlu does not include voice cloning or TTS.
- **Clean attribution:** Verify licenses before adding dependencies or models.

## Local Setup
Prerequisites on Linux x86-64:
- Blood compiler `0.0.28` (`curl -fsSL https://blood-lang.org/install.sh | sh`)
- Clang 19+
- Rust & Cargo (to compile `libtinyasr.a`)
- `wgpu-native` `v29.0.1.1` (`WGPU_NATIVE_DIR` or `$HOME/.local/wgpu-native` or `/usr/local`)
- Dev libraries: `wayland-client`, `wayland-cursor`, `xcb`, `xkbcommon`, `freetype2`, `harfbuzz`, `fontconfig`, `libpipewire-0.3`, `alsa`, `libcurl`, `zlib`

```sh
./scripts/build-tinyasr.sh
BLOOD_CC="$PWD/scripts/wgpu-clang" blood test
BLOOD_CC="$PWD/scripts/wgpu-clang" blood build voxblu.main -o build/voxblu
./scripts/privacy-audit.sh
```

## Pull Requests
1. Keep changes focused and small.
2. Run `blood test`, the C shim test suite, and `./scripts/privacy-audit.sh`.
3. Never commit downloaded model weights, build artifacts, or personal paths.
