// One subscription. A frame represents a complete, ordered revision batch.
// A ticket is a delivery identity, independent of the transport generation.
enum Fault { Clean, Early, Revive, Stale, DropTicket, FalseDrain, OldLease,
             AutoAbandon, DoubleAck, AckThrow, SkipResume }
type Frame = (stream: int, revision: int, manual: bool);
type Ticket = (id: int, frame: Frame);
enum StopReason { Cancelled, DeliveryAbandoned, CallbackFailed, ResyncRequired }

event eFrame: Frame;
event eLost;
event eReconnect;
event eCancel;
event eBegin;
event eReturn: bool;
event eAck: int;
event eAbandon: int;
event eDrain;
event eCompact: int;
event eProgress: (stream: int, revision: int);

// Observations of the serialized owner's decisions.
event eReserved: Ticket;
event eStarted;
event eReturned: bool;
event eResolve: (id: int, abandoned: bool);
event eAccepted: int;
event eClosed: StopReason;
event eDown;
event eResume: int;
event eDrained;
event eSafeProgress: int;
event eState: (cursor: int, held: bool, active: bool);

spec WatchSafety observes eReserved, eStarted, eReturned, eResolve, eAccepted,
    eClosed, eDown, eResume, eDrained, eSafeProgress, eState {
  var generation: int;
  var acknowledged: int;
  var queued: bool;
  var running: bool;
  var pending: bool;
  var closed: bool;
  var drained: bool;
  var current: Ticket;
  var ackDue: bool;
  var failed: bool;
  var abandoned: bool;

  start state Check {
    entry { generation = 1; acknowledged = 100; }
    on eReserved do (t: Ticket) {
      assert !drained, "delivery after drain";
      assert !closed, "cancelled watch reopened";
      assert t.frame.stream == generation, "stale stream admitted";
      assert !queued && !running && !pending, "overlapping batches";
      assert t.frame.revision > acknowledged && t.id > current.id;
      current = t;
      queued = true;
    }
    on eStarted do {
      assert !drained && queued && !running, "callback after drain";
      queued = false;
      running = true;
      pending = current.frame.manual;
    }
    on eReturned do (ok: bool) {
      assert running;
      running = false;
      if (!current.frame.manual) {
        if (ok) { acknowledged = current.frame.revision; }
        else { failed = true; }
      }
    }
    on eResolve do (r: (id: int, abandoned: bool)) {
      if (pending && current.id == r.id) {
        if (r.abandoned) {
          pending = false;
          abandoned = true;
        } else { ackDue = true; }
      }
    }
    on eAccepted do (id: int) {
      assert ackDue && pending && id == current.id, "invalid acknowledgement";
      ackDue = false;
      pending = false;
      acknowledged = current.frame.revision;
    }
    on eClosed do (why: StopReason) {
      if (failed) { assert why == CallbackFailed; failed = false; }
      if (abandoned) { assert why == DeliveryAbandoned; abandoned = false; }
      closed = true;
    }
    on eDown do { generation = generation + 1; }
    on eResume do (startAt: int) {
      assert !closed, "cancelled watch reopened";
      assert !pending && !queued && !running, "replay before settlement";
      assert startAt == acknowledged + 1, "incorrect resume revision";
    }
    on eSafeProgress do (rev: int) {
      assert !closed && !queued && !running && !pending && rev >= acknowledged;
      acknowledged = rev;
    }
    on eDrained do {
      assert closed && !queued && !running && !pending, "premature drain";
      drained = true;
    }
    on eState do (s: (cursor: int, held: bool, active: bool)) {
      assert !failed, "callback failure ignored";
      assert !abandoned, "abandonment ignored";
      assert !ackDue, "valid acknowledgement lost";
      assert s.held == pending, "delivery token lost";
      assert s.cursor == acknowledged, "unacknowledged cursor";
      assert !closed || !s.active, "cancelled watch reopened";
    }
  }
}

machine Watch {
  var fault: Fault;
  var stream: int;
  var cursor: int;
  var connected: bool;
  var active: bool;
  var closed: bool;
  var queued: bool;
  var running: bool;
  var held: bool;
  var batch: Frame;
  var ticket: int;

  fun busy(): bool { return queued || running || held; }

  fun stop(why: StopReason) {
    active = false;
    closed = true;
    announce eClosed, why;
  }

  fun check() {
    announce eState, (cursor = cursor, held = held, active = active);
    if (connected && !active && !busy() && (!closed || fault == Revive)) {
      active = true;
      if (fault == SkipResume && stream > 1) { announce eResume, cursor + 2; }
      else { announce eResume, cursor + 1; }
    }
  }

  fun settle(id: int, abandon: bool) {
    announce eResolve, (id = id, abandoned = abandon);
    if (id == ticket && (held || fault == DoubleAck)) {
      held = false;
      if (abandon) {
        if (fault == AutoAbandon) { cursor = batch.revision; }
        else { stop(DeliveryAbandoned); }
      } else {
        cursor = batch.revision;
        announce eAccepted, id;
      }
    }
    check();
  }

  start state Live {
    entry (bug: Fault) {
      fault = bug;
      cursor = 100;
      stream = 1;
      connected = true;
      check();
    }
    on eFrame do (f: Frame) {
      if (active && !busy() && (f.stream == stream || fault == Stale) &&
          f.revision > cursor) {
        batch = f;
        ticket = ticket + 1;
        queued = true;
        announce eReserved, (id = ticket, frame = batch);
        if (fault == Early) { cursor = f.revision; }
      }
      check();
    }
    on eBegin do {
      if (queued) {
        queued = false;
        running = true;
        held = batch.manual;
        announce eStarted;
      }
      check();
    }
    on eReturn do (ok: bool) {
      if (running) {
        running = false;
        announce eReturned, ok;
        if (!batch.manual) {
          if (ok || fault == AckThrow) { cursor = batch.revision; }
          else { stop(CallbackFailed); }
        }
      }
      check();
    }
    on eAck do (id: int) { settle(id, false); }
    on eAbandon do (id: int) { settle(id, true); }
    on eLost do {
      connected = false;
      active = false;
      stream = stream + 1;
      announce eDown;
      if (fault == DropTicket) { held = false; }
      check();
    }
    on eReconnect do { connected = true; check(); }
    on eCompact do (gen: int) {
      if (active && gen == stream) { stop(ResyncRequired); }
      check();
    }
    on eProgress do (p: (stream: int, revision: int)) {
      if (active && !busy() && p.stream == stream && p.revision > cursor) {
        cursor = p.revision;
        announce eSafeProgress, cursor;
      }
      check();
    }
    on eCancel do { stop(Cancelled); check(); }
    on eDrain do {
      if (closed && (!busy() || (fault == FalseDrain && !running))) {
        announce eDrained;
      }
      check();
    }
  }
}
