#!/usr/bin/env bash
set -euo pipefail

# Installs a VoxBlu Linux x86-64 release tarball into ~/.local.
PREFIX="${PREFIX:-$HOME/.local}"
BIN_DIR="$PREFIX/bin"
LIB_DIR="$PREFIX/lib/voxblu"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if [[ ! -f "$HERE/voxblu" ]]; then
    echo "error: expected voxblu binary alongside install.sh" >&2
    exit 1
fi

mkdir -p "$BIN_DIR" "$LIB_DIR"
install -m 755 "$HERE/voxblu" "$LIB_DIR/voxblu"

if [[ -f "$HERE/voxblu-ctl" ]]; then
    install -m 755 "$HERE/voxblu-ctl" "$BIN_DIR/voxblu-ctl"
fi

if [[ -f "$HERE/libwgpu_native.so" ]]; then
    install -m 755 "$HERE/libwgpu_native.so" "$LIB_DIR/libwgpu_native.so"
fi

for doc in LICENSE THIRD-PARTY-NOTICES.md README.md; do
    if [[ -f "$HERE/$doc" ]]; then
        install -m 644 "$HERE/$doc" "$LIB_DIR/$doc"
    fi
done

cat > "$BIN_DIR/voxblu" <<EOF
#!/bin/sh
LD_LIBRARY_PATH="$LIB_DIR\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}" exec "$LIB_DIR/voxblu" "\$@"
EOF
chmod 755 "$BIN_DIR/voxblu"

echo "Installed VoxBlu to $BIN_DIR/voxblu"
echo "Run 'voxblu' to open the dashboard, or bind 'voxblu toggle' in your compositor."
