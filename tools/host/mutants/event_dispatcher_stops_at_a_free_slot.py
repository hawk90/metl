"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "event_dispatcher_stops_at_a_free_slot",
    "file": "include/metl/event_dispatcher.hpp",
    "why": "dispatch stops at the first free slot, so a listener that unsubscribes "
           "an earlier or later one keeps the event from those behind it.",
    "kills": "ctest:event_dispatcher_sweep",
    "old": """      if (id != 0 && id < first_unheard) {
        slots_[i].listener(args...);
      }
""",
    "new": """      if (id == 0) {
        break;
      }
      if (id < first_unheard) {
        slots_[i].listener(args...);
      }
""",
}
