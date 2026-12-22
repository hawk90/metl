"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::fixed_priority_queue move (#802)
MUTANT = {
    "name": "priority_queue_move_throw_keeps_source",
    "file": "include/metl/fixed_priority_queue.hpp",
    "why": "A move that throws part-way leaves moved-from elements in the source, which "
           "are no longer where their value belongs.",
    "kills": "ctest:throwing_element",
    "old": """        } catch (...) {
          other.discard();
""",
    "new": """        } catch (...) {
""",
}
