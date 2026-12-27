"""Check local Client ownership transitions. Requires z3-solver 4.13.3.0."""
from z3 import And, Ints, Not, Solver, sat, unsat

# Track one arbitrary implementation object. Each input is an indicator:
# source and destination are distinct slots, other counts all untouched
# owners. released counts destructions. An object enters the model at birth.
src, dst, other, released = Ints("src dst other released")


def invariant(a, b, c, d):
    return And(a >= 0, b >= 0, c >= 0, d >= 0, a + b + c + d == 1)


def check(name, premise, postcondition, expected=unsat):
    solver = Solver()
    solver.add(premise, Not(postcondition))
    result = solver.check()
    if result != expected:
        raise RuntimeError(f"{name}: unexpected {result}")
    print(name, result)
    if result == sat:
        print("counterexample", solver.model())


valid = invariant(src, dst, other, released)
check("construct", True, invariant(1, 0, 0, 0))
check("move construct", And(valid, dst == 0), invariant(0, src, other, released))
check("move assign", valid, invariant(0, src, other, released + dst))
check("self move", valid, invariant(src, dst, other, released))
check("close or destroy", valid, invariant(0, dst, other, released + src))
check("close twice", valid, invariant(0, dst, other, released + src + 0))
check("last owner destroyed", And(valid, dst == 0, other == 0), released + src == 1)

# Deliberately incorrect transitions must admit counterexamples.
check("copy instead of move", valid, invariant(src, src, other, released + dst), sat)
check("forget overwritten object", valid, invariant(0, src, other, released), sat)


# A monitor transition is atomic while holding the mutex. OnDone publishes
# status, sets the predicate and notifies before releasing the lock.
# Explore both entry orders and the spurious-wakeup cycle. Assume exactly
# one OnDone, one waiter and eventual scheduling of enabled transitions.
def explore(notify_after_unlock=False):
    todo = [("initial", "pending")]
    seen = set()
    while todo:
        waiter, callback = todo.pop()
        if (waiter, callback) in seen:
            continue
        seen.add((waiter, callback))
        if waiter == "returned":
            if callback != "finished":
                raise RuntimeError("waiter can destroy storage before notification")
            continue
        if callback == "pending":
            stage = "publishing" if notify_after_unlock else "finished"
            todo.append(("awake" if waiter == "asleep" and not notify_after_unlock
                         else waiter, stage))
        elif callback == "publishing":
            todo.append(("awake" if waiter == "asleep" else waiter, "finished"))
        if waiter == "asleep":
            if callback == "finished":
                raise RuntimeError("notification lost")
            todo.append(("awake", callback))  # spurious wakeup
        else:
            todo.append(("asleep" if callback == "pending" else "returned", callback))
    return len(seen)


print("completion monitor states", explore())
try:
    explore(notify_after_unlock=True)
except RuntimeError as error:
    print("negative control", error)
else:
    raise RuntimeError("missing late-notification counterexample")
