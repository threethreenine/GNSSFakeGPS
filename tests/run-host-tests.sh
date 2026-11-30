#!/usr/bin/env bash
# Builds and runs the host-side tests with g++/clang++ (no Windows, no WDK).
#
#   ./run-host-tests.sh                 normal run
#   SANITIZE=thread  ./run-host-tests.sh    ThreadSanitizer
#   SANITIZE=address,undefined ./run-host-tests.sh
#
# The tests compile the REAL driver sources (PositionState, PositionConverter,
# FixSession, FixHandler) against the fake WDF / GNSS headers in tests/shim.
# They do not replace a build and a test on Windows: Queue.cpp, Device.cpp
# and Driver.cpp (WDF glue) are not covered here.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
drv="$here/../driver/FakeGPSGnss"
out="$here/build"
CXX="${CXX:-g++}"

rm -rf "$out"
mkdir -p "$out"
cp "$here"/shim/* "$out"/
for f in Defaults.h FakeGpsIoctl.h PositionValidation.h PositionState.h PositionState.cpp \
         PositionConverter.h PositionConverter.cpp FixSession.h FixSession.cpp FixHandler.h FixHandler.cpp; do
    cp "$drv/$f" "$out/"
done
cp "$here"/unit/*.cpp "$here"/integration/*.cpp "$out"/

flags=(-std=c++17 -Wall -Wextra -g -pthread -I"$out")
if [[ -n "${SANITIZE:-}" ]]; then
    flags+=("-fsanitize=${SANITIZE}" -O1 -fno-omit-frame-pointer)
    # The tests leak their fake request objects on purpose.
    export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
fi

echo "== unit: position validation"
"$CXX" "${flags[@]}" -o "$out/unit_tests" "$out/test_position_validation.cpp"
"$out/unit_tests"

echo "== integration: fix session against fake WDF"
"$CXX" "${flags[@]}" -o "$out/session_tests" \
    "$out/test_fix_session.cpp" "$out/PositionState.cpp" "$out/PositionConverter.cpp" \
    "$out/FixSession.cpp" "$out/FixHandler.cpp"
"$out/session_tests"
echo "all host-side tests passed"
