// One admitted unary call. Tick advances virtual time to the deadline.
// Transport completion and callback delivery are separate scheduling points.
event eDispatch;
event eCancel;
event eTick;
event eFinish;
event eStart;
event eReturn;
event eDrain;
event eDrop;

enum Outcome { Pending, Success, Cancelled, Expired }

event eAdmit;
event eReclaim;

// The test environment always returns from callbacks and eventually finishes
// any dispatched attempt. A missing notification should leave this monitor hot.
spec Progress observes eAdmit, eReclaim {
  start state Idle { on eAdmit goto Waiting; }
  hot state Waiting { on eReclaim goto Done; }
  cold state Done {}
}

machine Operation {
  var result: Outcome;
  var committed: Outcome;
  var expired: bool;
  var inFlight: bool;
  var dispatched: bool;
  var reserved: bool;
  var running: bool;
  var drained: bool;
  var released: bool;
  var deliveries: int;
  var broken: bool;

  fun decide(candidate: Outcome) {
    if (result != Pending) { return; }
    if (expired) { result = Expired; }
    else { result = candidate; }
    committed = result;
    send this, eStart;
  }

  fun checkState() {
    assert result == committed, "changed result";
    if (result == Success) { assert dispatched && !inFlight; }
    if (drained) { assert !reserved && !running, "false drain"; }
    assert deliveries <= 1, "duplicate notification";
    if (!released && !reserved && !inFlight) {
      assert deliveries == 1 && result != Pending;
      released = true;
      announce eReclaim;
    }
    if (released) { assert !inFlight && !reserved && !running, "early release"; }
  }

  start state Active {
    entry (fault: bool) {
      announce eAdmit;
      broken = fault;
      reserved = true;
      result = Pending;
      committed = Pending;
      new Dispatcher(this);
      new Caller(this);
      new Clock(this);
    }
    on eDispatch do {
      if (result == Pending) {
        if (expired) { decide(Expired); }
        else { dispatched = true; inFlight = true; new Transport(this); }
      }
      checkState();
    }
    on eCancel do {
      var undecided: bool;
      undecided = result == Pending;
      decide(Cancelled);
      if (undecided && expired) { assert result == Expired; }
      if (undecided && !expired) { assert result == Cancelled; }
      checkState();
    }
    on eDrop do {
      decide(Cancelled);
      checkState();
    }
    on eTick do {
      expired = true;
      // The timer need not run immediately.
      send this, eTimeout;
    }
    on eTimeout do { decide(Expired); checkState(); }
    on eFinish do {
      var undecided: bool;
      undecided = result == Pending;
      assert dispatched && inFlight;
      inFlight = false;
      decide(Success);
      if (undecided && expired) { assert result == Expired; }
      if (undecided && !expired) { assert result == Success; }
      checkState();
    }
    on eStart do {
      assert !drained && reserved && !running, "callback after drain";
      running = true;
      deliveries = deliveries + 1;
      new Callback(this);
      checkState();
    }
    on eReturn do {
      assert running;
      running = false;
      reserved = false;
      checkState();
    }
    on eDrain do {
      if (!reserved || (broken && !running && result != Pending)) { drained = true; }
      checkState();
    }
  }
}

event eTimeout;
machine Dispatcher { start state Init { entry (op: machine) { send op, eDispatch; } } }
machine Transport { start state Init { entry (op: machine) { send op, eFinish; } } }
machine Clock { start state Init { entry (op: machine) { send op, eTick; } } }
machine Callback { start state Init { entry (op: machine) { send op, eCancel; send op, eDrain; send op, eReturn; send op, eDrain; } } }
machine Caller { start state Init { entry (op: machine) { send op, eCancel; send op, eDrain; send op, eDrop; } } }
machine Good { start state Init { entry { new Operation(false); } } }
machine Bad { start state Init { entry { new Operation(true); } } }

test tcCancel [main=Good]: assert Progress in {Good, Operation, Dispatcher, Caller, Clock, Callback, Transport};
test tcBroken [main=Bad]: {Bad, Operation, Dispatcher, Caller, Clock, Callback, Transport};

event eEvent;
event eReconnect;
event eClose;

// One serialized subscription owner, two events and a stale reconnect.
machine Stream {
  var closed: bool;
  var drained: bool;
  var queued: int;
  var active: int;
  var outstanding: int;
  start state Open {
    entry {
      new Source(this);
      new Stopper(this);
    }
    on eEvent do {
      if (!closed) {
        assert !drained;
        outstanding = outstanding + 1;
        queued = queued + 1;
        send this, eStart;
      }
    }
    on eClose, eCancel do {
      closed = true;
      send this, eDrain;
    }
    on eReconnect do { if (!closed) { send this, eEvent; } }
    on eStart do {
      assert !drained && queued > 0;
      queued = queued - 1;
      active = active + 1;
      new Callback(this);
    }
    on eReturn do {
      assert active > 0;
      active = active - 1;
      outstanding = outstanding - 1;
    }
    on eDrain do {
      if (closed && outstanding == 0) { drained = true; }
      if (drained) { assert closed && queued == 0 && active == 0; }
    }
  }
}
machine Source { start state Init { entry (s: machine) {
  send s, eEvent; send s, eReconnect; send s, eEvent;
} } }
machine Stopper { start state Init { entry (s: machine) {
  send s, eDrain; send s, eClose; send s, eDrain;
} } }
test tcStream [main=Stream]: {Stream, Source, Stopper, Callback};
