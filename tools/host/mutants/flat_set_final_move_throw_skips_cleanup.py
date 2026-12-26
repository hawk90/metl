"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_final_move_throw_skips_cleanup",
    "file": "include/metl/flat_set.hpp",
    "why": "a throw moving the entry into the gap leaves a dead slot inside "
           "size_: the destructor destroys it and leaks the last element.",
    "kills": "ctest:throwing_element",
    "old": """      } catch (...) {
        discard(table_.comp_size.value + 1, index);
        throw;
      }""",
    "new": """      } catch (...) {
        throw;
      }""",
}
