#!/bin/sh
# tests/run_tests.sh — portable POSIX test runner for msearch.
#
# Builds the project and runs every regression test binary, reporting a
# per-test pass/fail summary. Intended to be run on Linux, Android/Termux,
# macOS, and Windows (MSYS2/MinGW) so maintainers can verify the binary works
# across platforms. Exits non-zero if the build or any test fails.
#
# Usage:
#   sh tests/run_tests.sh          # build + run all tests
#   MSEARCH_TEST_NO_CLEAN=1 sh tests/run_tests.sh   # skip `make clean`
set -eu

here="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
repo="$here/.."
exe_ext=""
case "$(uname -s 2>/dev/null || echo unknown)" in
  CYGWIN*|MINGW*|MSYS*|Windows_NT) exe_ext=".exe" ;;
esac

cd "$repo"

fails=0
passed=0
failed_list=""

run_test() {
  name="$1"; shift
  if [ -x "./$name" ]; then
    if ./$name "$@" >/dev/null 2>&1; then
      passed=$((passed + 1))
      echo "ok   $name"
    else
      rc=$?
      fails=$((fails + 1))
      failed_list="$failed_list $name"
      echo "FAIL $name (exit $rc)"
    fi
  else
    fails=$((fails + 1))
    failed_list="$failed_list $name"
    echo "FAIL $name (binary not found)"
  fi
}

# --- build ---
if [ "${MSEARCH_TEST_NO_CLEAN:-0}" != "1" ]; then
  echo "== make clean =="
  make clean >/dev/null 2>&1 || true
fi
echo "== make =="
if ! make >/tmp/msearch_build.log 2>&1; then
  echo "FAIL: build failed. Tail of /tmp/msearch_build.log:"
  tail -n 40 /tmp/msearch_build.log
  exit 1
fi
echo "build ok"

# --- test binaries (order: core first, then HTTP/crawl/evidence/agent) ---
echo "== running regression tests =="
for t in \
  tests/test_url \
  tests/test_domain \
  tests/test_http \
  tests/test_redirect \
  tests/test_robots \
  tests/test_db \
  tests/test_migrate \
  tests/test_frontier \
  tests/test_dedup \
  tests/test_evidence \
  tests/test_evidence_lab \
  tests/test_platform \
  tests/test_agent \
  tests/test_agent_cap \
  tests/test_collections \
  tests/test_native_coll \
  tests/test_native_attach \
  tests/test_native_filter \
  tests/test_search 2>/dev/null || true \
  tests/test_extract \
  tests/test_relevance \
  tests/test_profile \
  tests/test_intensity \
  tests/test_ingest \
  tests/test_seeds \
  tests/test_ds \
  tests/test_guide \
  tests/test_registry \
  tests/test_tips \
  tests/test_render_source \
  tests/test_chart \
  tests/test_provider \
  tests/test_m0 \
  tests/test_m34 \
; do
  # Strip the tests/ prefix to get the binary name, then glob for .exe on Windows.
  base="${t#tests/}"
  if [ -n "$exe_ext" ] && [ ! -x "./$t" ] && [ -x "./$t$exe_ext" ]; then
    t="$t$exe_ext"
  fi
  run_test "$t"
done

# --- summary ---
echo ""
echo "== summary: $passed passed, $fails failed =="
if [ -n "$failed_list" ]; then
  echo "failed:$failed_list"
  exit 1
fi
echo "all tests passed"
exit 0
