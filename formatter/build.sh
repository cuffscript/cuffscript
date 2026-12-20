#!/usr/bin/env bash
# Builds cufffmt (the source formatter) against the CuffScript engine in ../engine. Run from anywhere.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

CXX="${CXX:-g++}"
LDFLAGS=()
if [ "$(uname -s)" != Darwin ]; then
    LDFLAGS=(-s)
fi

"$CXX" -std=c++17 -Wall -Wextra -O2 -DNDEBUG -o cufffmt main.cpp ${LDFLAGS[@]+"${LDFLAGS[@]}"}

echo "Built formatter/cufffmt"
