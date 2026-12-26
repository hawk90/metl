"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "mpmc_consumer_lost_claim_gives_up",
    "file": "include/metl/mpmc_queue.hpp",
    "why": "a consumer whose claim loses to another consumer reports the queue empty instead of retrying, so a pop fails on a queue with elements.",
    "kills": "ctest:mpmc_queue_retry",
    "old": """        if (dequeue_pos_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
          break;
        }
""",
    "new": """        if (dequeue_pos_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
          break;
        }
        return false;
""",
}
