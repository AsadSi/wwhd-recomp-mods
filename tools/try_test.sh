#!/bin/bash
# The test tools parse; try.sh splits MORE as the shell would: a quoted value keeps its spaces (TRY_DRY=1: the command, no game started).
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
fail=0
out=$(TRY_DRY=1 SECOND=1 TAG=trytest OWN_SAVE=1 MORE="WWHD_COOP=host:7777 WWHD_TEST_STAGE='Obombh 0 0' WWHD_COOP_NAME=\"Two Words\"" \
      "$ROOT/tools/try.sh" coop 2>&1)
for want in "WWHD_COOP=host:7777" "WWHD_TEST_STAGE=Obombh 0 0" "WWHD_COOP_NAME=Two Words" "./build/cmake/wwhd"; do
  grep -qxF "$want" <<< "$out" || { echo "FAIL: no line '$want' in:"; echo "$out"; fail=1; }
done
grep -qx "0" <<< "$out" && { echo "FAIL: a value was cut at its spaces"; fail=1; }
out=$(TRY_DRY=1 SECOND=1 TAG=trytest OWN_SAVE=1 MORE="notanassignment" "$ROOT/tools/try.sh" coop 2>&1) \
  && { echo "FAIL: a word that is not NAME=value was taken"; fail=1; }
# an unbalanced quote: try.sh stops, it doesn't start without the variables
out=$(TRY_DRY=1 SECOND=1 TAG=trytest OWN_SAVE=1 MORE="WWHD_COOP=join:1 WWHD_COOP_NAME=Asad's X=1" "$ROOT/tools/try.sh" coop 2>&1) \
  && { echo "FAIL: MORE with an unbalanced quote was taken: $out"; fail=1; }
grep -qxF "./build/cmake/wwhd" <<< "$out" && { echo "FAIL: MORE with an unbalanced quote still gave a command"; fail=1; }
# no EXTRA/MORE/SKIP at all (OWN_SAVE): the command still comes, with no stray word
out=$(TRY_DRY=1 SECOND=1 TAG=trytest OWN_SAVE=1 "$ROOT/tools/try.sh" coop 2>&1) || { echo "FAIL: no MORE: $out"; fail=1; }
grep -qxF "./build/cmake/wwhd" <<< "$out" || { echo "FAIL: no MORE: no command in $out"; fail=1; }
grep -qxF -- "--ok--" <<< "$out" && { echo "FAIL: the split's end mark reached the command"; fail=1; }
for f in try.sh duo.sh coop-smoke.sh; do bash -n "$ROOT/tools/$f" || { echo "FAIL: $f does not parse"; fail=1; }; done
out=$(env -u STATE_FILE "$ROOT/tools/coop-smoke.sh" 2>&1); [ $? = 2 ] && grep -q "STATE_FILE" <<< "$out" || { echo "FAIL: coop-smoke.sh without STATE_FILE: $out"; fail=1; }
rm -rf "$ROOT/build/try/user-trytest" "$ROOT/build/try/shots-trytest" "$ROOT/build/try/pad-trytest.txt"
[ $fail = 0 ] && echo "try.sh MORE splitting: ok"
exit $fail
