# ESP-IDF component registration for metl.
#
# metl is a header-only C++17 library: there are no .c/.cpp sources to compile
# into the firmware image, so this component registers an include directory and
# the hardening level chosen in Kconfig. Any IDF component (or the app's `main`)
# that declares `REQUIRES metl` (or `PRIV_REQUIRES metl`) then gets metl's
# public `include/` on its header search path and can `#include <metl/...>`.
#
# Layout follows the standard ESP-IDF "Build System / Components" convention:
#   <component-root>/CMakeLists.txt      (this file — calls idf_component_register)
#   <component-root>/idf_component.yml   (component-manager manifest)
#   <component-root>/Kconfig             (the hardening level)
# metl's headers live two levels up, at the repository root's include/ dir:
#   components/metl/CMakeLists.txt  ->  ../../include/metl/*.hpp
#
# INCLUDE_DIRS with no SRCS is the idiomatic way to register a header-only
# (INTERFACE-style) IDF component. See:
#   https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/build-system.html
idf_component_register(INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../include")

# One hardening level (Kconfig, "METL") for every component that requires metl;
# <metl/detail/abi.hpp> refuses a source file that asks for another.
if(CONFIG_METL_HARDENING_NONE)
  target_compile_definitions(${COMPONENT_LIB} INTERFACE METL_PROJECT_HARDENING=0)
elseif(CONFIG_METL_HARDENING_FAST)
  target_compile_definitions(${COMPONENT_LIB} INTERFACE METL_PROJECT_HARDENING=1)
elseif(CONFIG_METL_HARDENING_DEBUG)
  target_compile_definitions(${COMPONENT_LIB} INTERFACE METL_PROJECT_HARDENING=2)
endif()
