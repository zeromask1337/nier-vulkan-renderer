#!/usr/bin/env bash
# Rebuild only the gameplay layer. No network or proprietary inputs required.
set -euo pipefail
cd "$(dirname "$0")/shading"
out=${1:-build}
mkdir -p "$out"
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Wpedantic -fPIC -shared -pthread -Wl,-z,defs \
    -Wl,-z,relro,-z,now src/layer.cpp -o "$out/nier.so" -l:libcrypto.so.3
cp nier.json "$out/nier.json"
