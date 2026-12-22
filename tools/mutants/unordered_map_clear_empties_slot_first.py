"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_map clear (#801)
MUTANT = {
    "name": "unordered_map_clear_empties_slot_first",
    "file": "include/metl/static_unordered_map.hpp",
    "why": "clear() marks a slot empty before its element's destructor runs, which cuts "
           "the probe run of the elements still in the table.",
    "kills": "ctest:removal_reentrancy",
    "old": """        destroy_at(i);
      }
    }
    tombstone_.reset();""",
    "new": """        set_state(i, slot_state::empty);
        --key_equal_size_.value;
        slot_value(i)->~value_type();
      }
    }
    tombstone_.reset();""",
}
