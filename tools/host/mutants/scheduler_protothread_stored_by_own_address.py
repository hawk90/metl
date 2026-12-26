"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "scheduler_protothread_stored_by_own_address",
    "file": "include/metl/coro/scheduler.hpp",
    "why": "attach_protothread stores the object's own address while detach "
           "looks for the protothread subobject, so a task whose protothread "
           "base is not first is never found and keeps running after detach.",
    "kills": "ctest:coro_scheduler_test",
    "old": "      return static_cast<void*>(detail::addressof(static_cast<protothread&>(t)));",
    "new": "      return static_cast<void*>(detail::addressof(t));",
}
