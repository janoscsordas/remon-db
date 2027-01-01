# Where releases are built. Debian 12 sets the oldest system they run on (glibc 2.36).
FROM debian:12
RUN apt-get update && apt-get install -y --no-install-recommends \
    clang-19 lld-19 llvm-19 libc6-dev pkg-config git ca-certificates file \
    libsqlite3-dev libpq-dev libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev \
    libxcb1-dev libxcb-randr0-dev libharfbuzz-dev libfontconfig-dev libfreetype-dev \
 && ln -s clang-19 /usr/bin/clang && ln -s ld.lld-19 /usr/bin/ld.lld
