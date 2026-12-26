"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "format_uint_exact_buffer_refused",
    "file": "include/metl/format.hpp",
    "why": 'a buffer exactly as long as the digits is refused: the size check is off by one (#770).',
    "kills": "ctest:format_test",
    "old": '  if (count > out.size()) {\n    return out.first(std::size_t{0});\n  }\n  detail::write_decimal(out, count, magnitude);\n  return out.first(count);\n}\n\n/// @brief Write @p value as decimal into @p out.',
    "new": '  if (count >= out.size()) {\n    return out.first(std::size_t{0});\n  }\n  detail::write_decimal(out, count, magnitude);\n  return out.first(count);\n}\n\n/// @brief Write @p value as decimal into @p out.',
}
