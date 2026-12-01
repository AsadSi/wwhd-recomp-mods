#!/bin/bash
# STATE_FILE=<portable state> tools/coop-smoke.sh [check ...]: the online co-op checks in the real game, two to four
# copies on this computer (tools/duo.sh), each check from a fresh start: the copies are driven through their live
# pads and probe knobs (try.sh's build/try/pad-<tag>.txt, probe-<tag>.txt), and their traces are read. Prints
# "PASS <check>: <the trace line it rests on>" or "FAIL <check>: <why>" for each, a summary, and exits 1 on any FAIL.
# Needs a build of the real game (build/cmake/wwhd), a Quest Log in save/ and STATE_FILE (a state of that Quest Log,
# on the sea; the checks put the players where they need them). macOS (duo.sh), source builds only.
#
# Checks (default: all but soak, in this order):
#   join       a guest joins: welcomed, the host's world taken, poses both ways
#   drop       the guest's game killed: the host sees it leave; it joins again
#   voice      voice chat on both with the test tone: voice frames both ways
#   progress   a story bit set on the guest reaches the host
#   items      an item value no item has (coop_item_ids.h) is refused by the host
#   interior   both in one house (Windfall's cafe bar), the guest wandering and swinging, INTERIOR_MIN (3) minutes: no crash
#   chest      a chest's bit set on the guest (CHEST_STAGE) where the host has that chest loaded: made again, opened, on the host
#   song       the guest raises the Wind Waker and conducts: its sounds reach the host
#   monsters   in a dungeon room (MONSTER_STAGE) whose monsters the host runs, the guest goes to one and fights it: its
#              hit or kill counted on the host
#   door       the guest asks to go into a house the host isn't in; the host answers A (let in), then B (not let in)
#   gfall      the guest's health gone: it comes back beside the host
#   hfall      the host's health gone: after its Game Over, everyone is brought to it
#   cutscene   the host starts an event of its stage (CUT_STAGE, CUT_EVENT): the guest beside it plays it too
#   players3   three players: all joined, poses from each
#   players4   four players, and a fifth refused
#   bad_wifi   the guest through tools/chaos's bad_wifi: joined and still there after a minute
#   hell       the same through "hell" (losing most packets): joined or refused cleanly, the host never stalls
#   soak       SOAK_MIN (30) minutes in a dungeon with monsters (MONSTER_STAGE), the guests wandering and fighting
#
# Every check also fails on a crash (a copy gone, or a new captures/crash-*.log). Screenshots and probe files are
# deleted afterwards. KEEP=1 keeps the copies running after the last check (to look at them).
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
TRY=build/try
[ -n "${STATE_FILE:-}" ] && [ -f "$STATE_FILE" ] || { echo "STATE_FILE=<a portable state of your Quest Log> is needed"; exit 2; }
[ -x build/cmake/wwhd ] || { echo "build/cmake/wwhd is missing: build the real game first"; exit 2; }
export STATE_FILE
mkdir -p "$TRY"
MONSTER_STAGE=${MONSTER_STAGE:-M_NewD2:1:0}  # Dragon Roost Cavern (stage:room:point)
RESULTS=()
log() { echo "  [$(date +%H:%M:%S)] $*" >&2; }
pass() { echo "PASS $1: $2"; RESULTS+=("PASS $1"); }
fail() { echo "FAIL $1: $2"; RESULTS+=("FAIL $1"); }

# ---- the copies ----
stop_copies() {  # duo.sh stop, then wait for them to be gone (SIGTERM: a hung copy never quits by itself; -9 after 15 s)
  tools/duo.sh stop > /dev/null 2>&1
  local i
  for i in $(seq 1 15); do [ "$(tools/duo.sh count)" = 0 ] && return 0; sleep 1; done
  log "copies still running 15 s after the stop: killed"
  kill -9 $(tools/duo.sh pids) 2> /dev/null; sleep 1
  [ "$(tools/duo.sh count)" = 0 ]
}
START_WHY=   # why the last start() failed (joined() reports it, so the check fails with the real reason)
start() {  # [VAR=value ...]: duo.sh with these (PLAYERS, HOST_ENV, GUEST_ENV, CHAOS, WANDER, ...)
  START_WHY=
  stop_copies || { START_WHY="the last check's copies would not stop: $(tools/duo.sh pids | tr '\n' ' ')"; return 1; }
  sleep 1
  # (and the copies' logs: duo.sh rewrites only those of the copies it starts, and crashed() reads them all, so an
  # old guest4's crash would fail every later check)
  rm -f "$TRY"/probe-*.txt "$TRY"/probe-*.txt.out "$TRY"/pad-*.txt "$TRY"/duo-*.log "$TRY/duo.out"
  touch "$TRY/smoke.mark"; sleep 1
  env GUEST_AFTER="${GUEST_AFTER:-10}" "$@" tools/duo.sh coop > "$TRY/duo.out" 2>&1 ||
    { START_WHY="duo.sh refused: $(tr '\n' ' ' < "$TRY/duo.out")"; return 1; }
}
trace() {  # tag: its newest trace since the start
  find "$TRY" -maxdepth 1 -name "coop-$1-*.txt" -newer "$TRY/smoke.mark" 2>/dev/null | sort | tail -1
}
has() {  # tag regex: the last line of its trace that matches (empty: none)
  local f; f=$(trace "$1"); [ -n "$f" ] && grep -E "$2" "$f" 2>/dev/null | tail -1 | cut -c1-200
}
count() { local f n=0; f=$(trace "$1"); [ -n "$f" ] && n=$(grep -cE "$2" "$f" 2>/dev/null); echo "${n:-0}"; }
wait_for() {  # tag regex seconds: the matching line, or nothing after that long
  local end=$(( $(date +%s) + $3 )) l
  while [ "$(date +%s)" -lt "$end" ]; do
    l=$(has "$1" "$2"); [ -n "$l" ] && { echo "$l"; return 0; }
    sleep 1
  done
  return 1
}
wait_count() {  # tag regex n seconds: at least n matching lines
  local end=$(( $(date +%s) + $4 ))
  while [ "$(date +%s)" -lt "$end" ]; do [ "$(count "$1" "$2")" -ge "$3" ] && return 0; sleep 1; done
  return 1
}
probe() { printf '%s\n' "$2" > "$TRY/probe-$1.txt"; sleep 1; }   # tag "poke <knob> 1": a test aid
pad() { echo "$2 ${3:-0} ${4:-0}" > "$TRY/pad-$1.txt"; sleep "${5:-0.3}"; echo "0 0 0" > "$TRY/pad-$1.txt"; }  # tag buttons [lx ly secs]
pid_of() {  # tag: its process (a guest by its save copy; the host plays save/ itself)
  local p cmd
  for p in $(tools/duo.sh pids); do
    cmd=$(ps -o command= -p "$p" 2>/dev/null)
    if [ "$1" = host ]; then [[ "$cmd" != *"--save"* ]] && { echo "$p"; return; }
    elif [[ "$cmd" == *"/save-$1" || "$cmd" == *"/save-$1 "* ]]; then echo "$p"; return; fi
  done
}
crashed() {  # why, if a copy crashed since the start (nothing: none did)
  local c; c=$(find captures -maxdepth 1 -name 'crash-*' -newer "$TRY/smoke.mark" 2>/dev/null | head -1)
  [ -n "$c" ] && { echo "crash log $c"; return; }
  local f; for f in $(find "$TRY" -maxdepth 1 -name 'duo-*.log' -newer "$TRY/smoke.mark" 2>/dev/null); do
    grep -qE "Segmentation|Abort trap|Assertion failed|terminating due to|EXC_BAD" "$f" && { echo "crash in $f"; return; }
  done
}
expect_alive() {  # n: that many copies still running, and no crash
  local why; why=$(crashed); [ -n "$why" ] && { echo "$why"; return 1; }
  [ "$(tools/duo.sh count)" -ge "$1" ] || { echo "only $(tools/duo.sh count) of $1 copies running"; return 1; }
}
joined() {  # n guests: each welcomed and in the host's world; the host's ping line for each
  local i tag
  [ -z "$START_WHY" ] || { echo "$START_WHY"; return 1; }
  for i in $(seq 1 "$1"); do
    tag=guest$([ "$i" -gt 1 ] && echo "$i")
    wait_for "$tag" "welcomed as player $i" "${JOIN_WAIT:-150}" > /dev/null || { echo "$tag not welcomed as player $i"; return 1; }
    wait_for "$tag" "host's world \(" 90 > /dev/null || { echo "$tag did not get the host's world"; return 1; }
  done
  for i in $(seq 1 "$1"); do
    wait_for host "player $i: ping" 60 > /dev/null || { echo "no poses from player $i on the host"; return 1; }
  done
}
host_runs() {  # the host's game still steps (not stalled with its process alive): a probe read is answered
  local i out="$TRY/probe-host.txt.out"
  for i in 1 2; do
    rm -f "$out"; sleep 1.1; printf 'peek 101F84DC 4\n' > "$TRY/probe-host.txt"
    local end=$(( $(date +%s) + 15 ))
    while [ "$(date +%s)" -lt "$end" ]; do grep -q '^101F84DC' "$out" 2>/dev/null && return 0; sleep 1; done
  done
  echo "the host's game stopped answering (alive but stalled)"; return 1
}
ok_or() { local name=$1 why=$2; [ -z "$why" ] && return 0; fail "$name" "$why"; return 1; }

# ---- the checks ----
c_join() {
  start; local why; why=$(joined 1) || { fail join "$why"; return; }
  local g; g=$(wait_for guest "player 0: ping" 30) || { fail join "no poses from the host on the guest"; return; }
  why=$(expect_alive 2) || { fail join "$why"; return; }
  pass join "$(has host 'player 1: ping')"
}
c_drop() {
  start; local why; why=$(joined 1) || { fail drop "$why"; return; }
  local p; p=$(pid_of guest); [ -n "$p" ] || { fail drop "the guest's process not found"; return; }
  kill -9 "$p"; log "guest killed"
  local l; l=$(wait_for host "player 1 \(.*\) left" 20) || { fail drop "the host did not see the guest leave in 20 s"; return; }
  tools/duo.sh guest 2; log "guest started again"
  wait_count host "joined as player 1" 2 150 || { fail drop "the guest did not join again"; return; }
  wait_count guest "welcomed as player" 1 30 || true
  why=$(expect_alive 2) || { fail drop "$why"; return; }
  pass drop "$l; then joined again"
}
c_voice() {
  start HOST_ENV="WWHD_COOP_VOICE=1 WWHD_COOP_VOICE_TONE=1" GUEST_ENV="WWHD_COOP_VOICE=1 WWHD_COOP_VOICE_TONE=1"
  local why; why=$(joined 1) || { fail voice "$why"; return; }
  sleep 30
  local h g hv gv
  h=$(has host "player 1: ping.* voice frames"); g=$(has guest "player 0: ping.* voice frames")
  hv=$(sed -E 's/.* ([0-9]+) voice frames.*/\1/' <<< "$h"); gv=$(sed -E 's/.* ([0-9]+) voice frames.*/\1/' <<< "$g")
  [ "${hv:-0}" -gt 20 ] && [ "${gv:-0}" -gt 20 ] || { fail voice "voice frames host ${hv:-none}, guest ${gv:-none}"; return; }
  why=$(expect_alive 2) || { fail voice "$why"; return; }
  pass voice "host heard $hv, guest $gv voice frames in the last 5 s"
}
c_progress() {
  start GUEST_ENV="WWHD_COOP_TEST_PROGRESS=6F0:80:80"
  local why; why=$(joined 1) || { fail progress "$why"; return; }
  wait_for guest "progress test: byte 6F0" 60 > /dev/null || { fail progress "the guest's test bit was not set"; return; }
  local l; l=$(wait_for host "progress in:.*6F0=" 30) || { fail progress "the host did not take 6F0"; return; }
  pass progress "$l"
}
c_items() {
  start GUEST_ENV="WWHD_COOP_TEST_PROGRESS=03C:21:FF"
  local why; why=$(joined 1) || { fail items "$why"; return; }
  local l; l=$(wait_for host "03C=21 refused" 90) || { fail items "the host did not refuse 03C=21"; return; }
  pass items "$l"
}
c_interior() {
  start WWHD_TEST_STAGE="Opub:0:0" GUEST_AFTER=20 WANDER=1
  local why; why=$(joined 1) || { fail interior "$why"; return; }
  wait_for guest "\(test\) to Opub" 60 > /dev/null || { fail interior "the guest did not go into Opub"; return; }
  local end=$(( $(date +%s) + ${INTERIOR_MIN:-3} * 60 ))
  while [ "$(date +%s)" -lt "$end" ]; do
    why=$(expect_alive 2) || { fail interior "$why"; return; }
    sleep 10
  done
  pass interior "${INTERIOR_MIN:-3} min both in Opub, no crash ($(count host 'a door \(') door moves on the host)"
}
c_chest() {
  # CHEST_STAGE (stage:room:point, a room with a chest not yet opened): the host lists its chests
  # (WWHD_COOP_TEST_CHESTS), the guest's live chest bits there get that chest's bit (the probe), as opening it does;
  # the host's chest is made again, opened
  start WWHD_TEST_STAGE="${CHEST_STAGE:-M_NewD2:0:0}" HOST_ENV="WWHD_COOP_TEST_CHESTS=1"
  local why; why=$(joined 1) || { fail chest "$why"; return; }
  local l; l=$(wait_for host "progress test: chest" 90) || { fail chest "no chest loaded on the host in ${CHEST_STAGE:-M_NewD2:0:0}"; return; }
  local n bits; n=$(sed -E 's/.*chest ([0-9]+) type.*/\1/' <<< "$l"); bits=$(sed -E 's/.*bits ([0-9A-F]+).*/\1/' <<< "$l")
  (( 16#$bits >> n & 1 )) && { fail chest "chest $n is open already in this Quest Log: $l"; return; }
  sleep 5; probe guest "poke [101F84DC]+20+778 $(printf '%X' $(( 16#$bits | 1 << n )))"
  l=$(wait_for host "changed by another player: made again" 60) || { fail chest "the host's chest $n was not made again: $(has host 'progress in')"; return; }
  sleep 10; why=$(expect_alive 2) || { fail chest "$why"; return; }
  pass chest "$l"
}
c_song() {
  start
  local why; why=$(joined 1) || { fail song "$why"; return; }
  sleep 8
  # (each host ping line counts the guest's sounds of the last 5 s, every sound at the guest's Link, not only the
  # conducting: so the count is taken only from lines written after the notes, against as long a quiet stretch with
  # the Wind Waker up before them; raising it makes a sound of its own, kept out of both)
  local f; f=$(trace host); [ -n "$f" ] || { fail song "no host trace"; return; }
  # D-pad Up raises the Wind Waker (in the boat too). The right stick plays the notes (the game's C stick: the left
  # one only changes the meter, which stops the beat), and the beat starts with the first note. The Wind's Requiem:
  # up, left, right, each held a whole beat (3/4: 1 s)
  pad guest 200 0 0 0.3; sleep 7
  local n0 n1 quiet notes dir
  n0=$(wc -l < "$f"); sleep 11; n1=$(wc -l < "$f")
  quiet=$(sounds_in "$f" "$((n0 + 1)),${n1}p")
  for dir in "0 1" "-1 0" "1 0"; do echo "0 0 0 $dir" > "$TRY/pad-guest.txt"; sleep 1; done
  echo "0 0 0" > "$TRY/pad-guest.txt"
  sleep 8
  notes=$(sounds_in "$f" "$((n1 + 1)),\$p")
  local l; l=$(sed -n "$((n1 + 1)),\$p" "$f" | grep -E "player 1: ping.* [1-9][0-9]* sounds" | tail -1 | cut -c1-200)
  [ "$notes" -gt "$quiet" ] ||
    { fail song "no more sounds from the guest on the host with the notes ($notes) than without ($quiet): $(has host 'player 1: ping')"; return; }
  why=$(expect_alive 2) || { fail song "$why"; return; }
  pass song "$notes guest sounds with the notes, $quiet before without: $l"
}
sounds_in() {  # trace sed-range: the guest's sounds summed over the host's "player 1: ping" lines in that range
  sed -n "$2" "$1" | grep -E "player 1: ping.* [0-9]+ sounds" | sed -E 's/.* ([0-9]+) sounds.*/\1/' | awk '{ s += $1 } END { print s + 0 }'
}
c_monsters() {
  start WWHD_TEST_STAGE="$MONSTER_STAGE"
  local why; why=$(joined 1) || { fail monsters "$why"; return; }
  wait_for guest "placed monsters here: [0-9]+ run here, [1-9][0-9]* another's \([1-9]" 40 > /dev/null ||
    { fail monsters "the guest has no copies of the host's monsters: $(has guest 'placed monsters here')"; return; }
  local i theirs=0
  for i in 1 2 3 4 5 6 7 8; do   # only the guest fights: the host's blows would kill the monsters first
    probe guest "poke to_monster 1"; sleep 0.5
    pad guest 4000 0 0 0.2; sleep 0.4    # a slash
    pad guest 4000 0 0 1.2; sleep 1.5    # held: a spin attack
    theirs=$(count host "took another player's|killed by another player")
    [ "$theirs" -gt 0 ] && break
  done
  [ "$(count guest '\(test\) Link put beside monster')" -gt 0 ] || { fail monsters "no monster found in $MONSTER_STAGE: $(has guest '\(test\) no monster')"; return; }
  [ "$theirs" -gt 0 ] || { fail monsters "no hit from the guest counted on the host: $(has host 'monster ')"; return; }
  why=$(expect_alive 2) || { fail monsters "$why"; return; }
  pass monsters "$(has host "took another player's|killed by another player|killed on")"
}
c_door() {
  # the guest asks to go into Windfall's bomb shop while the host is outside; A lets it in; then into another, B refuses
  start WWHD_TEST_STAGE="sea:11:0" GUEST_ENV="WWHD_TEST_DOOR=${DOOR_TO:-Obombh:0:0}"
  local why; why=$(joined 1) || { fail door "$why"; return; }
  sleep 10; probe guest "poke door 1"
  wait_for guest "going into .*: the host asked" 20 > /dev/null || { fail door "the guest did not ask: $(has guest '\(test\) a door')"; return; }
  sleep 2; pad host 8000 0 0 0.3
  local l; l=$(wait_for host "player 1 let into" 15) || { fail door "the host's A did not answer"; return; }
  wait_for guest "let into" 20 > /dev/null || { fail door "the guest was not let in"; return; }
  sleep 15; probe guest "poke goto 1"; sleep 15   # back beside the host, then ask again and be refused
  probe guest "poke door 1"
  if wait_for guest "going into .*: the host asked" 20 > /dev/null && sleep 2 && pad host 4000 0 0 0.3 &&
     wait_for guest "not let into" 20 > /dev/null; then
    why=$(expect_alive 2) || { fail door "$why"; return; }
    pass door "$l; then refused with B"
  else
    fail door "let in, but the refusal did not come: $(has guest 'going into|let into')"
  fi
}
c_gfall() {
  start
  local why; why=$(joined 1) || { fail gfall "$why"; return; }
  sleep 8; probe guest "poke fall 1"
  local l; l=$(wait_for host "player 1 fell: brought back here" 30) || { fail gfall "the host did not bring the guest back"; return; }
  sleep 20; why=$(expect_alive 2) || { fail gfall "$why"; return; }
  pass gfall "$l"
}
c_hfall() {
  start
  local why; why=$(joined 1) || { fail hfall "$why"; return; }
  sleep 8; probe host "poke fall 1"
  local end=$(( $(date +%s) + 90 )) l=
  while [ "$(date +%s)" -lt "$end" ]; do   # A through the Game Over (Continue)
    l=$(has host "the host plays again after falling") && [ -n "$l" ] && break
    pad host 8000 0 0 0.2; sleep 1.5
  done
  [ -n "$l" ] || { fail hfall "the host did not play again after its fall"; return; }
  wait_count guest "host's world \(" 2 60 || { fail hfall "the guest was not brought to the host"; return; }
  why=$(expect_alive 2) || { fail hfall "$why"; return; }
  pass hfall "$l"
}
c_cutscene() {
  local st=${CUT_STAGE:-M_NewD2:3:0} ev=${CUT_EVENT:-Bridge00}
  start WWHD_TEST_STAGE="$st" HOST_ENV="WWHD_TEST_EVENT=$ev"
  local why; why=$(joined 1) || { fail cutscene "$why"; return; }
  sleep 12; probe guest "poke goto 1"; sleep 8; probe host "poke event 1"
  local l; l=$(wait_for host "cutscene $ev: to the guests" 20) || { fail cutscene "the host's event did not start as a cutscene: $(has host 'plays event|\(test\) event')"; return; }
  local g; g=$(wait_for guest "cutscene $ev( plays here|: not here)" 20) || { fail cutscene "the guest did not take it"; return; }
  sleep 30; why=$(expect_alive 2) || { fail cutscene "$why"; return; }
  grep -q "plays here" <<< "$g" && pass cutscene "$l; guest: $g" || fail cutscene "guest: $g"
}
c_players() {  # n
  local n=$1; start PLAYERS="$n" GUEST_AFTER=12
  local why; why=$(joined $((n - 1))) || { fail "players$n" "$why"; return; }
  if [ "$n" = 4 ]; then  # a fifth: refused
    PLAYERS=5 tools/duo.sh guest 5 2>/dev/null; sleep 1
    wait_for guest4 "refused|full" 120 > /dev/null || { fail players4 "a fifth player was not refused: $(has guest4 'coop:')"; return; }
    local p; p=$(pid_of guest4); [ -n "$p" ] && kill "$p"
  fi
  sleep 30
  why=$(expect_alive "$n") || { fail "players$n" "$why"; return; }
  local nofit; nofit=$(has host "did not fit|no copy")
  pass "players$n" "$(has host "player $((n - 1)): ping")${nofit:+ (heap: $nofit)}"
}
c_chaos() {  # profile
  local prof=$1; start CHAOS="$prof" CHAOS_SEED=7 || { fail "$prof" "$START_WHY"; return; }
  if [ "$prof" = hell ]; then
    local w; w=$(JOIN_WAIT=180 joined 1) && { sleep 60; local why; why=$(expect_alive 2) || { fail hell "$why"; return; }
      why=$(host_runs) || { fail hell "$why"; return; }
      pass hell "joined through hell; $(has host 'player 1: ping|left')"; return; }
    # not joined: that's allowed through hell, but cleanly (the guest refused, or told no answer and back to the
    # title, not stuck joining) and the host still stepping
    local why; why=$(expect_alive 1) || { fail hell "$why"; return; }
    why=$(host_runs) || { fail hell "$why"; return; }
    local end; end=$(wait_for guest 'coop: (the host refused|refused|back to the title|stopped)' 60) ||
      { fail hell "not joined, and the guest neither refused nor back at the title: $(has guest 'coop:')"; return; }
    pass hell "no join through hell (allowed), cleanly: $end"
    return
  fi
  local why; why=$(JOIN_WAIT=180 joined 1) || { fail "$prof" "$why"; return; }
  sleep 60
  local left; left=$(has host "player 1 \(.*\) left")
  [ -z "$left" ] || { fail "$prof" "$left"; return; }
  why=$(expect_alive 2) || { fail "$prof" "$why"; return; }
  pass "$prof" "$(has host 'player 1: ping')"
}
c_soak() {
  start WWHD_TEST_STAGE="$MONSTER_STAGE" PLAYERS="${SOAK_PLAYERS:-2}" WANDER=1 GUEST_AFTER=12
  local why; why=$(joined $(( ${SOAK_PLAYERS:-2} - 1 ))) || { fail soak "$why"; return; }
  local end=$(( $(date +%s) + ${SOAK_MIN:-30} * 60 )) k=0
  while [ "$(date +%s)" -lt "$end" ]; do
    why=$(expect_alive "${SOAK_PLAYERS:-2}") || { fail soak "after $(( k * 20 / 60 )) min: $why"; return; }
    k=$((k + 1)); [ $((k % 6)) = 0 ] && probe guest "poke to_monster 1"   # (every 2 minutes into a fight)
    sleep 20
  done
  local nofit; nofit=$(has host "did not fit|no copy")
  pass soak "${SOAK_MIN:-30} min, $(count host 'took another player'\''s') hits from guests, $(count host 'killed') kills${nofit:+, heap: $nofit}"
}

run() {
  case $1 in
    join|drop|voice|progress|items|interior|chest|song|monsters|door|gfall|hfall|cutscene|soak) "c_$1" ;;
    players3) c_players 3 ;; players4) c_players 4 ;;
    bad_wifi|hell) c_chaos "$1" ;;
    *) echo "unknown check $1"; RESULTS+=("FAIL $1") ;;
  esac
  log "$1 done"
}
# the copies, the chaos relay and the WANDER loop ignore Ctrl-C (background jobs of non-interactive shells): stopped
# here, on Ctrl-C or a kill as at the end (KEEP=1 keeps the copies)
cleanup() {
  [ -n "${KEEP:-}" ] || stop_copies
  rm -rf "$TRY"/shots-* "$TRY"/probe-*.txt "$TRY"/probe-*.txt.out "$TRY/smoke.mark"
}
trap 'trap - INT TERM; echo; echo "coop-smoke: stopped"; cleanup; exit 130' INT TERM
CHECKS=("$@")
[ ${#CHECKS[@]} -gt 0 ] || CHECKS=(join drop voice progress items interior chest song monsters door gfall hfall cutscene players3 players4 bad_wifi hell)
for c in "${CHECKS[@]}"; do run "$c"; done
trap - INT TERM
cleanup
echo
echo "coop-smoke: $(printf '%s\n' "${RESULTS[@]}" | grep -c '^PASS') passed, $(printf '%s\n' "${RESULTS[@]}" | grep -c '^FAIL') failed"
printf '%s\n' "${RESULTS[@]}" | grep -q '^FAIL' && exit 1
exit 0
