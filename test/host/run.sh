#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Thomas Christoffel
# SPDX-License-Identifier: Apache-2.0
#
# Builds and runs the host tests with the system gcc. No ESP-IDF needed.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
gcc -std=c11 -Wall -Wextra -Werror -O2 \
    -I "$root/components/silentwind_proto/include" \
    "$root/components/silentwind_proto/src/silentwind_proto.c" \
    "$root/components/silentwind_proto/src/silentwind_delta.c" \
    "$root/test/host/test_silentwind_proto.c" \
    -lm -o "$out/test_silentwind_proto"
"$out/test_silentwind_proto"
