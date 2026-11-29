#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Felis's tests (after python3 tools/build.py, or at least its native build):
#  1. the parameter list against tests/params.lock (projects keep parameter numbers)
#  2. the plugin through VST2 (tests/plugin_test.cpp): every program, the keyboard, sync, the filter, the
#     envelopes, the switches, programs and a project's state, 48 kHz, the cost
#  3. the SDK's host simulator at 44.1 and 48 kHz
# WAVS=dir: also writes every program's test note into dir
set -e
cd "$(dirname "$0")/.."
SDK=${SDK:-../mpc-plugin-builder-sdk}
mkdir -p build/tests
python3 tests/check_params.py
c++ -std=c++17 -O2 -I"$SDK/framework" tests/plugin_test.cpp -ldl -o build/tests/plugin_test
c++ -std=c++17 -O2 -I"$SDK/framework" tests/render.cpp -ldl -o build/tests/render     # (renders panel positions and notes to a WAV)
if [ -n "$WAVS" ]; then mkdir -p "$WAVS"; ./build/tests/plugin_test build/native/felis.so --wav-dir "$WAVS" >/dev/null || true; fi
./build/tests/plugin_test build/native/felis.so | grep -v '^PASS' || true
./build/tests/plugin_test build/native/felis.so >/dev/null
"$SDK/.sdk-tools/host_sim" build/native/felis.so test --notes 45,52 --seconds 2 --wav build/test.wav | tail -1
"$SDK/.sdk-tools/host_sim" build/native/felis.so test --notes 45,52 --sr 48000 --seconds 1 | tail -1
