#!/bin/sh
# Fetch only the pinned radio sources and the matching ESP-IDF 5.3.2 RF library.
set -eu
cd "$(dirname "$0")"
mkdir -p .cache
ref=894ad5ba5fbcc533729b2a003d1a88e1adf56fc5
if [ ! -d .cache/NoModem/.git ]; then
    git init -q .cache/NoModem
    git -C .cache/NoModem fetch --depth 1 https://github.com/jonathanmuller/NoModem.git "$ref"
    git -C .cache/NoModem checkout --detach FETCH_HEAD
fi
test "$(git -C .cache/NoModem rev-parse HEAD)" = "$ref"
git -C .cache/NoModem diff --exit-code HEAD -- components/esp_sdr components/sdr_os third_party/esp-sdr
if [ ! -f .cache/librftest.a ]; then
    curl --fail --location --output .cache/librftest.a 'https://raw.githubusercontent.com/espressif/esp-phy-lib/1f551c5367daa87a29e0c4f724d6cf809a1841ad/esp32s3/librftest.a'
fi
echo 'c54d142239363adef6d7675b2ce7f7592696ed69c92f89e1628d119bfc0becad  .cache/librftest.a' | shasum -a 256 -c -
