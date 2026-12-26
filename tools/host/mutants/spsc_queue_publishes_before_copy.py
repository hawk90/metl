"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "spsc_queue_publishes_before_copy",
    "file": "include/metl/spsc_queue.hpp",
    "why": "the slot is published before the element is built in it, so a copy that "
           "throws leaves an element that never existed in the queue.",
    "kills": "ctest:queue_copy_sweep",
    "old": """    ::new (slot(tail).addr()) T(std::forward<Args>(args)...);
    tail_.store(next, std::memory_order_release);
""",
    "new": """    tail_.store(next, std::memory_order_release);
    ::new (slot(tail).addr()) T(std::forward<Args>(args)...);
""",
}
