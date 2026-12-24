"""Conan recipe for metl.

Header-only, so there is nothing to build and nothing to link -- `package_id`
is cleared and the package is a plain header drop. What the recipe still has to
get right is the *contract*: C++17 is a hard requirement (the library is built
out of `if constexpr`, fold expressions and inline variables, so a C++14
consumer fails deep inside a header rather than at configure time), and the
consumer needs the same `metl::metl` target it would get from
`find_package(metl)`, so switching between Conan and a plain install does not
change the CMake a project writes.

Local check:
    conan create . --build=missing
"""

import os

from conan import ConanFile
from conan.tools.build import check_min_cppstd
from conan.tools.files import copy, load
from conan.tools.layout import basic_layout

required_conan_version = ">=2.0"


class MetlConan(ConanFile):
    name = "metl"
    description = "Modern Embedded Template Library: header-only C++17 containers and vocabulary types with no heap, no exceptions and no RTTI"
    license = "Apache-2.0"
    url = "https://github.com/hawk90/metl"
    homepage = "https://github.com/hawk90/metl"
    topics = ("embedded", "header-only", "no-exceptions", "no-heap", "cpp17", "deterministic")

    package_type = "header-library"
    settings = "os", "arch", "compiler", "build_type"
    no_copy_source = True

    # The project's hardening level, as METL_HARDENING_LEVEL is in the CMake
    # build: 0 (NONE), 1 (FAST), 2 (DEBUG); None leaves it to each target. The
    # headers are the same either way, so package_id() ignores it.
    options = {"hardening_level": [None, 0, 1, 2]}
    default_options = {"hardening_level": None}

    exports_sources = "include/*", "LICENSE", "CMakeLists.txt"

    def set_version(self):
        # Single source of truth: the version lives in CMakeLists.txt, and
        # release.yml already refuses to publish a tag that disagrees with it.
        # Reading it here means the recipe cannot drift into a third answer.
        if self.version:
            return
        text = load(self, os.path.join(self.recipe_folder, "CMakeLists.txt"))
        for line in text.splitlines():
            stripped = line.strip()
            if stripped.startswith("VERSION "):
                self.version = stripped.split()[1]
                return
        raise RuntimeError("could not find project(VERSION ...) in CMakeLists.txt")

    def layout(self):
        basic_layout(self, src_folder=".")

    def package_id(self):
        self.info.clear()

    def validate(self):
        # Fail here rather than 400 lines into a header.
        check_min_cppstd(self, 17)

    def package(self):
        copy(self, "LICENSE", self.source_folder, os.path.join(self.package_folder, "licenses"))
        copy(
            self,
            "*.hpp",
            os.path.join(self.source_folder, "include"),
            os.path.join(self.package_folder, "include"),
        )

    def package_info(self):
        self.cpp_info.bindirs = []
        self.cpp_info.libdirs = []

        # Match what `find_package(metl)` provides from the CMake install, so a
        # consumer writes `metl::metl` regardless of how it got the library.
        self.cpp_info.set_property("cmake_file_name", "metl")
        self.cpp_info.set_property("cmake_target_name", "metl::metl")

        # Semantic Versioning from 1.0.0: a request for 1.x is satisfied by any
        # later 1.y, never by a new major.
        self.cpp_info.set_property("cmake_config_version_compat", "SameMajorVersion")
        if self.options.hardening_level != None:  # noqa: E711 -- Conan's option object, not None itself
            self.cpp_info.defines = [f"METL_PROJECT_HARDENING={self.options.hardening_level}"]
