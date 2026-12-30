#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
p compile
dll=PGenerated/PChecker/net8.0/Recovery.dll
trace=PCheckerOutput/BugFinding/Recovery_0_0.txt

check() {
  local test=$1 schedules=$2
  p check "$dll" -tc "$test" -s "$schedules" --seed 7 --max-steps 200 --fail-on-maxsteps
}

check tcLeasePositions 1
for race in tcWatchRace tcLeaseRace; do
  check "$race" 1000
done

# Exercise the identical input sequence on both owners. A checker crash,
# unrelated assertion or stale counterexample must never count as success.
while IFS='|' read -r name expected; do
  check "tcGood$name" 1
  rm -f "$trace"
  status=0
  check "tcBad$name" 1 || status=$?
  [[ $status == 1 && -s "$trace" ]]
  grep -F 'Assertion Failed:' "$trace" | grep -F "$expected"
done <<'CASES'
Early|unacknowledged cursor
Revive|cancelled watch reopened
Stale|stale stream admitted
DropTicket|delivery token lost
FalseDrain|premature drain
OldLease|stale lease authority
AutoAbandon|abandonment ignored
DoubleAck|invalid acknowledgement
AckThrow|callback failure ignored
SkipResume|incorrect resume revision
CASES
