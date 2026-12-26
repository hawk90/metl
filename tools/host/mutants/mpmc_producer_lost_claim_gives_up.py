"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "mpmc_producer_lost_claim_gives_up",
    "file": "include/metl/mpmc_queue.hpp",
    "why": "a producer whose claim loses to another producer reports the queue full instead of retrying, so a push fails on a queue with free slots.",
    "kills": "ctest:mpmc_queue_retry",
    "old": """        // Lost the race: `pos` was refreshed by the failed exchange, retry.
""",
    "new": """        return false;
""",
}
