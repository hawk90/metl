"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "mpmc_queue_claims_before_throwing_copy",
    "file": "include/metl/mpmc_queue.hpp",
    "why": "a copy that can throw runs after the ticket is claimed, so a throw "
           "leaves a slot that is never published and stalls the queue.",
    "kills": "ctest:queue_copy_sweep",
    "old": """      T value(std::forward<Args>(args)...);
      return try_claim_and_construct(static_cast<T&&>(value));
""",
    "new": """      return try_claim_and_construct(std::forward<Args>(args)...);
""",
}
