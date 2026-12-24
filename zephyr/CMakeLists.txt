# CMake hook for the metl Zephyr module.
#
# metl is header-only: there are no .c/.cpp sources to add to the RTOS image.
# When CONFIG_METL is enabled we add metl's public include/ directory to the
# Zephyr build, so applications (and any Zephyr libraries) can
# `#include <metl/...>`, and define the hardening level chosen in Kconfig.
#
# ZEPHYR_CURRENT_MODULE_DIR is set by Zephyr to this module's root (the parent
# of this zephyr/ directory), i.e. the metl repository root — so the headers
# live at ${ZEPHYR_CURRENT_MODULE_DIR}/include.

if(CONFIG_METL)
  zephyr_include_directories(${ZEPHYR_CURRENT_MODULE_DIR}/include)

  # One hardening level for the whole image; <metl/detail/abi.hpp> refuses a
  # source file that asks for another.
  if(CONFIG_METL_HARDENING_NONE)
    zephyr_compile_definitions(METL_PROJECT_HARDENING=0)
  elseif(CONFIG_METL_HARDENING_FAST)
    zephyr_compile_definitions(METL_PROJECT_HARDENING=1)
  elseif(CONFIG_METL_HARDENING_DEBUG)
    zephyr_compile_definitions(METL_PROJECT_HARDENING=2)
  endif()
endif()
