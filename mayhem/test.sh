#!/usr/bin/env bash
#
# mayhem/test.sh — run the known-answer self-test build.sh produced (mayhem/selftest.cpp):
# asserted decoder values, a parsed+serialized RTSP message, SHA-256/AES/RSA known answers,
# plus mayhem/selftest_input.cpp: src/input.cpp packet validation, queueing and keyboard dispatch,
# mayhem/selftest_rtsp.cpp: src/rtsp.cpp request handling (responses + negotiated stream config),
# and mayhem/selftest_control.cpp: src/stream.cpp control-packet handlers (events raised, decryption).
# Sunshine's own gtest suite needs the full CPM dependency build, which this image does not do.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SRC:=/mayhem}"
cd "$SRC"

emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

BIN="$SRC/build/mayhem/sunshine_selftest"
BIN_INPUT="$SRC/build/mayhem/sunshine_selftest_input"
BIN_RTSP="$SRC/build/mayhem/sunshine_selftest_rtsp"
BIN_CONTROL="$SRC/build/mayhem/sunshine_selftest_control"
EXPECTED=75   # 31 in mayhem/selftest.cpp + 9 in selftest_input.cpp + 22 in selftest_rtsp.cpp + 13 in selftest_control.cpp
if [ ! -x "$BIN" ] || [ ! -x "$BIN_INPUT" ] || [ ! -x "$BIN_RTSP" ] || [ ! -x "$BIN_CONTROL" ]; then
  echo "test.sh: $BIN, $BIN_INPUT, $BIN_RTSP or $BIN_CONTROL missing — run mayhem/build.sh first" >&2
  emit_ctrf "sunshine-selftest" 0 "$EXPECTED"
  exit 1
fi

out="$("$BIN" 2>&1)"; rc=$?
out_input="$("$BIN_INPUT" 2>&1)"; rc_input=$?
out_rtsp="$("$BIN_RTSP" 2>&1)"; rc_rtsp=$?
out_control="$("$BIN_CONTROL" 2>&1)"; rc_control=$?
echo "$out"
echo "$out_input"
echo "$out_rtsp"
echo "$out_control"
all="$out"$'\n'"$out_input"$'\n'"$out_rtsp"$'\n'"$out_control"
passed=$(grep -c '^PASS ' <<<"$all" || true)
failed=$(grep -c '^FAIL ' <<<"$all" || true)
missing=$(( EXPECTED - passed - failed ))
[ "$missing" -gt 0 ] || missing=0
failed=$(( failed + missing ))
if { [ "$rc" -ne 0 ] || [ "$rc_input" -ne 0 ] || [ "$rc_rtsp" -ne 0 ] || [ "$rc_control" -ne 0 ]; } && [ "$failed" -eq 0 ]; then failed=1; fi
grep -q '^SELFTEST failures=0$' <<<"$out" || [ "$failed" -gt 0 ] || failed=1
grep -q '^SELFTEST_INPUT failures=0$' <<<"$out_input" || [ "$failed" -gt 0 ] || failed=1
grep -q '^SELFTEST_RTSP failures=0$' <<<"$out_rtsp" || [ "$failed" -gt 0 ] || failed=1
grep -q '^SELFTEST_CONTROL failures=0$' <<<"$out_control" || [ "$failed" -gt 0 ] || failed=1
emit_ctrf "sunshine-selftest" "$passed" "$failed"
