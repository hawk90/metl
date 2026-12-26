"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "destroy_layer_destroys_nothing",
    "file": "include/metl/detail/destroy_layer.hpp",
    "why": "a container that dies leaves its elements undestroyed (#271).",
    "kills": "ctest:container_destructor",
    "old": "~destroy_layer() { this->clear(); }",
    "new": "~destroy_layer() {}",
}
