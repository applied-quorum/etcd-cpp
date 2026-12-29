// One accepted unary operation. Both reads and writes can lose their reply.
// The negative control forces commit, lost reply, then a false rollback.
event eApply;
event eAck;
event eLostReply;
event eShutdown;

machine Mutation {
  var dispatched: bool;
  var terminal: bool;
  var applied: bool;
  var noEffect: bool;
  var unknown: bool;
  var broken: bool;
  var writeOp: bool;
  var thenWrites: bool;
  var elseWrites: bool;
  var matched: bool;
  var delivered: bool;
  var retired: bool;
  var released: bool;

  fun publish(failed: bool) {
    if (terminal) { return; }
    terminal = true;
    unknown = failed && writeOp && dispatched;
    noEffect = failed && !unknown;
    assert !(applied && noEffect), "false rollback";
    assert !unknown || (writeOp && dispatched);
    if (failed && writeOp && dispatched) { assert unknown; }
    send this, eStart;
  }

  fun releaseIfReady() {
    if (delivered && (!dispatched || retired)) {
      assert !released && terminal;
      released = true;
      announce eReclaim;
    }
  }

  start state Active {
    entry (mutant: bool) {
      announce eAdmit;
      broken = mutant;
      if (broken) {
        // The mutant inspects only the then branch of a mismatched CAS.
        thenWrites = false;
        elseWrites = true;
        matched = false;
        writeOp = thenWrites;
      } else {
        thenWrites = $;
        elseWrites = $;
        matched = $;
        writeOp = thenWrites || elseWrites;
        new LocalFailure(this);
      }
      new DispatchRequest(this);
    }
    on eDispatch do {
      if (!terminal) {
        assert !dispatched;
        dispatched = true;
        send this, eApply;
      }
    }
    on eApply do {
      if (matched) { applied = thenWrites; }
      else { applied = elseWrites; }
      assert !(noEffect && applied), "false rollback";
      if (broken || $) { send this, eLostReply; }
      else { send this, eAck; }
    }
    on eAck do {
      retired = true;
      publish(false);
      releaseIfReady();
    }
    on eLostReply do {
      retired = true;
      publish(true);
      releaseIfReady();
    }
    on eCancel, eTick, eShutdown do { publish(true); }
    on eStart do {
      assert terminal && !delivered && !released;
      delivered = true;
      releaseIfReady();
    }
  }
}

machine DispatchRequest {
  start state Init { entry (op: machine) { send op, eDispatch; } }
}

machine LocalFailure {
  start state Init {
    entry (op: machine) {
      if ($) { send op, eTick; } else { send op, eCancel; }
      send op, eShutdown;
    }
  }
}

machine Certainty {
  start state Init { entry { new Mutation(false); } }
}
machine FalseRollback {
  start state Init { entry { new Mutation(true); } }
}

test tcCertainty [main=Certainty]: assert Progress in {Certainty, Mutation, DispatchRequest, LocalFailure};
test tcFalseRollback [main=FalseRollback]: {FalseRollback, Mutation, DispatchRequest, LocalFailure};
