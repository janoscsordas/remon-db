#!/bin/sh
# Builds the release: packaging/build.sh  ->  build/remon-VERSION-linux-x86_64.tar.gz
# Needs Docker, Blood in ~/.blood (or BLOOD_HOME) and wgpu-native in ~/.local/wgpu-native (or WGPU).
set -eu
cd "$(dirname "$0")/.."
blood=$(readlink -f "${BLOOD_HOME:-$HOME/.blood}")
wgpu=$(readlink -f "${WGPU:-$HOME/.local/wgpu-native}")
version=$(sed -n 's/^ *version: "\(.*\)"/\1/p' package.blood)
name="remon-$version-linux-x86_64"
mkdir -p build
docker build -q -t remon-build packaging > /dev/null
# Only the static wgpu is offered, so remon carries it inside.
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp/home \
    -v "$PWD:/src:ro" -v "$PWD/build:/out" -v "$blood:/blood:ro" \
    -v "$wgpu/include/webgpu:/usr/local/include/webgpu:ro" \
    -v "$wgpu/lib/libwgpu_native.a:/usr/local/lib/libwgpu_native.a:ro" \
    remon-build sh /src/packaging/in-container.sh "$name"
echo "build/$name.tar.gz"
