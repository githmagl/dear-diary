#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
# Builds and runs tools/tests/test_native_replay.cpp natively (Linux, ASan+UBSan): RBF0 reader / writer, the
# native fwui Replay Missioni menu on the repo catalog and, with DD_VANILLA_PAUSE=<5e9d2ab23d800c3a.zmt>, the
# generated SCRN_PauseMenu. Optional: DD_RBF_DIR=<folder of .zmt> (round-trip all), DD_OUT_LAYOUT=<file>.
set -e
cd "$(dirname "$0")/../.."
out="${TMPDIR:-/tmp}/dd_test_native_replay"
mkdir -p "$out"
pids=
for src in tools/tests/test_native_replay.cpp src/dear_diary_rbf.cpp src/dear_diary_replay_ui.cpp src/dear_diary_storage.cpp; do
    g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Iinclude -DDEARDIARY_REPLAY_UI_PORTABLE_ONLY \
        -c "$src" -o "$out/$(basename "$src" .cpp).o" &
    pids="$pids $!"
done
for p in $pids; do wait "$p"; done
g++ -fsanitize=address,undefined "$out"/*.o -o "$out/test" -lpthread
"$out/test"
