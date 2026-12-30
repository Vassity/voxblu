# Third-Party Notices

VoxBlu is licensed under the MIT License (`LICENSE`). It builds on and interoperates with the following open-source projects:

## 1. tinyasr & tinylid
- Repository: https://github.com/dkaraush/tinyasr
- Pinned commit: `c2e03f26442ab2e4b9e14c3919a85eede2f86d84`
- License: Apache License 2.0
- Notice: VoxBlu links against `libtinyasr.a` (built from source by `scripts/build-tinyasr.sh`). Source code is not vendored inside this repository.

## 2. TelegramMessenger/TinyASR Models
- Repository: https://huggingface.co/TelegramMessenger/TinyASR
- License: Apache License 2.0
- Notice: Model weights (`.tzf.gz`, `tinypar.tpar.gz`, `tinylid.bin.gz`, and companion `silero_vad.onnx.gz`) are **not** bundled in this repository or release tarballs. Users download them on demand directly from Hugging Face into `$XDG_DATA_HOME/voxblu/models/`.

## 3. Silero VAD
- Repository: https://github.com/snakers4/silero-vad
- License: MIT License
- Notice: Used via TinyASR's built-in voice activity detection loader (`silero_vad.onnx`).

## 4. Blood Programming Language & `pkg/ui`
- Repository: https://github.com/anomalyco/blood
- Toolchain version: `0.0.28`
- License: MIT License

## 5. wgpu-native
- Repository: https://github.com/gfx-rs/wgpu-native
- Version: `v29.0.1.1`
- License: MIT OR Apache-2.0
- Notice: Used by Blood's `pkg/ui` Vulkan/Metal/D3D12 renderer.

## 6. Design Inspiration
- Dashboard usability inspired by [Handy](https://github.com/cjpais/Handy) (MIT).
- Waveform/HUD perceptual scaling and layer-shell OSD design inspired by [Voxtype](https://github.com/peteonrails/voxtype) (MIT).
- All VoxBlu code, visuals, SVGs, and website assets are original.
