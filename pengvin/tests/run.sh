#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
# Checks of the PengVIn layer, after pengvin/build.sh. SAVES=<saves>/7952987A is copied, never touched; without it the
# Vault check runs on an empty folder.
set -euo pipefail
cd "$(dirname "$0")/../.."
PENGVIN_SRC="${PENGVIN_SRC:-$HOME/Games/PengVIn}"
OUT="${OUT:-$PWD/pengvin/build}"
CXX="${CXX:-g++}"
T="$OUT/test"
rm -rf "$T/run"
mkdir -p "$T/run/data" "$T/run/7952987A/saves"
F=(${EXTRA_FLAGS:-} -std=c++17 -O1 -g -Wall -DDEARDIARY_PENGVIN=1 -Ipengvin/compat -Ipengvin/include -Iinclude -isystem "$PENGVIN_SRC/crates/pengvin-mod/include")
"$CXX" "${F[@]}" pengvin/tests/test_render.cpp pengvin/src/render.cpp -o "$T/test_render" &
a=$!
"$CXX" "${F[@]}" pengvin/tests/test_host.cpp -o "$T/test_host" -ldl -lpthread
wait $a
"$T/test_render" "$T/run"
if [ -n "${SAVES:-}" ]; then cp -a "$SAVES/saves/." "$T/run/7952987A/saves/"; fi
timeout 60 "$T/test_host" "$OUT/DearDiary" "$T/run/data" "$T/run/7952987A"
