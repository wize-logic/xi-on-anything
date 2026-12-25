# The cross-compiler for Anbernic's 64-bit Linux handhelds
# (tools/build_anbernic.py builds and runs this image itself).
#
# zig compiles for ARM64 on an x86_64 or ARM64 PC. The packages are the
# headers of the video, audio and input systems SDL3 opens at run time, so
# the game needs none of them to start.
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates curl xz-utils clang make cmake ninja-build pkg-config \
    binutils-aarch64-linux-gnu \
    python3 python3-pip git \
    libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev \
    libegl-dev libgles-dev libgbm-dev \
    libdrm-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev \
    libdbus-1-dev \
 && rm -rf /var/lib/apt/lists/*
RUN pip3 install --break-system-packages capstone pefile
ARG ZIG=0.14.1
RUN curl -fsSL https://ziglang.org/download/$ZIG/zig-$(uname -m)-linux-$ZIG.tar.xz \
    | tar xJ -C /opt \
 && ln -s /opt/zig-$(uname -m)-linux-$ZIG/zig /usr/local/bin/zig
