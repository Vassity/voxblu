#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PIN_FILE="$ROOT/third_party/tinyasr/PIN"
OUT_DIR="$ROOT/build/tinyasr"
SRC_DIR="$ROOT/build/tinyasr-src"

if [[ ! -f "$PIN_FILE" ]]; then
    echo "error: missing pin file at $PIN_FILE" >&2
    exit 1
fi
PIN="$(tr -d '[:space:]' < "$PIN_FILE")"

if [[ -f "$OUT_DIR/libtinyasr.a" && -f "$OUT_DIR/include/tinyasr.h" && -f "$OUT_DIR/include/tinylid.h" && -f "$OUT_DIR/.built-pin" ]]; then
    if [[ "$(cat "$OUT_DIR/.built-pin")" == "$PIN" ]]; then
        echo "tinyasr already built at $PIN ($OUT_DIR/libtinyasr.a)"
        exit 0
    fi
fi

if ! command -v cargo >/dev/null 2>&1; then
    echo "error: Rust/Cargo is required to build libtinyasr.a" >&2
    exit 1
fi

mkdir -p "$ROOT/build" "$OUT_DIR/include"

if [[ ! -d "$SRC_DIR/.git" ]]; then
    rm -rf "$SRC_DIR"
    mkdir -p "$SRC_DIR"
    git -C "$SRC_DIR" init -q
    git -C "$SRC_DIR" remote add origin https://github.com/dkaraush/tinyasr.git
fi

git -C "$SRC_DIR" fetch --depth 1 --filter=blob:none origin "$PIN" 2>/dev/null || git -C "$SRC_DIR" fetch --depth 1 origin "$PIN"
git -C "$SRC_DIR" checkout -q --detach "$PIN"

(cd "$SRC_DIR" && cargo build --release --features c-api)

cp "$SRC_DIR/target/release/libtinyasr.a" "$OUT_DIR/libtinyasr.a"
cp "$SRC_DIR/include/tinyasr.h" "$OUT_DIR/include/tinyasr.h"
cp "$SRC_DIR/include/tinylid.h" "$OUT_DIR/include/tinylid.h"
printf '%s\n' "$PIN" > "$OUT_DIR/.built-pin"

echo "Built libtinyasr.a at $PIN -> $OUT_DIR"
