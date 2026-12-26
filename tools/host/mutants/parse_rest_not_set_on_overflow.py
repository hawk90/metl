"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "parse_rest_not_set_on_overflow",
    "file": "include/metl/parse.hpp",
    "why": "an out_of_range number leaves rest where it was.",
    "kills": "ctest:parse_test",
    "old": """  rest = text.subspan(run.consumed);
  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }
  return parsed<T>{static_cast<T>(run.value), text.subspan(run.consumed)};
}

/// @brief Read an unsigned decimal number""",
    "new": """  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }
  rest = text.subspan(run.consumed);
  return parsed<T>{static_cast<T>(run.value), text.subspan(run.consumed)};
}

/// @brief Read an unsigned decimal number""",
}
