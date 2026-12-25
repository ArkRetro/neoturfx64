#!/bin/sh
# One-time setup of an Ubuntu 24.04 machine (WSL2 or native) for build.sh,
# the same steps as tools/docker/Dockerfile (docs/BUILD.md). Run as root:
#   sudo tools/setup_wsl.sh
# Installs: the build packages, MAME 0.264 (Ubuntu 24.04's package), the
# libdragon toolchain pinned by the port in /opt/libdragon (about an hour)
# and MAME 0.264's 68000 sources in /opt/mame0264.
set -eu
cd "$(dirname "$0")"
TOOLS=$PWD
. /etc/os-release
[ "$VERSION_ID" = 24.04 ] || echo "warning: tested on Ubuntu 24.04, this is $PRETTY_NAME" >&2
export DEBIAN_FRONTEND=noninteractive N64_INST=${N64_INST:-/opt/libdragon}
apt-get update
apt-get install -y --no-install-recommends bzip2 ca-certificates file g++ gcc git libmpc-dev \
    libmpfr-dev libgmp-dev make patch texinfo wget zlib1g-dev python3 mame xz-utils
if [ ! -x "$N64_INST/bin/mips64-elf-gcc" ]; then
    rm -rf /opt/src/libdragon
    git clone https://github.com/DragonMinded/libdragon.git /opt/src/libdragon
    cd /opt/src/libdragon
    git checkout e356bf3f56f7afbf7e5246329562f145965cfdfc
    git -c user.name=kof98x64 -c user.email=build@localhost am "$TOOLS"/libdragon/*.patch
    ./tools/build-toolchain.sh
    ./build.sh
fi
MAME_SRC=${MAME_SRC:-/opt/mame0264}
if [ ! -f "$MAME_SRC/src/devices/cpu/m68000/m68000-sdf.cpp" ]; then
    mkdir -p "$MAME_SRC"
    wget -qO- https://github.com/mamedev/mame/archive/refs/tags/mame0264.tar.gz |
        tar -xz -C "$MAME_SRC" --strip-components=1 mame-mame0264/src/devices/cpu/m68000
fi
echo "ready: N64_INST=$N64_INST MAME_SRC=$MAME_SRC KOF_MAME=/usr/games/mame"
echo "then: N64_INST=$N64_INST MAME_SRC=$MAME_SRC ./build.sh kof98.zip neogeo.zip"
