#!/usr/bin/env bash
# Release gate on Linux (Hermes server). Counterpart of tools/run_gate.ps1 without the ARM build:
# the image is built on the PC and passed in (-b); here: unit tests, flashing, on-board tests.
#
#   tools/run_gate.sh -b fw.bin [-p /dev/ttyACM0] [-m "stage0 or stage1 or stage2 or stage3"]
#                     [--skip-flash] [--skip-board] [--bench lab|hermes]
#   tools/run_gate.sh --soak HOURS [-p port] [--tag NAME]   # overnight run under systemd --user
#   tools/run_gate.sh --soak HOURS --dry-run                # environment check without a board
#
#   G2 unit tests (gcc, -Wall -Wextra -Werror; list from tests/host/CMakeLists.txt)
#   G3 flashing via DFU (tools/flash_dfu.sh), *IDN? check
#   G4 pytest -m regression;  G5 pytest -m <markers>
# --bench hermes: the board is powered from the server USB (known interference); test noise limits
#   (noise_limit fixture in tests/board/conftest.py) give WARN with numbers instead of FAIL; default lab.
# The IWDG check (flashing the debug build) is skipped here: --debug-hex is not passed.
# Report: test/reports/<version>/hermes_<date>/ (logs, junit, summary.md). Exit code 0 = all passed.
set -uo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
FW_ROOT="$(dirname "$HERE")"
cd "$FW_ROOT"
PY="${HSL_PY:-$HOME/hsl/bin/python}"
[ -x "$PY" ] || PY=python3

PORT=""; BIN=""; MARKERS="stage0 or stage1 or stage2 or stage3 or stage4 or stage5"
SKIP_FLASH=0; SKIP_BOARD=0; SOAK=""; TAG=""; DRY=0; BENCH="lab"
while [ $# -gt 0 ]; do
  case "$1" in
    -p) PORT="$2"; shift 2 ;;
    -b) BIN="$2"; shift 2 ;;
    -m) MARKERS="$2"; shift 2 ;;
    --skip-flash) SKIP_FLASH=1; shift ;;
    --skip-board) SKIP_BOARD=1; shift ;;
    --soak) SOAK="$2"; shift 2 ;;
    --tag) TAG="$2"; shift 2 ;;
    --dry-run) DRY=1; shift ;;
    --bench) BENCH="$2"; shift 2 ;;
    *) echo "unknown option $1"; exit 2 ;;
  esac
done

VERSION="$(sed -n 's/^#define[[:space:]]\+FW_VERSION[[:space:]]\+"\([^"]*\)".*/\1/p' Core/Inc/main.h)"
STAMP="$(date +%Y%m%d_%H%M%S)"
REP="test/reports/${VERSION}/hermes_${STAMP}"
mkdir -p "$REP"

find_port() {
  "$PY" -c 'from serial.tools import list_ports as l; p=[x.device for x in l.comports() if (x.vid,x.pid)==(0x0483,0x5740)]; print(p[0] if len(p)==1 else "")'
}

# ---------- overnight run ----------
if [ -n "$SOAK" ]; then
  if [ $DRY -eq 1 ]; then
    "$PY" tools/soak.py --dry-run --hours "$SOAK" ${PORT:+--port "$PORT"}       --log "$REP/soak.log" --csv "$REP/adc.csv"
    rc=$?; rm -rf "$REP"; exit $rc
  fi
  [ -n "$PORT" ] || PORT="$(find_port)"
  [ -n "$PORT" ] || { echo "board port not found"; exit 3; }
  UNIT="hsl-soak-${TAG:-$STAMP}"
  systemd-run --user --unit "$UNIT" --working-directory "$FW_ROOT" --collect \
    "$PY" tools/soak.py --port "$PORT" --hours "$SOAK" \
      --log "$REP/soak.log" --csv "$REP/adc.csv"
  echo "soak started: unit $UNIT, log $FW_ROOT/$REP/soak.log"
  echo "  status: systemctl --user status $UNIT    stop: systemctl --user stop $UNIT"
  exit 0
fi

declare -a NAMES RESULTS DETAILS
ok_all=1
gate() { NAMES+=("$1"); RESULTS+=("$2"); DETAILS+=("$3"); [ "$2" = PASS ] || ok_all=0
         echo "$1: $2  $3"; }

# ---------- G2 unit tests ----------
mkdir -p build/host_linux
g2=PASS; tests=0; checks=0; fails=0; built=0
# hsl_host_test(name  files...) blocks from CMakeLists.txt
while read -r name srcs; do
  [ -n "$name" ] || continue
  files=""
  for f in $srcs; do
    f="${f//\$\{FW_ROOT\}/$FW_ROOT}"
    case "$f" in /*) ;; *) f="tests/host/$f" ;; esac
    files="$files $f"
  done
  if gcc -std=c11 -O1 -Wall -Wextra -Werror -ICore/Inc -Itests/third_party/minitest \
       -o "build/host_linux/$name" $files -lm >>"$REP/host_build.log" 2>&1; then
    built=$((built + 1))
    out="$("build/host_linux/$name" 2>&1)"; rc=$?
    echo "$out" >>"$REP/host_tests.log"
    last="$(echo "$out" | tail -1)"
    t=$(echo "$last" | sed -n 's/^\([0-9]*\) tests, \([0-9]*\) checks, \([0-9]*\) failures/\1 \2 \3/p')
    if [ -n "$t" ]; then set -- $t; tests=$((tests + $1)); checks=$((checks + $2)); fails=$((fails + $3)); fi
    [ $rc -eq 0 ] || g2=FAIL
  else
    g2=FAIL; echo "build failed: $name" >>"$REP/host_tests.log"
  fi
done < <(awk '/^hsl_host_test\(/ {gsub(/hsl_host_test\(/,""); n=$1; s=""; inb=1; next}
               inb && /^\)/ {print n, s; inb=0; next}
               inb {for(i=1;i<=NF;i++) s=s" "$i}' tests/host/CMakeLists.txt)
gate "G2 host tests" "$g2" "$built executables; $tests unit tests, $checks checks, $fails failures"

# ---------- G3 flashing ----------
if [ $SKIP_FLASH -eq 0 ]; then
  if [ -z "$BIN" ]; then
    gate "G3 flash" FAIL "no image (-b)"
  elif tools/flash_dfu.sh ${PORT:+-p "$PORT"} -b "$BIN" >"$REP/flash.log" 2>&1; then
    gate "G3 flash" PASS "$(grep '^IDN:' "$REP/flash.log" | head -1)"
  else
    gate "G3 flash" FAIL "see flash.log"
  fi
fi

# ---------- G4, G5 on the board ----------
pytest_gate() {   # $1 name, $2 markers, $3 file
  "$PY" -m pytest tests/board -m "$2" ${PORT:+--port "$PORT"} -p no:cacheprovider \
    --bench "$BENCH" --noise-log "$REP/noise_$3.txt" \
    --junitxml="$REP/$3.xml" -rs >"$REP/$3.log" 2>&1
  local rc=$?
  local sum; sum="$(tail -1 "$REP/$3.log" | tr -d '=')"
  if [ $rc -eq 0 ]; then gate "$1" PASS "$sum"; else gate "$1" FAIL "$sum"; fi
}
if [ $SKIP_BOARD -eq 0 ]; then
  [ -n "$PORT" ] || PORT="$(find_port)"
  if [ -z "$PORT" ]; then
    gate "G4 board" FAIL "board port 0483:5740 not found"
  else
    pytest_gate "G4 board regression" "regression" "pytest_regression"
    pytest_gate "G5 board $MARKERS" "$MARKERS" "pytest_stages"
  fi
fi

# ---------- noise warnings (bench profile) ----------
NOISE_N=0
if ls "$REP"/noise_*.txt >/dev/null 2>&1; then
  NOISE_N=$(cat "$REP"/noise_*.txt | grep -c .)
fi

# ---------- report ----------
{
  echo "# Gate report (Linux, $(hostname)): HSL-TMP H750 firmware $VERSION"
  echo
  echo "- Result: **$([ $ok_all -eq 1 ] && echo PASS || echo FAIL)**"
  echo "- Date: $(date '+%Y-%m-%d %H:%M:%S')"
  echo "- Commit: $(git describe --tags --always --dirty 2>/dev/null)"
  echo "- Image: ${BIN:-none}"
  echo "- Bench profile: $BENCH"
  echo
  echo "| Gate | Result | Details |"
  echo "|---|---|---|"
  for i in "${!NAMES[@]}"; do echo "| ${NAMES[$i]} | ${RESULTS[$i]} | ${DETAILS[$i]} |"; done
  if [ "$NOISE_N" -gt 0 ]; then
    echo "| Noise limits (bench $BENCH) | WARN | $NOISE_N exceeded, not counted as FAIL |"
    echo
    echo "Noise limits exceeded (bench $BENCH):"
    echo
    cat "$REP"/noise_*.txt | sed 's/^/- /'
  fi
} >"$REP/summary.md"
echo
echo "GATE $([ $ok_all -eq 1 ] && echo PASS || echo FAIL)$([ "$NOISE_N" -gt 0 ] && echo " (noise WARN: $NOISE_N, bench $BENCH)") -> $REP/summary.md"
[ $ok_all -eq 1 ]
