"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "intrusive_list_accepts_an_erased_position",
    "file": "include/metl/intrusive_list.hpp",
    "why": 'erase and insert accept a position whose element is in no list (#757).',
    "kills": "ctest:intrusive_list",
    "old": """    return pos.node_ != nullptr && pos.node_->owner == this;""",
    "new": """    return pos.node_ != nullptr && (pos.node_->owner == this || pos.node_->owner == nullptr);""",
}
