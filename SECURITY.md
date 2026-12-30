# Security Policy

## Reporting a Vulnerability

Please report security vulnerabilities through **GitHub Private Vulnerability Reporting** on this repository (`Security` → `Report a vulnerability`). Do not open public issues for unpatched security bugs.

## Scope & Design Notes
- VoxBlu runs **100% locally** and sends no audio, transcripts, or telemetry to any server.
- Model downloads from Hugging Face use **system `libcurl` over HTTPS** with atomic temporary-file writes (`*.tmp` → rename) and header verification inside `tinyasr_load_file`.
- VoxBlu does **not** use Blood's experimental/unaudited built-in TLS stack.
- IPC uses a user-private Unix domain socket under `$XDG_RUNTIME_DIR/voxblu/control.sock` with mode `0600`.
- Transcript history stays local under `$XDG_DATA_HOME/voxblu/history.jsonl` and can be disabled or cleared in Settings.
