#!/bin/sh
# Convenience wrapper: ./build.sh [preset]. Finds Qt and ctest in the usual places, then builds and runs the fast tests.
set -e
cd "$(dirname "$0")"
preset=${1:-dev}
if [ -z "$CMAKE_PREFIX_PATH" ]; then
  for q in "$HOME"/Qt/6.*/macos "$HOME"/Qt/6.*; do
    if [ -d "$q/lib/cmake/Qt6" ]; then CMAKE_PREFIX_PATH=$q; fi
  done
  export CMAKE_PREFIX_PATH
fi
ctest=ctest
command -v ctest >/dev/null || ctest=$(dirname "$(readlink -f "$(command -v cmake)")")/ctest
cmake --preset "$preset"
cmake --build --preset "$preset"
"$ctest" --preset "$preset" -L unit -j4 --output-on-failure
