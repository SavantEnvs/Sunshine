# syntax=docker/dockerfile:1.7
#
# Commit-image Dockerfile (SMALL form, PREFERRED) — builds ON TOP of the org C/C++ base
# image (ghcr.io/savantenvs/base). The base already provides debian + clang/llvm +
# libFuzzer/afl++ + the identities + the build-contract ENV, so this only adds the
# per-commit build (built on top of the prebuilt base, rather than building the toolchain in-image).
#
# Build (from the repo root):
#   DOCKER_BUILDKIT=1 docker build -f mayhem/Dockerfile \
#       --build-arg COMMIT=$(git rev-parse HEAD) \
#       [--build-arg SOURCE_DATE_EPOCH=$(date +%s)] \
#       -t mytag .

# The org base, pinned to a fixed DATE-tagged base (YYYYMMDD; shared by all integrations
# minted against it). Use the current dated tag; pin by digest in production: ...base@sha256:<digest>.
FROM ghcr.io/savantenvs/base:20261023

ARG COMMIT
ARG REPO_URL
# SOURCE_DATE_EPOCH stays an ARG (available to build.sh); do NOT bake it as an ENV — an
# empty value breaks clang ("must be a non-negative decimal integer") both here and for
# any in-image rebuild. build.sh unsets it when empty.
ARG SOURCE_DATE_EPOCH

# Sanitizer override: the base exports SANITIZER_FLAGS (ASan+UBSan, halting) as the default.
# To change it for a build (e.g. ASan-only, or add MSan): --build-arg SANITIZER_FLAGS="...".
# Declare it WITHOUT a default (no '='): an undefaulted ARG lets the base ENV flow through to
# build.sh when not passed, and an explicit --build-arg overrides it. (An empty default — `=` —
# would instead shadow the base ENV and silently wipe the sanitizers.)
ARG SANITIZER_FLAGS
# Coverage (optional, off by default): instrument the TEST build to measure how much of the project
# the suite exercises — --build-arg COVERAGE_FLAGS="-fprofile-instr-generate -fcoverage-mapping".
# Empty by default (no effect on the normal oracle build); build.sh appends it to the test build only.
ARG COVERAGE_FLAGS=
# Build parallelism (optional). build.sh falls back to nproc when unset: --build-arg MAYHEM_JOBS=8
ARG MAYHEM_JOBS=

# If mayhem/build.sh needs EXTRA apt packages, install them as root before the build
# (re-pin to SOURCE_DATE_EPOCH first for reproducibility — repro-sources-list.sh ships
# in the base):
#   USER root
#   RUN [ -n "$SOURCE_DATE_EPOCH" ] && repro-sources-list.sh || true ; \
#       apt-get update && apt-get install -yq --no-install-recommends <pkgs> \
#    && rm -rf /var/lib/apt/lists/*
#   USER mayhem

# Anything the upstream build would download, or a library apt lacks or ships at the wrong version, is
# built once from pinned source into a static prefix under /opt/toolchains/deps/<name>-<version>/
# (root-owned, world-readable, no .so); build.sh just points at it, e.g. via PKG_CONFIG_PATH
# (SPEC §6.2 item 19). The source stays in $d/src and the build runs out of tree with -gdwarf-3, so
# backtraces show /opt/toolchains/deps/... paths and the harness binary stays DWARF <= 3. Example:
#   USER root
#   ARG JANSSON_VER=2.14.1
#   ARG JANSSON_SHA256=<sha256 of the tarball>
#   RUN d=/opt/toolchains/deps/jansson-${JANSSON_VER} && mkdir -p "$d/src" /tmp/dep-build \
#    && curl -fsSL -o /tmp/dep.tgz \
#         https://github.com/akheron/jansson/releases/download/v${JANSSON_VER}/jansson-${JANSSON_VER}.tar.gz \
#    && echo "${JANSSON_SHA256}  /tmp/dep.tgz" | sha256sum -c - \
#    && tar -xzf /tmp/dep.tgz --strip-components=1 -C "$d/src" && cd /tmp/dep-build \
#    && "$d/src/configure" --prefix="$d" --disable-shared --enable-static CFLAGS="-O2 -g -gdwarf-3" \
#    && make -j"$(nproc)" install \
#    && cd / && rm -rf /tmp/dep-build /tmp/dep.tgz && chmod -R a+rX "$d"
#   USER mayhem

# OpenSSL for src/crypto.cpp (Sunshine links the system OpenSSL on Linux). libavutil-dev only for
# the <libavutil/pixfmt.h> enum that src/platform/common.h -> video_colorspace.h includes (nothing
# from FFmpeg is linked into the input target). libavcodec-dev/libswscale-dev (headers of
# src/video.h) and nlohmann-json3-dev (src/nvhttp.h; the system package Sunshine's
# cmake/dependencies/nlohmann_json.cmake prefers) are only needed to COMPILE src/rtsp.cpp and
# src/stream.cpp; nothing from them is linked.
USER root
RUN [ -n "$SOURCE_DATE_EPOCH" ] && repro-sources-list.sh || true ; \
    apt-get update && apt-get install -yq --no-install-recommends libssl-dev libavutil-dev libavcodec-dev \
      libswscale-dev nlohmann-json3-dev ca-certificates curl xz-utils \
 && rm -rf /var/lib/apt/lists/*

# moonlight-common-c: Sunshine's CPM fetches it at configure time (package-lock.cmake,
# MOONLIGHT_COMMON_C_COMMIT) and compiles its src/RtspParser.c into Sunshine. Cache the source at
# that pinned commit so build.sh compiles the RTSP parser offline (SPEC §6.2 item 19).
ARG MLC_COMMIT=b4ee1cea3d19e13c0b37c26585e6b1ee174effcb
ARG MLC_SHA256=93103b6a7453b0e1ee1af1baf09ff59d34859b62f96469bdebf12e6d3c84b285
# Its enet and nanors submodules (package-lock.cmake: GIT_SUBMODULES enet nanors), at the commits
# moonlight-common-c b4ee1ce pins: <enet/enet.h> is included by Limelight-internal.h (src/rtsp.cpp).
ARG ENET_COMMIT=98dbb897ac4a7208038e0782cddedf89dcf0723a
ARG ENET_SHA256=3ae998c53eeaf5a4ff50076174764afa493f3517eb6aab7b1f2f0e29d8c58477
ARG NANORS_COMMIT=a9b1636f9c98dbfdd0daeaf6982ccd24d1c30f29
ARG NANORS_SHA256=cb12a4598d5a99f6bcc4633b684fdac7a87c7d627a81d986080840c63fd2db0f
RUN d=/opt/toolchains/deps/moonlight-common-c-b4ee1ce && mkdir -p "$d/src" \
 && curl -fsSL -o /tmp/mlc.tgz https://codeload.github.com/moonlight-stream/moonlight-common-c/tar.gz/${MLC_COMMIT} \
 && echo "${MLC_SHA256}  /tmp/mlc.tgz" | sha256sum -c - \
 && tar -xzf /tmp/mlc.tgz --strip-components=1 -C "$d/src" && rm -f /tmp/mlc.tgz \
 && curl -fsSL -o /tmp/enet.tgz https://codeload.github.com/cgutman/enet/tar.gz/${ENET_COMMIT} \
 && echo "${ENET_SHA256}  /tmp/enet.tgz" | sha256sum -c - \
 && tar -xzf /tmp/enet.tgz --strip-components=1 -C "$d/src/enet" && rm -f /tmp/enet.tgz \
 && curl -fsSL -o /tmp/nanors.tgz https://codeload.github.com/sleepybishop/nanors/tar.gz/${NANORS_COMMIT} \
 && echo "${NANORS_SHA256}  /tmp/nanors.tgz" | sha256sum -c - \
 && tar -xzf /tmp/nanors.tgz --strip-components=1 -C "$d/src/nanors" && rm -f /tmp/nanors.tgz \
 && chmod -R a+rX,go-w "$d"

# Boost: cmake/dependencies/Boost_Sunshine.cmake requires >= 1.89 and Debian 13 ships 1.83, so CPM
# would download package-lock.cmake's pin (BOOST_TAG boost-1.92.0, same URL + sha256). Build that
# tarball once, static, uninstrumented, -gdwarf-3, limited to the components Sunshine asks CPM for.
ARG BOOST_VER=1.92.0
ARG BOOST_SHA256=9bed76128d4e46755dbe818487788c6fceb6f72b378f4daa49b7e1e600d9088d
RUN d=/opt/toolchains/deps/boost-${BOOST_VER} && mkdir -p "$d/src" /tmp/boost-build \
 && curl -fsSL -o /tmp/boost.tar.xz https://github.com/boostorg/boost/releases/download/boost-${BOOST_VER}/boost-${BOOST_VER}-cmake.tar.xz \
 && echo "${BOOST_SHA256}  /tmp/boost.tar.xz" | sha256sum -c - \
 && tar -xJf /tmp/boost.tar.xz --strip-components=1 -C "$d/src" && rm -f /tmp/boost.tar.xz \
 && cmake -S "$d/src" -B /tmp/boost-build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-O2 -g -gdwarf-3" \
      -DCMAKE_C_FLAGS="-O2 -g -gdwarf-3" -DCMAKE_CXX_STANDARD=20 -DBUILD_SHARED_LIBS=OFF \
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBOOST_LOCALE_ENABLE_ICU=OFF -DCMAKE_INSTALL_PREFIX="$d" \
      -DBOOST_INCLUDE_LIBRARIES="filesystem;log;program_options;locale;asio;crc;format;process;property_tree;endian;algorithm" \
 && cmake --build /tmp/boost-build -j"$(nproc)" --target install \
 && rm -rf /tmp/boost-build && chmod -R a+rX,go-w "$d"

# libvirtualhid: src/platform/virtualhid_input.h (included by src/input.cpp) needs its headers.
# Pinned to package-lock.cmake's LIBVIRTUALHID_COMMIT; headers only (the platform backend is a
# dummy in mayhem/input_fuzz_platform.cpp).
ARG LVH_COMMIT=dd8153df338c6fb399ea4a048fa97b4c536f12a0
ARG LVH_SHA256=ac92e8929bb696bf055beae36223be887e7c9ff0e577753b5aa5a0d368868ffd
RUN d=/opt/toolchains/deps/libvirtualhid-dd8153d && mkdir -p "$d/src" \
 && curl -fsSL -o /tmp/lvh.tgz https://codeload.github.com/LizardByte/libvirtualhid/tar.gz/${LVH_COMMIT} \
 && echo "${LVH_SHA256}  /tmp/lvh.tgz" | sha256sum -c - \
 && tar -xzf /tmp/lvh.tgz --strip-components=1 -C "$d/src" && rm -f /tmp/lvh.tgz \
 && chmod -R a+rX,go-w "$d"

# Simple-Web-Server (header-only): src/nvhttp.h, included by src/rtsp.cpp, includes
# <Simple-Web-Server/server_https.hpp>. Pinned to package-lock.cmake's SIMPLE_WEB_SERVER_COMMIT.
ARG SWS_COMMIT=546895a93a29062bb178367b46c7afb72da9881e
ARG SWS_SHA256=de46eeceb87f6d8ff30a494ed9d3b915844a179b32067f8347ee854a07fd3c8c
RUN d=/opt/toolchains/deps/simple-web-server-546895a && mkdir -p "$d/src" \
 && curl -fsSL -o /tmp/sws.tgz https://codeload.github.com/LizardByte-infrastructure/Simple-Web-Server/tar.gz/${SWS_COMMIT} \
 && echo "${SWS_SHA256}  /tmp/sws.tgz" | sha256sum -c - \
 && tar -xzf /tmp/sws.tgz --strip-components=1 -C "$d/src" && rm -f /tmp/sws.tgz \
 && chmod -R a+rX,go-w "$d"

# libdisplaydevice (headers only): src/display_device.h, included by src/stream.cpp, includes
# <display_device/display_power_interface.h> and <display_device/types.h>. Pinned to
# package-lock.cmake's LIBDISPLAYDEVICE_TAG; nothing from it is linked (the control path never
# reconfigures a display).
ARG LDD_TAG=v2026.1008.124543
ARG LDD_SHA256=48dd9de1cbe8f661596923fee91d116e7a2c47ead0a00bf578bff5053465b590
RUN d=/opt/toolchains/deps/libdisplaydevice-${LDD_TAG} && mkdir -p "$d/src" \
 && curl -fsSL -o /tmp/ldd.tgz https://codeload.github.com/LizardByte/libdisplaydevice/tar.gz/refs/tags/${LDD_TAG} \
 && echo "${LDD_SHA256}  /tmp/ldd.tgz" | sha256sum -c - \
 && tar -xzf /tmp/ldd.tgz --strip-components=1 -C "$d/src" && rm -f /tmp/ldd.tgz \
 && chmod -R a+rX,go-w "$d"
USER mayhem

# Source enters from the build CONTEXT (the CI checkout): the FULL repo (incl. .git
# history) is copied to /mayhem as `mayhem`; build.sh builds in place.
USER mayhem
WORKDIR /mayhem
COPY --chown=2000:2000 . /mayhem

# Anything a Dockerfile step materializes into the tree (downloaded fixtures, generated headers,
# vendored deps) MUST be committed or (re)created by build.sh: rlenv's patch grader runs
# `git clean -ffdX` before every graded build, so a gitignored, untracked file is gone by then and
# every honest patch scores zero (SPEC §6.2 item 16; verify-repo.sh checks it).
#
# OPTIONAL compile-cache pre-fill (SPEC §6.2 item 18). Bases minted with /opt/mayhem/ccache/prefill
# run the build under rlenv's pinned ccache, so the patch grader's first (otherwise cold) rebuild is
# warm — this is what keeps large C/C++ targets inside the build time limit. Older bases fall back to
# the plain build; a missing or stale pre-fill only costs a cold cache. Never enable ccache in
# build.sh or via ENV/PATH, and keep the compiler resolving by name (CC=clang) or nothing is cached.
RUN if [ -x /opt/mayhem/ccache/prefill ]; then /opt/mayhem/ccache/prefill bash mayhem/build.sh; \
    else bash mayhem/build.sh; fi

# Run the project's functional tests at build time IF the repo ships them (mayhem/test.sh is
# optional — omit it only when the repo has no tests meaningful for RL). A failing suite fails the
# image build, so the commit image is guaranteed to build AND pass its own tests.
RUN if [ -f mayhem/test.sh ]; then bash mayhem/test.sh; else echo "no mayhem/test.sh — repo ships no functional tests"; fi

LABEL org.opencontainers.image.source="${REPO_URL}" \
      org.opencontainers.image.revision="${COMMIT}" \
      rlenv.tier="commit" \
      rlenv.source_date_epoch="${SOURCE_DATE_EPOCH}" \
      rlenv.user="mayhem"

USER mayhem
WORKDIR /mayhem
