// Epochs identify explicit acquisitions, even if the server reuses a lease ID.
// A local safety deadline ends reliance without claiming server-side expiry.
event eAcquire;
event eSuspect;
event eExpire;
event eRefresh: (epoch: int, timely: bool);
event eGeneration: int;
event eUnsafe;
event eSuspended;
event eReply: (epoch: int, timely: bool);
event eAuthority: (enabled: bool, renewals: int);

spec LeaseSafety observes eGeneration, eUnsafe, eSuspended, eReply, eAuthority {
  var epoch: int;
  var ended: bool;
  var valid: bool;
  var expected: int;

  start state Check {
    on eGeneration do (nextEpoch: int) {
      assert nextEpoch == epoch + 1;
      epoch = nextEpoch;
      ended = false;
      valid = true;
    }
    on eUnsafe do { ended = true; valid = false; }
    on eSuspended do { valid = false; }
    on eReply do (r: (epoch: int, timely: bool)) {
      if (!ended && r.epoch == epoch && r.timely) {
        valid = true;
        expected = expected + 1;
      }
    }
    on eAuthority do (a: (enabled: bool, renewals: int)) {
      assert a.enabled == valid && a.renewals == expected, "stale lease authority";
    }
  }
}

machine LeaseOwner {
  var fault: Fault;
  var epoch: int;
  var ended: bool;
  var enabled: bool;
  var renewals: int;
  start state Live {
    entry (bug: Fault) { fault = bug; ended = true; }
    on eAcquire do {
      if (ended) {
        epoch = epoch + 1;
        ended = false;
        enabled = true;
        announce eGeneration, epoch;
      }
      announce eAuthority, (enabled = enabled, renewals = renewals);
    }
    on eSuspect do {
      enabled = false;
      announce eSuspended;
      announce eAuthority, (enabled = enabled, renewals = renewals);
    }
    on eExpire do {
      enabled = false;
      ended = true;
      announce eUnsafe;
      announce eAuthority, (enabled = enabled, renewals = renewals);
    }
    on eRefresh do (r: (epoch: int, timely: bool)) {
      announce eReply, r;
      if (r.timely && !ended && (r.epoch == epoch || fault == OldLease)) {
        enabled = true;
        renewals = renewals + 1;
      }
      announce eAuthority, (enabled = enabled, renewals = renewals);
    }
  }
}
