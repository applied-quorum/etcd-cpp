#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
p compile
dll=PGenerated/PChecker/net8.0/Cancellation.dll
for test in tcCancel tcStream tcBroken; do
  if [[ $test == tcBroken ]]; then
    trace=PCheckerOutput/BugFinding/Cancellation_0_0.txt
    rm -f "$trace"
    status=0
    p check "$dll" -tc "$test" -s 100 --seed 7 || status=$?
    [[ $status == 1 ]]
    grep -F 'Assertion Failed:' "$trace" | grep -F 'false drain'
  else
    p check "$dll" -tc "$test" -s 1000 --seed 7 --max-steps 200 --fail-on-maxsteps
  fi
done
