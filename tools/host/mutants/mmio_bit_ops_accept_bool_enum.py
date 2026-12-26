"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "mmio_bit_ops_accept_bool_enum",
    "file": "include/metl/mmio.hpp",
    "why": "mmio_has_bits_v tests the enum instead of its underlying type, so a "
           "bool-backed enum register compiles and clear_bits leaves it at 1 (#576).",
    "kills": "tool:tools/host/check_compile_fail.py --cxx clang++",
    "old": "                                        !std::is_same_v<std::remove_cv_t<mmio_bits_t<T>>, bool>;",
    "new": "                                        !std::is_same_v<std::remove_cv_t<T>, bool>;",
}
