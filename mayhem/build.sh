#!/usr/bin/env bash
#
# mayhem/build.sh — build Sunshine's fuzz harnesses and the known-answer self-test.
#
# Sunshine's full CMake build pulls a large CPM dependency set (Boost, FFmpeg build-deps,
# Simple-Web-Server, libdisplaydevice, ...). The targets here only need the parsers that take
# client bytes without that graph: src/utility.h (header-only hex/decimal decoders),
# src/crypto.cpp (+ OpenSSL from apt) and moonlight-common-c's src/RtspParser.c, which Sunshine
# compiles into itself (cmake/compile_definitions/common.cmake). moonlight-common-c is pinned to
# the commit in package-lock.cmake and cached by the Dockerfile under /opt/toolchains/deps.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${SRC:=/mayhem}"
: "${MLC_SRC:=/opt/toolchains/deps/moonlight-common-c-b4ee1ce/src}"
: "${BOOST_ROOT:=/opt/toolchains/deps/boost-1.92.0}"
: "${LVH_INC:=/opt/toolchains/deps/libvirtualhid-dd8153d/src/src/include}"
: "${SWS_SRC:=/opt/toolchains/deps/simple-web-server-546895a/src}"
: "${LDD_INC:=/opt/toolchains/deps/libdisplaydevice-v2026.1008.124543/src/src/common/include}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX LIB_FUZZING_ENGINE MAYHEM_JOBS

cd "$SRC"
[ -f "$MLC_SRC/src/RtspParser.c" ] || { echo "moonlight-common-c not found at $MLC_SRC" >&2; exit 1; }
[ -f "$BOOST_ROOT/lib/libboost_log.a" ] || { echo "Boost not found at $BOOST_ROOT" >&2; exit 1; }
[ -f "$LVH_INC/libvirtualhid/libvirtualhid.hpp" ] || { echo "libvirtualhid not found at $LVH_INC" >&2; exit 1; }
[ -f "$SWS_SRC/server_https.hpp" ] || { echo "Simple-Web-Server not found at $SWS_SRC" >&2; exit 1; }
[ -f "$LDD_INC/display_device/types.h" ] || { echo "libdisplaydevice not found at $LDD_INC" >&2; exit 1; }
[ -f "$MLC_SRC/enet/include/enet/enet.h" ] || { echo "enet not found at $MLC_SRC/enet" >&2; exit 1; }

OUT="$SRC/build/mayhem"          # gitignored by upstream's `build/`
mkdir -p "$OUT/fuzz" "$OUT/test" "$OUT/inc"
# Sunshine includes <moonlight-common-c/src/...>; CPM would place the checkout under that name.
ln -sfn "$MLC_SRC" "$OUT/inc/moonlight-common-c"
ln -sfn "$SWS_SRC" "$OUT/inc/Simple-Web-Server"

CXXSTD="-std=c++23"
INC=(-I"$SRC" -I"$SRC/src" -I"$MLC_SRC/src")

# --- 1) sanitized + instrumented objects (project code is instrumented, not only harnesses) ---
FFLAGS="$SANITIZER_FLAGS $DEBUG_FLAGS -O1 -fsanitize=fuzzer-no-link"
# shellcheck disable=SC2086
$CC  $FFLAGS "${INC[@]}" -c "$MLC_SRC/src/RtspParser.c" -o "$OUT/fuzz/RtspParser.o"
# shellcheck disable=SC2086
$CXX $FFLAGS $CXXSTD "${INC[@]}" -c "$SRC/src/crypto.cpp" -o "$OUT/fuzz/crypto.o"
# shellcheck disable=SC2086
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$OUT/fuzz/lsan_off.o"
# shellcheck disable=SC2086
$CC  $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$OUT/fuzz/standalone_main.o"

HARNESS_FLAGS=()
build_target() {
  local name="$1"; shift
  local src="$SRC/mayhem/fuzz_${name}.cpp"
  # shellcheck disable=SC2086
  $CXX $FFLAGS $CXXSTD "${INC[@]}" "${HARNESS_FLAGS[@]}" -c "$src" -o "$OUT/fuzz/fuzz_${name}.o"
  # shellcheck disable=SC2086
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$OUT/fuzz/fuzz_${name}.o" "$@" \
    "$OUT/fuzz/lsan_off.o" -o "$SRC/fuzz_${name}.tmp" && mv -f "$SRC/fuzz_${name}.tmp" "$SRC/fuzz_${name}"
  # shellcheck disable=SC2086
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS "$OUT/fuzz/standalone_main.o" "$OUT/fuzz/fuzz_${name}.o" "$@" \
    "$OUT/fuzz/lsan_off.o" -o "$SRC/fuzz_${name}-standalone.tmp" && mv -f "$SRC/fuzz_${name}-standalone.tmp" "$SRC/fuzz_${name}-standalone"
}

build_target utility_from_hex
build_target rtsp_parser "$OUT/fuzz/RtspParser.o"
build_target crypto_pairing "$OUT/fuzz/crypto.o" -lssl -lcrypto

# --- ENet input packets: the real src/input.cpp (+ src/globals.cpp) on Boost 1.92 (Sunshine's
# package-lock.cmake pin, built from source by the Dockerfile) and a dummy platf:: input backend.
# SUNSHINE_TESTS exposes upstream's input::testing hooks (run the queue worker synchronously).
IDEFS=(-DSUNSHINE_TESTS -DSUNSHINE_PLATFORM=\"linux\")
IINC=("${INC[@]}" -I"$OUT/inc" -I"$SRC/third-party" -I"$LVH_INC" -I"$MLC_SRC/enet/include" -isystem "$BOOST_ROOT/include")
BOOST_LIBS=(-L"$BOOST_ROOT/lib" -lboost_log -lboost_thread -lboost_filesystem -lboost_atomic -lboost_chrono -lpthread)
for s in src/input.cpp src/globals.cpp mayhem/input_fuzz_platform.cpp; do
  o="$(basename "$s" .cpp)"
  # shellcheck disable=SC2086
  $CXX $FFLAGS $CXXSTD "${IDEFS[@]}" "${IINC[@]}" -c "$SRC/$s" -o "$OUT/fuzz/$o.o"
  # shellcheck disable=SC2086
  $CXX -O1 $COVERAGE_FLAGS $CXXSTD "${IDEFS[@]}" "${IINC[@]}" -c "$SRC/$s" -o "$OUT/test/$o.o"
done
INPUT_OBJS=("$OUT/fuzz/input.o" "$OUT/fuzz/globals.o" "$OUT/fuzz/input_fuzz_platform.o")
HARNESS_FLAGS=("${IDEFS[@]}" "${IINC[@]}")
build_target input_packet "${INPUT_OBJS[@]}" "${BOOST_LIBS[@]}"
HARNESS_FLAGS=()

# --- RTSP server + cmd_* handlers: src/rtsp.cpp is compiled unmodified INTO the harness TU
# (mayhem/rtsp_cmd_driver.h #includes it: socket_t, rtsp_server_t and the handlers have no header),
# with the real src/network.cpp, src/crypto.cpp, moonlight-common-c's RtspParser.c, enet (network.cpp
# links it) and the input objects above (terminate_sessions() -> input::terminate_gamepads()).
# mayhem/rtsp_fuzz_env.cpp supplies config/video/audio/stream values owned by TUs outside this graph.
ENET_C=(callbacks compress host list packet peer protocol unix)
# What enet's CMakeLists.txt detects on Linux.
ENET_DEFS=(-DHAS_FCNTL=1 -DHAS_IOCTL=1 -DHAS_POLL=1 -DHAS_GETADDRINFO=1 -DHAS_GETNAMEINFO=1 -DHAS_GETHOSTBYNAME_R=1 -DHAS_GETHOSTBYADDR_R=1 -DHAS_INET_PTON=1 -DHAS_INET_NTOP=1 -DHAS_MSGHDR_FLAGS=1 -DHAS_SOCKLEN_T=1)
for c in "${ENET_C[@]}"; do
  # Dependency: uninstrumented, like apt libraries (SPEC 6.2 item 19).
  # shellcheck disable=SC2086
  $CC -O1 $DEBUG_FLAGS "${ENET_DEFS[@]}" -I"$MLC_SRC/enet/include" -c "$MLC_SRC/enet/$c.c" -o "$OUT/fuzz/enet_$c.o"
done
ENET_OBJS=("${ENET_C[@]/#/$OUT/fuzz/enet_}"); ENET_OBJS=("${ENET_OBJS[@]/%/.o}")
for s in src/network.cpp mayhem/rtsp_fuzz_env.cpp; do
  o="$(basename "$s" .cpp)"
  # shellcheck disable=SC2086
  $CXX $FFLAGS $CXXSTD "${IDEFS[@]}" "${IINC[@]}" -c "$SRC/$s" -o "$OUT/fuzz/$o.o"
  # shellcheck disable=SC2086
  $CXX -O1 $COVERAGE_FLAGS $CXXSTD "${IDEFS[@]}" "${IINC[@]}" -c "$SRC/$s" -o "$OUT/test/$o.o"
done
RTSP_OBJS=("$OUT/fuzz/network.o" "$OUT/fuzz/rtsp_fuzz_env.o" "$OUT/fuzz/crypto.o" "$OUT/fuzz/RtspParser.o" "${INPUT_OBJS[@]}" "${ENET_OBJS[@]}")
HARNESS_FLAGS=("${IDEFS[@]}" "${IINC[@]}")
build_target rtsp_cmd "${RTSP_OBJS[@]}" "${BOOST_LIBS[@]}" -lssl -lcrypto
HARNESS_FLAGS=()

# --- Control-stream packets: src/stream.cpp is compiled unmodified INTO the harness TU
# (mayhem/control_driver.h #includes it: control_server_t, parse_control_packet() and the handler
# lambdas of stream::controlBroadcastThread() have no header), with nanors (Reed-Solomon, which
# Sunshine compiles from moonlight-common-c: cmake/compile_definitions/common.cmake), the input and
# network objects above and src/stat_trackers.cpp. mayhem/control_fuzz_env.cpp supplies the TUs
# outside the control path (config defaults, A/V capture and send, process, display revert).
NANORS_C=(nanors/rs.c nanors/deps/obl/oblas_common.c nanors/deps/obl/oblas_lite.c)
NANORS_OBJS=()
for c in "${NANORS_C[@]}"; do
  o="$OUT/fuzz/nanors_$(basename "$c" .c).o"
  # Dependency: uninstrumented, like apt libraries (SPEC 6.2 item 19).
  # shellcheck disable=SC2086
  $CC -O1 $DEBUG_FLAGS -I"$MLC_SRC/nanors" -I"$MLC_SRC/nanors/deps/obl" -c "$MLC_SRC/$c" -o "$o"
  NANORS_OBJS+=("$o")
done
CINC=("${IINC[@]}" -I"$LDD_INC" -I"$MLC_SRC/nanors" -I"$MLC_SRC/nanors/deps/obl")
for s in src/stat_trackers.cpp mayhem/control_fuzz_env.cpp; do
  o="$(basename "$s" .cpp)"
  # shellcheck disable=SC2086
  $CXX $FFLAGS $CXXSTD "${IDEFS[@]}" "${CINC[@]}" -c "$SRC/$s" -o "$OUT/fuzz/$o.o"
  # shellcheck disable=SC2086
  $CXX -O1 $COVERAGE_FLAGS $CXXSTD "${IDEFS[@]}" "${CINC[@]}" -c "$SRC/$s" -o "$OUT/test/$o.o"
done
CONTROL_OBJS=("$OUT/fuzz/stat_trackers.o" "$OUT/fuzz/control_fuzz_env.o" "$OUT/fuzz/network.o" "$OUT/fuzz/crypto.o" "${INPUT_OBJS[@]}" "${ENET_OBJS[@]}" "${NANORS_OBJS[@]}")
HARNESS_FLAGS=("${IDEFS[@]}" "${CINC[@]}")
build_target control_packet "${CONTROL_OBJS[@]}" "${BOOST_LIBS[@]}" -lssl -lcrypto
HARNESS_FLAGS=()

# --- 2) known-answer self-test, NORMAL flags (no sanitizers), for mayhem/test.sh ---
# shellcheck disable=SC2086
$CC  -O1 $COVERAGE_FLAGS "${INC[@]}" -c "$MLC_SRC/src/RtspParser.c" -o "$OUT/test/RtspParser.o"
# shellcheck disable=SC2086
$CXX -O1 $COVERAGE_FLAGS $CXXSTD "${INC[@]}" -c "$SRC/src/crypto.cpp" -o "$OUT/test/crypto.o"
# shellcheck disable=SC2086
$CXX -O1 $COVERAGE_FLAGS $CXXSTD "${INC[@]}" "$SRC/mayhem/selftest.cpp" "$OUT/test/RtspParser.o" "$OUT/test/crypto.o" \
  -lssl -lcrypto -o "$OUT/sunshine_selftest"
# shellcheck disable=SC2086
$CXX -O1 $COVERAGE_FLAGS $CXXSTD "${IDEFS[@]}" "${IINC[@]}" "$SRC/mayhem/selftest_input.cpp" \
  "$OUT/test/input.o" "$OUT/test/globals.o" "$OUT/test/input_fuzz_platform.o" "${BOOST_LIBS[@]}" \
  -o "$OUT/sunshine_selftest_input"
# shellcheck disable=SC2086
$CXX -O1 $COVERAGE_FLAGS $CXXSTD "${IDEFS[@]}" "${IINC[@]}" "$SRC/mayhem/selftest_rtsp.cpp" \
  "$OUT/test/network.o" "$OUT/test/rtsp_fuzz_env.o" "$OUT/test/crypto.o" "$OUT/test/RtspParser.o" \
  "$OUT/test/input.o" "$OUT/test/globals.o" "$OUT/test/input_fuzz_platform.o" "${ENET_OBJS[@]}" \
  "${BOOST_LIBS[@]}" -lssl -lcrypto -o "$OUT/sunshine_selftest_rtsp"
# shellcheck disable=SC2086
$CXX -O1 $COVERAGE_FLAGS $CXXSTD "${IDEFS[@]}" "${CINC[@]}" "$SRC/mayhem/selftest_control.cpp" \
  "$OUT/test/stat_trackers.o" "$OUT/test/control_fuzz_env.o" "$OUT/test/network.o" "$OUT/test/crypto.o" \
  "$OUT/test/input.o" "$OUT/test/globals.o" "$OUT/test/input_fuzz_platform.o" "${ENET_OBJS[@]}" \
  "${NANORS_OBJS[@]}" "${BOOST_LIBS[@]}" -lssl -lcrypto -o "$OUT/sunshine_selftest_control"

echo "build.sh: done"
