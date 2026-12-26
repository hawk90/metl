"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "deadline_scheduler_signed_difference",
    "file": "include/metl/coro/deadline_scheduler.hpp",
    "why": 'deadlines are compared by signed difference, which the header refuses: it is no ordering (#757).',
    "kills": "ctest:coro_deadline_scheduler",
    "old": """!(now < queue_.top().deadline)""",
    "new": """static_cast<std::int32_t>(static_cast<std::uint32_t>(now - queue_.top().deadline)) >= 0""",
}
