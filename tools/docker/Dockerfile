# Build environment of KOF98X64 (docs/BUILD.md): Ubuntu 24.04, as the
# development machine, with
#   - the libdragon toolchain pinned by the port: libdragon trunk e356bf3f5
#     plus the two rspq fixes in tools/libdragon/*.patch (GCC 16.2, N64_INST
#     /opt/libdragon);
#   - MAME 0.264 (Ubuntu 24.04's package is 0.264), for the captures;
#   - src/devices/cpu/m68000 of MAME 0.264's source tag (MAME_SRC), where the
#     68000 interrupt sampling points are read from.
# Context: the repository's tools/ directory (build.bat does this):
#   docker build -t kof98x64-build -f tools/docker/Dockerfile tools
# No ROM data goes into the image: the zips are mounted when it runs.
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive N64_INST=/opt/libdragon MAME_SRC=/opt/mame0264 KOF_MAME=/usr/games/mame
RUN apt-get update && apt-get install -y --no-install-recommends \
        bzip2 ca-certificates file g++ gcc git libmpc-dev libmpfr-dev libgmp-dev \
        make patch texinfo wget zlib1g-dev python3 mame xz-utils \
    && rm -rf /var/lib/apt/lists/*
COPY libdragon/ /tmp/libdragon-patches/
RUN git clone https://github.com/DragonMinded/libdragon.git /opt/src/libdragon \
    && cd /opt/src/libdragon \
    && git checkout e356bf3f56f7afbf7e5246329562f145965cfdfc \
    && git -c user.name=kof98x64 -c user.email=build@localhost am /tmp/libdragon-patches/*.patch \
    && ./tools/build-toolchain.sh \
    && ./build.sh \
    && rm -rf /opt/src/libdragon/build "$N64_INST/share/locale"
RUN mkdir -p "$MAME_SRC" \
    && wget -qO- https://github.com/mamedev/mame/archive/refs/tags/mame0264.tar.gz \
       | tar -xz -C "$MAME_SRC" --strip-components=1 mame-mame0264/src/devices/cpu/m68000
ENV PATH="$N64_INST/bin:$PATH"
WORKDIR /src
