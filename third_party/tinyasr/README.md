# TinyASR Dependency Pin

VoxBlu links statically against `libtinyasr.a` built from [`dkaraush/tinyasr`](https://github.com/dkaraush/tinyasr) (Apache License 2.0) at the commit SHA recorded in `PIN`.

Source code is not vendored into this repository. Run:

```sh
./scripts/build-tinyasr.sh
```

This fetches the pinned commit into `build/tinyasr-src/` (git-ignored), compiles `cargo build --release --features c-api`, and copies `libtinyasr.a`, `tinyasr.h`, and `tinylid.h` into `build/tinyasr/`.
