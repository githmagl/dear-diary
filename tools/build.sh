#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
# Build DearDiary.asi (Kerosene addon) with clang-cl + lld-link against the MSVC CRT/SDK from xwin
# (/MT static CRT, x64). Same recipe as Kerosene's build.bat, cross-compiled on Linux.
#
# Usage:
#   tools/build.sh [--with-lab] [--local | --remote] [--host USER@HOST] [--remote-dir DIR]
#
#   --with-lab    also define DEARDIARY_ENABLE_LAB (Checkpoint Lab / research inspector)
#   --local       build on this machine (needs clang-cl, lld-link, llvm-lib, xwin CRT/SDK)
#   --remote      rsync src/include/tools/data to the build host, build there, copy the .asi back
#                 (default when clang-cl/xwin are not available locally)
#   --host        build host (default env DEARDIARY_BUILD_HOST)
#   --remote-dir  repo mirror on the build host (default Games/dear-diary, env DEARDIARY_REMOTE_DIR)
#
# Env overrides (local build): XWIN_DIR (default ~/.cache/cargo-xwin/xwin), VICEHOOK_SDK (folder with
# inc/natives.h; default ~/Games/kerosene-src/sdk/vicehook or ~/progetti/kerosene-src/sdk/vicehook).
#
# Sources: every src/*.cpp. Dear Diary v3.0 is standalone, so these must be there: dear_diary.cpp,
# dear_diary_storage.cpp (vault / pages / search / checkpoints, replaces larp-save-diary.py),
# dear_diary_capture.cpp (D3D12 Present readback + BitBlt fallback, GDI+ JPEG), dear_diary_overlay.cpp,
# dear_diary_checkpoint.cpp, dear_diary_loadout.cpp (weapon presets after a restored checkpoint),
# dear_diary_replay_ui.cpp ("Replay Missioni" screen + UiEventMgr::Post / RBF factory detours)
# (dear_diary_lab.cpp compiles to stubs without --with-lab). Link: ViceHook user32 gdi32 gdiplus (BitBlt, GDI+;
# d3d12 / dxgi / xinput are loaded at run time: no import libs needed).
#
# Output: build/DearDiary.asi (+ build/obj/*.obj) and build/DearDiary.asi.flags (with-lab=0/1, sha256,
# git revision, build time). tools/deploy.sh refuses an .asi whose .flags is missing / stale / with-lab=1
# (unless --allow-lab). Deploy with tools/deploy.sh.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WITH_LAB=0
MODE=auto
HOST="${DEARDIARY_BUILD_HOST:-}"
REMOTE_DIR="${DEARDIARY_REMOTE_DIR:-Games/dear-diary}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --with-lab) WITH_LAB=1; shift ;;
    --local) MODE=local; shift ;;
    --remote) MODE=remote; shift ;;
    --host) HOST="$2"; shift 2 ;;
    --remote-dir) REMOTE_DIR="$2"; shift 2 ;;
    -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
    *) echo "build.sh: unknown arg: $1" >&2; exit 2 ;;
  esac
done

XWIN="${XWIN_DIR:-$HOME/.cache/cargo-xwin/xwin}"

have_local_toolchain() {
  command -v clang-cl >/dev/null 2>&1 && command -v lld-link >/dev/null 2>&1 && [[ -d "$XWIN/crt/include" ]]
}

if [[ "$MODE" == auto ]]; then
  if have_local_toolchain; then MODE=local; else MODE=remote; fi
fi

lab_args=()
[[ "$WITH_LAB" -eq 1 ]] && lab_args=(--with-lab)

# ---------------------------------------------------------------- remote build
if [[ "$MODE" == remote ]]; then
  echo "=== Remote build on $HOST:$REMOTE_DIR (with-lab=$WITH_LAB) ==="
  ssh -o ConnectTimeout=5 "$HOST" "mkdir -p '$REMOTE_DIR/build'"
  # src/ and include/ mirrored exactly (a deleted .cpp must not keep being compiled)
  rsync -az --delete "$REPO/src/" "$HOST:$REMOTE_DIR/src/"
  rsync -az --delete "$REPO/include/" "$HOST:$REMOTE_DIR/include/"
  rsync -az "$REPO/tools/" "$HOST:$REMOTE_DIR/tools/"
  if [[ -d "$REPO/data" ]]; then
    rsync -az "$REPO/data/" "$HOST:$REMOTE_DIR/data/"
  fi
  ssh "$HOST" "cd '$REMOTE_DIR' && DEARDIARY_GIT_REV='$(git -C "$REPO" describe --always --dirty 2>/dev/null || echo unknown)' bash tools/build.sh --local ${lab_args[*]:-}"
  mkdir -p "$REPO/build"
  # .asi and its .flags travel together (P2-35): a stale .flags next to a new .asi would fail deploy's check
  rm -f "$REPO/build/DearDiary.asi.flags"
  rsync -az "$HOST:$REMOTE_DIR/build/DearDiary.asi" "$REPO/build/DearDiary.asi"
  rsync -az "$HOST:$REMOTE_DIR/build/DearDiary.asi.flags" "$REPO/build/DearDiary.asi.flags"
  echo "Fetched -> $REPO/build/DearDiary.asi ($(stat -c %s "$REPO/build/DearDiary.asi") bytes)"
  sed 's/^/  /' "$REPO/build/DearDiary.asi.flags"
  exit 0
fi

# ---------------------------------------------------------------- local build
have_local_toolchain || {
  echo "build.sh: clang-cl/lld-link or xwin CRT ($XWIN) missing; use --remote" >&2
  exit 1
}

SDK="${VICEHOOK_SDK:-}"
if [[ -z "$SDK" ]]; then
  for cand in "$HOME/Games/kerosene-src/sdk/vicehook" "$HOME/progetti/kerosene-src/sdk/vicehook" "$REPO/../kerosene-src/sdk/vicehook"; do
    if [[ -f "$cand/inc/natives.h" ]]; then SDK="$cand"; break; fi
  done
fi
[[ -n "$SDK" && -f "$SDK/inc/natives.h" ]] || { echo "build.sh: ViceHook SDK not found (set VICEHOOK_SDK)" >&2; exit 1; }

OUT="$REPO/build"
mkdir -p "$OUT/obj"

# ViceHook.lib: SDK's own, else generate it from ViceHook.def (as Kerosene's build.bat does)
VHLIBDIR=""
for cand in "$SDK" "$SDK/lib" "$SDK/../../build"; do
  if [[ -f "$cand/ViceHook.lib" ]]; then VHLIBDIR="$(cd "$cand" && pwd)"; break; fi
done
if [[ -z "$VHLIBDIR" ]]; then
  [[ -f "$SDK/ViceHook.def" ]] || { echo "build.sh: neither ViceHook.lib nor ViceHook.def in $SDK" >&2; exit 1; }
  llvm-lib /nologo /machine:x64 /def:"$SDK/ViceHook.def" /out:"$OUT/ViceHook.lib" >/dev/null
  VHLIBDIR="$OUT"
fi

shopt -s nullglob
SRCS=("$REPO"/src/*.cpp)
shopt -u nullglob
[[ ${#SRCS[@]} -gt 0 ]] || { echo "build.sh: no sources in $REPO/src" >&2; exit 1; }
for req in dear_diary.cpp dear_diary_storage.cpp dear_diary_capture.cpp dear_diary_overlay.cpp dear_diary_checkpoint.cpp \
           dear_diary_loadout.cpp dear_diary_replay_ui.cpp dear_diary_txd.cpp; do
  [[ -f "$REPO/src/$req" ]] || { echo "build.sh: missing src/$req (v3.1 standalone needs it)" >&2; exit 1; }
done

defs=(/D_CRT_SECURE_NO_WARNINGS)
[[ "$WITH_LAB" -eq 1 ]] && defs+=(/DDEARDIARY_ENABLE_LAB)

echo "=== Building DearDiary.asi (with-lab=$WITH_LAB) ==="
printf '  %s\n' "${SRCS[@]#$REPO/}"
echo "  SDK=$SDK  XWIN=$XWIN  ViceHook.lib in $VHLIBDIR"

rm -f "$OUT/DearDiary.asi.tmp" "$OUT/DearDiary.asi.flags"
clang-cl --target=x86_64-pc-windows-msvc -fuse-ld=lld-link \
  /nologo /std:c++17 /O2 /EHsc /MT /LD /utf-8 /W3 "${defs[@]}" \
  -Wno-unused-command-line-argument \
  /imsvc "$XWIN/crt/include" /imsvc "$XWIN/sdk/include/ucrt" \
  /imsvc "$XWIN/sdk/include/um" /imsvc "$XWIN/sdk/include/shared" \
  /I"$REPO/include" /I"$SDK/inc" \
  /Fo"$OUT/obj/" "${SRCS[@]}" \
  /link /LIBPATH:"$XWIN/crt/lib/x86_64" /LIBPATH:"$XWIN/sdk/lib/um/x86_64" /LIBPATH:"$XWIN/sdk/lib/ucrt/x86_64" \
  /LIBPATH:"$VHLIBDIR" ViceHook.lib user32.lib gdi32.lib gdiplus.lib \
  /OUT:"$OUT/DearDiary.asi.tmp"

mv -f "$OUT/DearDiary.asi.tmp" "$OUT/DearDiary.asi"
rm -f "$OUT/DearDiary.asi.lib" "$OUT/DearDiary.asi.exp"

# P2-35: build stamp read by tools/deploy.sh (written after the .asi, atomically)
SHA="$(sha256sum "$OUT/DearDiary.asi" | cut -d' ' -f1)"
GIT_REV="${DEARDIARY_GIT_REV:-$(git -C "$REPO" describe --always --dirty 2>/dev/null || echo unknown)}"
{
  echo "with-lab=$WITH_LAB"
  echo "sha256=$SHA"
  echo "git=$GIT_REV"
  echo "built=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
} > "$OUT/DearDiary.asi.flags.tmp"
mv -f "$OUT/DearDiary.asi.flags.tmp" "$OUT/DearDiary.asi.flags"
echo "Built $OUT/DearDiary.asi ($(stat -c %s "$OUT/DearDiary.asi") bytes, sha256 ${SHA:0:16}, with-lab=$WITH_LAB, git $GIT_REV)"
