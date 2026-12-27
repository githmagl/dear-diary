#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
# Builds and runs tools/tests/test_catalog_playable.cpp natively (Linux, ASan+UBSan) against the repo catalog.
set -e
cd "$(dirname "$0")/../.."
out="${TMPDIR:-/tmp}/dd_test_catalog_playable.bin"
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Iinclude \
    tools/tests/test_catalog_playable.cpp src/dear_diary_storage.cpp -o "$out" -lpthread
"$out"
