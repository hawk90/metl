"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "crc_char_array_reads_past_extent",
    "file": "include/metl/detail/crc.hpp",
    "why": "the char-array scan loses its bound, so an unterminated buffer is "
           "checksummed past its end, into whatever follows it.",
    "kills": "ctest:crc32_test",
    "old": "  while (length < N && text[length] != '\\0') {",
    "new": "  while (text[length] != '\\0') {",
}
