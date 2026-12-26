"""What some public headers are, once, for the checks that treat them alike. Not a checker.

A header is here for what it is, not for what a check should skip: a reason that
belongs to one rule stays with that rule's script (#895).
"""

# Macros, tags and traits that the other headers build on: nothing a user calls
# or holds for its own sake.
SUPPORT = {
    "assert.hpp": "assertion macros and their handler setters, one load and one store each",
    "attributes.hpp": "attribute macros",
    "compiler.hpp": "compiler and architecture detection macros",
    "config.hpp": "configuration macros and constants",
    "in_place.hpp": "empty tag types",
    "metl.hpp": "the umbrella: it only includes the others",
    "optimization.hpp": "branch and inline hint macros",
    "type_traits.hpp": "remove_cvref_t, and storage_for, raw storage whose size is its T's",
}

# Functions, static members or stateless function objects: no object holds anything.
FUNCTIONS = {
    "bit.hpp": "functions on integers",
    "bitfield.hpp": "static functions on integers",
    "endian.hpp": "functions on integers",
    "format.hpp": "functions writing characters to a caller's buffer",
    "hash.hpp": "stateless hash function objects",
    "register_access.hpp": "volatile access functions and barriers",
    "wait.hpp": "CPU hint functions",
}
