// Two present keys, four revisions. Rivals can issue the exact same batch.
// A skipped pair represents a write outside the observed key set.
machine GuardedPutCheck {
  var aCount: int;
  var bCount: int;
  var aLast: int;
  var bLast: int;
  var aMatches: bool;
  var bMatches: bool;
  var ours: int;

  fun feasible(count: int, last: int, matches: bool, candidate: int): bool {
    if (count == 0) { return false; }
    if (count == 1) { return matches && candidate == last; }
    return candidate <= last - count + 1;
  }

  start state Run {
    entry {
      var tick: int;
      var target: bool;
      var possible: bool;
      tick = 1;
      while (tick <= 4) {
        target = false;
        if (aCount == 0 && bCount == 0) { target = $; }
        if (target) { ours = tick; }
        if (target || $) {
          aCount = aCount + 1;
          aLast = tick;
          aMatches = target || $;
        }
        if (target || $) {
          bCount = bCount + 1;
          bLast = tick;
          bMatches = target || $;
        }
        tick = tick + 1;
      }
      if (ours > 0) {
        assert feasible(aCount, aLast, aMatches, ours);
        assert feasible(bCount, bLast, bMatches, ours);
      }
      tick = 1;
      while (tick <= 4) {
        if (feasible(aCount, aLast, aMatches, tick) &&
            feasible(bCount, bLast, bMatches, tick)) { possible = true; }
        tick = tick + 1;
      }
      if (!possible && (aCount > 0 || bCount > 0)) {
        assert ours == 0, "excluded a committed batch";
        // At least one changed guard also prevents a delayed application.
        assert aLast > 0 || bLast > 0;
      }
    }
  }
}

test tcGuardedPut [main=GuardedPutCheck]: {GuardedPutCheck};
