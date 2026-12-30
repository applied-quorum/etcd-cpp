#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
p compile
dll=PGenerated/PChecker/net8.0/Cancellation.dll
for test in tcCancel tcStream tcCertainty tcGuardedPut tcBroken tcFalseRollback; do
  if [[ $test == tcBroken || $test == tcFalseRollback ]]; then
    failure='false drain'
    if [[ $test == tcFalseRollback ]]; then failure='false rollback'; fi
    trace=PCheckerOutput/BugFinding/Cancellation_0_0.txt
    rm -f "$trace"
    status=0
    p check "$dll" -tc "$test" -s 100 --seed 7 || status=$?
    [[ $status == 1 ]]
    grep -F 'Assertion Failed:' "$trace" | grep -F "$failure"
  else
    p check "$dll" -tc "$test" -s 1000 --seed 7 --max-steps 200 --fail-on-maxsteps
  fi
done

# Include the recovery and lease monitors in the existing P CI job.
bash ../recovery/check.sh
