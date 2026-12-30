#!/usr/bin/env bash
set -euo pipefail

# Scans tracked files (and git log when commits exist) for accidental personal info.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

FAIL=0
CURRENT_USER="$(id -un 2>/dev/null || true)"

# Build pattern list carefully so this script itself never triggers false positives.
PATTERNS=(
    '/home/[a-zA-Z0-9._-]+'
    '/Users/[a-zA-Z0-9._-]+'
    'C:\\Users\\[a-zA-Z0-9._-]+'
    'gho_[A-Za-z0-9]{20,}'
    'ghp_[A-Za-z0-9]{20,}'
    'sk-[A-Za-z0-9]{20,}'
    'AKIA[0-9A-Z]{16}'
    'OmniTrading'
)

if [[ -n "$CURRENT_USER" && "$CURRENT_USER" != "runner" && "$CURRENT_USER" != "root" && "$CURRENT_USER" != "vassity" ]]; then
    PATTERNS+=("\\b${CURRENT_USER}\\b")
fi

# Collect candidate files (tracked files + untracked non-ignored files)
mapfile -t FILES < <(git ls-files --cached --others --exclude-standard | grep -vE '^(scripts/privacy-audit\.sh|build/|target/)' || true)

if [[ ${#FILES[@]} -gt 0 ]]; then
    for pat in "${PATTERNS[@]}"; do
        if grep -EnI "$pat" -- "${FILES[@]}" 2>/dev/null \
            | grep -vE 'example\.com|noreply\.github\.com|box-shadow|text-shadow|drop-shadow|shadowBlur|shadowColor|shadowOffset|shadowless|shadowed'; then
            echo "PRIVACY AUDIT FAIL: matched pattern '$pat' in working tree" >&2
            FAIL=1
        fi
    done

    # Check for non-noreply emails (allow example.com, users.noreply.github.com, license URLs)
    if grep -EnI '[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}' -- "${FILES[@]}" 2>/dev/null \
        | grep -vE 'users\.noreply\.github\.com|example\.com|@font|@[0-9]|svg|media|keyframes|supports|import|font-face|layer|derive|repr|export|c_fn|indirect|budget|overflow|prelude|tag|v[0-9]|tinyasr|wgpu|blood' \
        | grep -vE 'https?://'; then
        echo "PRIVACY AUDIT FAIL: found unexpected email address in files" >&2
        FAIL=1
    fi
fi

# Check git commit author/committer emails if any commits exist
if git rev-parse --verify HEAD >/dev/null 2>&1; then
    BAD_AUTHORS="$(git log --format='%ae %ce %an %cn' | grep -v 'users\.noreply\.github\.com' || true)"
    if [[ -n "$BAD_AUTHORS" ]]; then
        echo "PRIVACY AUDIT FAIL: non-noreply email in git history:" >&2
        echo "$BAD_AUTHORS" >&2
        FAIL=1
    fi
fi

if [[ "$FAIL" -ne 0 ]]; then
    exit 1
fi
echo "privacy-audit: PASS (0 leaks found)"
