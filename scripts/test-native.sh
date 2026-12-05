#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
json="${ARDUINOJSON_DIR:-.pio/libdeps/crowpanel/ArduinoJson}"
if [[ ! -f "$json/src/ArduinoJson.h" ]]; then
    json="$scratch/ArduinoJson"
    git -c advice.detachedHead=false clone --quiet --depth 1 --branch v7.4.2 \
        https://github.com/bblanchon/ArduinoJson.git "$json"
fi
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 \
    -Iinclude -isystem "$json/src" test/native_tests.cpp \
    src/SolarApi.cpp src/DayEnergy.cpp src/TimeModel.cpp src/Journal.cpp src/Simulator.cpp \
    -o "$scratch/native-tests"
"$scratch/native-tests"
