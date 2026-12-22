"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::flat_set move (#802)
MUTANT = {
    "name": "flat_set_move_throw_keeps_source",
    "file": "include/metl/flat_set.hpp",
    "why": "A move that throws part-way leaves moved-from elements in the source, which "
           "are no longer where their value belongs.",
    "kills": "ctest:throwing_element",
    "old": """        append_sorted_from(other);
      } catch (...) {
        other.discard();
""",
    "new": """        append_sorted_from(other);
      } catch (...) {
""",
}
