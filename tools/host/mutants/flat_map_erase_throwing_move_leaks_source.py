"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_map_erase_throwing_move_leaks_source",
    "file": "include/metl/detail/erase_relocating.hpp",
    "why": "without exceptions, erasing with an element whose move may throw never destroys the moved-from elements.",
    "kills": "qemu:cortex-m3:containers/flat_map_test.cpp",
    "old": """        ::new (storage.slot(dead)) T(static_cast<T&&>(storage.data()[dead + 1]));
        storage.data()[dead + 1].~T();
""",
    "new": """        ::new (storage.slot(dead)) T(static_cast<T&&>(storage.data()[dead + 1]));
""",
}
