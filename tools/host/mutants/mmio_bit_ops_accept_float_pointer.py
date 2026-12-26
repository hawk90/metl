"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "mmio_bit_ops_accept_float_pointer",
    "file": "include/metl/mmio.hpp",
    "why": "mmio_has_bits_v drops its integer test, so a float or pointer register "
           "reaches the bit helpers and fails on an operator inside the header "
           "instead of the static_assert that names the problem (#754).",
    "kills": "tool:tools/host/check_compile_fail.py --cxx clang++",
    "old": "inline constexpr bool mmio_has_bits_v = std::is_integral_v<std::remove_cv_t<mmio_bits_t<T>>> &&\n",
    "new": "inline constexpr bool mmio_has_bits_v = true &&\n",
}
