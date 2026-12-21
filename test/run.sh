#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
mkdir -p .cache
for test in phy lighting interview; do
    "${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra "test/$test.cpp" -o ".cache/test-$test"
    ".cache/test-$test"
done
