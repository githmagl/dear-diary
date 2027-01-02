#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
# Builds and runs tools/tests/test_game_save.cpp natively (Linux, ASan+UBSan): the save asked of the game.
set -e
cd "$(dirname "$0")/../.."
out="${TMPDIR:-/tmp}/dd_test_game_save.bin"
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Iinclude tools/tests/test_game_save.cpp -o "$out"
"$out"
