// Single mutation. Dispatch and local failure race. The server may still
// commit after the caller observes a timeout or cancellation.
event eApply;
event eAck;
event eLostReply;

machine Mutation {
  var dispatched: bool;
  var terminal: bool;
  var applied: bool;
  var noEffect: bool;
  var broken: bool;

  start state Active {
    entry (mutant: bool) {
      broken = mutant;
      new DispatchRequest(this);
      if (!broken) { new LocalFailure(this); }
    }
    on eDispatch do {
      if (!terminal) {
        assert !dispatched;
        dispatched = true;
        send this, eApply;
      }
    }
    on eApply do {
      applied = true;
      assert !noEffect, "false rollback";
      if (broken || $) { send this, eLostReply; }
      else { send this, eAck; }
    }
    on eAck do {
      assert applied;
      if (!terminal) { terminal = true; }
    }
    on eCancel, eTick, eLostReply do {
      if (!terminal) {
        terminal = true;
        noEffect = broken || !dispatched;
        assert !(applied && noEffect), "false rollback";
      }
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
    }
  }
}

machine Certainty {
  start state Init { entry { new Mutation(false); } }
}
machine FalseRollback {
  start state Init { entry { new Mutation(true); } }
}

test tcCertainty [main=Certainty]: {Certainty, Mutation, DispatchRequest, LocalFailure};
test tcFalseRollback [main=FalseRollback]: {FalseRollback, Mutation, DispatchRequest, LocalFailure};
