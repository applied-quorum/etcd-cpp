// Independent senders race against a serialized watch owner. Every sender
// probes drain after its last action. The final probe must succeed.
spec EventuallyDrains observes eReserved, eDrained {
  start state Idle { on eReserved goto Outstanding; }
  hot state Outstanding { on eDrained goto Done; }
  cold state Done { ignore eDrained; }
}

machine Race {
  start state Init {
    entry {
      var w: machine;
      var manual: bool;
      w = new Watch(Clean);
      manual = $;
      send w, eFrame, (stream = 1, revision = 101, manual = manual);
      new Worker((owner = w, manual = manual));
      new Network(w);
      new Closer(w);
    }
  }
}

machine Worker {
  start state Init {
    entry (x: (owner: machine, manual: bool)) {
      send x.owner, eBegin;
      if (x.manual) {
        new Consumer(x.owner);
        send x.owner, eReturn, true;
      } else {
        if ($) { send x.owner, eReturn, true; }
        else { send x.owner, eReturn, false; }
      }
      send x.owner, eDrain;
    }
  }
}

machine Consumer {
  start state Init {
    entry (w: machine) {
      if ($) { send w, eAck, 1; }
      else { send w, eAbandon, 1; }
      send w, eAck, 1;
      send w, eDrain;
    }
  }
}

machine Network {
  start state Init {
    entry (w: machine) {
      send w, eProgress, (stream = 1, revision = 102);
      send w, eLost;
      send w, eReconnect;
      send w, eFrame, (stream = 1, revision = 103, manual = false);
      send w, eCompact, 1;
      if ($) { send w, eCompact, 2; }
      send w, eDrain;
    }
  }
}

machine Closer {
  start state Init {
    entry (w: machine) {
      send w, eCancel;
      send w, eDrain;
      send w, eReconnect;
      send w, eCancel;
      send w, eDrain;
    }
  }
}

// Separate each lifetime transition from the next by a scheduling point.
// A refresh may arrive before suspicion, during it or after the next grant.
event eAdvance;
machine LeaseRace {
  var owner: machine;
  var epoch: int;
  start state Run {
    entry {
      owner = new LeaseOwner(Clean);
      send this, eAdvance;
    }
    on eAdvance do {
      epoch = epoch + 1;
      send owner, eAcquire;
      new Replies((owner = owner, epoch = epoch));
      if ($) { send this, eSuspect; }
      else { send this, eExpire; }
    }
    on eSuspect do {
      send owner, eSuspect;
      send this, eExpire;
    }
    on eExpire do {
      send owner, eExpire;
      if (epoch < 3) { send this, eAdvance; }
    }
  }
}

machine Replies {
  var destination: machine;
  var generation: int;
  start state Init {
    entry (x: (owner: machine, epoch: int)) {
      destination = x.owner;
      generation = x.epoch;
      if ($) { send destination, eRefresh, (epoch = generation, timely = true); }
      send this, eAdvance;
    }
    on eAdvance do {
      var withinBudget: bool;
      withinBudget = $;
      send destination, eRefresh, (epoch = generation, timely = withinBudget);
    }
  }
}

// Force a generation-one reply into every slot of a two-acquisition history.
// One owner sees seven cycles. Epoch numbers never reset between cycles.
machine LeasePositions {
  start state Run {
    entry {
      var w: machine;
      var i: int;
      var old: int;
      w = new LeaseOwner(Clean);
      i = 1;
      while (i <= 7) {
        old = 2 * i - 1;
        send w, eAcquire;
        if (i == 1) { send w, eRefresh, (epoch = old, timely = true); }
        send w, eSuspect;
        if (i == 2) { send w, eRefresh, (epoch = old, timely = true); }
        send w, eExpire;
        if (i == 3) { send w, eRefresh, (epoch = old, timely = true); }
        send w, eAcquire;
        if (i == 4) { send w, eRefresh, (epoch = old, timely = true); }
        send w, eSuspect;
        if (i == 5) { send w, eRefresh, (epoch = old, timely = true); }
        send w, eRefresh, (epoch = old + 1, timely = false);
        send w, eRefresh, (epoch = old + 1, timely = true);
        if (i == 6) { send w, eRefresh, (epoch = old, timely = true); }
        send w, eExpire;
        if (i == 7) { send w, eRefresh, (epoch = old, timely = true); }
        i = i + 1;
      }
    }
  }
}

test tcLeasePositions [main=LeasePositions]: assert LeaseSafety in {LeasePositions, LeaseOwner};

// Replay each regression with the clean owner as well as its faulty twin.
machine Script {
  start state Init {
    entry (x: (path: Fault, bug: Fault)) {
      var w: machine;
      if (x.path == OldLease) {
        w = new LeaseOwner(x.bug);
        send w, eAcquire;
        send w, eExpire;
        send w, eAcquire;
        send w, eSuspect;
        send w, eRefresh, (epoch = 1, timely = true);
        send w, eRefresh, (epoch = 2, timely = true);
        return;
      }
      w = new Watch(x.bug);
      if (x.path == Revive || x.path == Stale) {
        send w, eLost;
        if (x.path == Revive) { send w, eCancel; }
        send w, eReconnect;
        send w, eFrame, (stream = 1, revision = 101, manual = true);
        return;
      }
      if (x.path == AckThrow) {
        send w, eFrame, (stream = 1, revision = 101, manual = false);
        send w, eBegin;
        send w, eReturn, false;
        send w, eReconnect;
        return;
      }
      send w, eFrame, (stream = 1, revision = 101, manual = true);
      if (x.path == FalseDrain) {
        send w, eCancel;
        send w, eDrain;
      }
      send w, eBegin;
      send w, eReturn, true;
      send w, eLost;
      send w, eReconnect;
      if (x.path == AutoAbandon) { send w, eAbandon, 1; }
      else { send w, eAck, 1; }
      send w, eAck, 1;
      // A delayed copy of the first acknowledgement cannot settle batch two.
      send w, eFrame, (stream = 2, revision = 102, manual = true);
      send w, eBegin;
      send w, eAck, 1;
      send w, eAck, 2;
      send w, eCancel;
      send w, eDrain;
      send w, eReturn, true;
      send w, eDrain;
    }
  }
}

test tcWatchRace [main=Race]: assert WatchSafety, EventuallyDrains in
  {Race, Watch, Worker, Consumer, Network, Closer};
test tcLeaseRace [main=LeaseRace]: assert LeaseSafety in {LeaseRace, LeaseOwner, Replies};

machine GoodEarly {
  start state Init { entry { new Script((path = Early, bug = Clean)); } }
}
test tcGoodEarly [main=GoodEarly]: assert WatchSafety, LeaseSafety in
  {GoodEarly, Script, Watch, LeaseOwner};

machine BadEarly {
  start state Init { entry { new Script((path = Early, bug = Early)); } }
}
test tcBadEarly [main=BadEarly]: assert WatchSafety, LeaseSafety in
  {BadEarly, Script, Watch, LeaseOwner};

machine GoodRevive {
  start state Init { entry { new Script((path = Revive, bug = Clean)); } }
}
test tcGoodRevive [main=GoodRevive]: assert WatchSafety, LeaseSafety in
  {GoodRevive, Script, Watch, LeaseOwner};

machine BadRevive {
  start state Init { entry { new Script((path = Revive, bug = Revive)); } }
}
test tcBadRevive [main=BadRevive]: assert WatchSafety, LeaseSafety in
  {BadRevive, Script, Watch, LeaseOwner};

machine GoodStale {
  start state Init { entry { new Script((path = Stale, bug = Clean)); } }
}
test tcGoodStale [main=GoodStale]: assert WatchSafety, LeaseSafety in
  {GoodStale, Script, Watch, LeaseOwner};

machine BadStale {
  start state Init { entry { new Script((path = Stale, bug = Stale)); } }
}
test tcBadStale [main=BadStale]: assert WatchSafety, LeaseSafety in
  {BadStale, Script, Watch, LeaseOwner};

machine GoodDropTicket {
  start state Init { entry { new Script((path = DropTicket, bug = Clean)); } }
}
test tcGoodDropTicket [main=GoodDropTicket]: assert WatchSafety, LeaseSafety in
  {GoodDropTicket, Script, Watch, LeaseOwner};

machine BadDropTicket {
  start state Init { entry { new Script((path = DropTicket, bug = DropTicket)); } }
}
test tcBadDropTicket [main=BadDropTicket]: assert WatchSafety, LeaseSafety in
  {BadDropTicket, Script, Watch, LeaseOwner};

machine GoodFalseDrain {
  start state Init { entry { new Script((path = FalseDrain, bug = Clean)); } }
}
test tcGoodFalseDrain [main=GoodFalseDrain]: assert WatchSafety, LeaseSafety in
  {GoodFalseDrain, Script, Watch, LeaseOwner};

machine BadFalseDrain {
  start state Init { entry { new Script((path = FalseDrain, bug = FalseDrain)); } }
}
test tcBadFalseDrain [main=BadFalseDrain]: assert WatchSafety, LeaseSafety in
  {BadFalseDrain, Script, Watch, LeaseOwner};

machine GoodOldLease {
  start state Init { entry { new Script((path = OldLease, bug = Clean)); } }
}
test tcGoodOldLease [main=GoodOldLease]: assert WatchSafety, LeaseSafety in
  {GoodOldLease, Script, Watch, LeaseOwner};

machine BadOldLease {
  start state Init { entry { new Script((path = OldLease, bug = OldLease)); } }
}
test tcBadOldLease [main=BadOldLease]: assert WatchSafety, LeaseSafety in
  {BadOldLease, Script, Watch, LeaseOwner};

machine GoodAutoAbandon {
  start state Init { entry { new Script((path = AutoAbandon, bug = Clean)); } }
}
test tcGoodAutoAbandon [main=GoodAutoAbandon]: assert WatchSafety, LeaseSafety in
  {GoodAutoAbandon, Script, Watch, LeaseOwner};

machine BadAutoAbandon {
  start state Init { entry { new Script((path = AutoAbandon, bug = AutoAbandon)); } }
}
test tcBadAutoAbandon [main=BadAutoAbandon]: assert WatchSafety, LeaseSafety in
  {BadAutoAbandon, Script, Watch, LeaseOwner};

machine GoodDoubleAck {
  start state Init { entry { new Script((path = DoubleAck, bug = Clean)); } }
}
test tcGoodDoubleAck [main=GoodDoubleAck]: assert WatchSafety, LeaseSafety in
  {GoodDoubleAck, Script, Watch, LeaseOwner};

machine BadDoubleAck {
  start state Init { entry { new Script((path = DoubleAck, bug = DoubleAck)); } }
}
test tcBadDoubleAck [main=BadDoubleAck]: assert WatchSafety, LeaseSafety in
  {BadDoubleAck, Script, Watch, LeaseOwner};

machine GoodAckThrow {
  start state Init { entry { new Script((path = AckThrow, bug = Clean)); } }
}
test tcGoodAckThrow [main=GoodAckThrow]: assert WatchSafety, LeaseSafety in
  {GoodAckThrow, Script, Watch, LeaseOwner};

machine BadAckThrow {
  start state Init { entry { new Script((path = AckThrow, bug = AckThrow)); } }
}
test tcBadAckThrow [main=BadAckThrow]: assert WatchSafety, LeaseSafety in
  {BadAckThrow, Script, Watch, LeaseOwner};

machine GoodSkipResume {
  start state Init { entry { new Script((path = SkipResume, bug = Clean)); } }
}
test tcGoodSkipResume [main=GoodSkipResume]: assert WatchSafety, LeaseSafety in
  {GoodSkipResume, Script, Watch, LeaseOwner};

machine BadSkipResume {
  start state Init { entry { new Script((path = SkipResume, bug = SkipResume)); } }
}
test tcBadSkipResume [main=BadSkipResume]: assert WatchSafety, LeaseSafety in
  {BadSkipResume, Script, Watch, LeaseOwner};
