"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_set move (#802)
MUTANT = {
    "name": "unordered_set_move_throw_keeps_source",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "A move that throws part-way leaves moved-from elements in the source, which "
           "are no longer where their value belongs.",
    "kills": "ctest:throwing_element",
    "old": """        insert_elements_of(other);
      } catch (...) {
        other.discard();
""",
    "new": """        insert_elements_of(other);
      } catch (...) {
""",
}
