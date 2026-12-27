#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cmake -S "$root" -B "$tmp/lib" -G Ninja -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build "$tmp/lib" --parallel 3
ctest --test-dir "$tmp/lib" --output-on-failure --no-tests=error
cmake --install "$tmp/lib" --prefix "$tmp/original"
mv "$tmp/original" "$tmp/relocated"
for std in 17 20 23; do
  cmake -S "$root/tests/consumer" -B "$tmp/$std" -G Ninja \
    -DCMAKE_CXX_STANDARD="$std" -DCMAKE_CXX_STANDARD_REQUIRED=ON \
    -DCMAKE_CXX_EXTENSIONS=OFF -DCMAKE_PREFIX_PATH="$tmp/relocated" \
    -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF
  cmake --build "$tmp/$std"
  ctest --test-dir "$tmp/$std" --output-on-failure --no-tests=error
done
