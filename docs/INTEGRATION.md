# Integrating METL

How to add METL to a build. It is header-only, so every route only puts
`include/` on the include path.

## CMake integration

METL is header-only: there is nothing to link. Three ways to get the
`metl::metl` target:

```cmake
# 1. A copy or git submodule in your tree
add_subdirectory(third_party/metl)

# 2. Fetched at configure time; pin a tag
include(FetchContent)
FetchContent_Declare(metl
  GIT_REPOSITORY https://github.com/hawk90/metl.git
  GIT_TAG        v2.0.0-rc.1)
FetchContent_MakeAvailable(metl)

# 3. Installed: cmake -B build && cmake --install build --prefix <dir>
find_package(metl CONFIG REQUIRED)
```

Then, whichever you chose:

```cmake
add_executable(app main.cpp)
target_link_libraries(app PRIVATE metl::metl)
```

## Hardening level

Which precondition checks METL compiles in is one decision for the whole
program: `0` (none but the always-on ones), `1` (fast, the default) or `2`
(debug). Set it where the build is configured, not per target:

| Build | Setting |
| --- | --- |
| CMake | `set(METL_HARDENING_LEVEL 2)` before `find_package(metl)` or `add_subdirectory`, or `-DMETL_HARDENING_LEVEL=2` |
| Zephyr | `CONFIG_METL_HARDENING_DEBUG=y` in `prj.conf` (or `_FAST`, `_NONE`) |
| ESP-IDF | `idf.py menuconfig`, "METL"; or `CONFIG_METL_HARDENING_DEBUG=y` in `sdkconfig.defaults` |
| Conan | `-o "metl/*:hardening_level=2"` |
| Anything else | `-DMETL_PROJECT_HARDENING=2` for every file |

Everything that uses METL then gets that level, and a target that defines
`METL_HARDENING` to another value does not compile. Installing METL with
`-DMETL_HARDENING_LEVEL=2` records the level in the package, for an SDK whose
libraries were built with it.

Without this setting each target may define `METL_HARDENING` itself. The linker
then catches a disagreement only where a function takes a METL type, not where
it only returns one.

## Conan

```bash
conan create .            # from a checkout
```

The recipe exports the same `metl::metl` target as the CMake install, so the
consumer side is identical either way, and it rejects a pre-C++17 profile at
configure time rather than failing inside a header. `test_package/` builds
against the packaged headers on every CI run.

## Single-header build

`tools/host/amalgamate.py` flattens the stable public headers (the umbrella
`metl/metl.hpp`) into one file:

```bash
python3 tools/host/amalgamate.py -o metl-single.hpp
```

```cpp
#include "metl-single.hpp"
```

It is generated from the real headers rather than maintained alongside them, so
it cannot drift — and it is not a reduced subset: CI redirects every
`metl/*.hpp` at the amalgamated file and runs the **whole test suite** through
it. That file is attached to each GitHub Release; the `amalgamation` job builds
it for every pull request that changes more than Markdown.

## Zephyr

METL ships as a header-only [Zephyr module](https://docs.zephyrproject.org/latest/develop/modules.html).
The module manifest (`zephyr/module.yml`) plus a tiny CMake/Kconfig shim
(`zephyr/CMakeLists.txt`, `zephyr/Kconfig`) expose METL's `include/` directory
to Zephyr applications — no sources are compiled into the RTOS image
(interface-only module).

Enable it from an application's `prj.conf`:

```conf
CONFIG_CPP=y
CONFIG_STD_CPP17=y
CONFIG_METL=y
# metl is exception-free / RTTI-free; keep both OFF (Zephyr default).
CONFIG_CPP_EXCEPTIONS=n
CONFIG_CPP_RTTI=n
```

Point Zephyr at this checkout as an extra module and build the bundled sample
([`examples/zephyr/metl_hello`](../examples/zephyr/metl_hello)):

```sh
# From an initialized Zephyr workspace (west + Zephyr SDK):
west build -b qemu_cortex_m3 examples/zephyr/metl_hello \
  -- -DEXTRA_ZEPHYR_MODULES=/abs/path/to/metl

# Build and RUN on QEMU, asserting the sample's success sentinel:
west twister -p qemu_cortex_m3 -T examples/zephyr/metl_hello \
  -x=EXTRA_ZEPHYR_MODULES=/abs/path/to/metl
```

Alternatively, add METL to your workspace's `west.yml` manifest so `west update`
fetches it and it is discovered as a module automatically. Application code then
just includes the headers:

```cpp
#include <zephyr/kernel.h>
#include <metl/fixed_vector.hpp>
#include <metl/expected.hpp>

int main(void) {
    metl::fixed_vector<int, 8> v;
    v.push_back(42);
    printk("metl on Zephyr: %d\n", v[0]);
    return 0;
}
```

> C++ standard library note: the sample uses `CONFIG_REQUIRES_FULL_LIBCPP=y` as
> a low-risk default. METL is freestanding-friendly, so the minimal libc may
> also work for headers that don't pull in `<functional>` — see the comments in
> [`examples/zephyr/metl_hello/prj.conf`](../examples/zephyr/metl_hello/prj.conf).

## ESP-IDF (ESP32)

METL ships as a header-only
[ESP-IDF component](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/build-system.html).
A component shim (`components/metl/CMakeLists.txt`) registers METL's `include/`
directory via `idf_component_register(INCLUDE_DIRS ...)` with no sources
(header-only), and an `idf_component.yml` manifest makes it consumable by the
IDF Component Manager. Any component that declares `REQUIRES metl` can then
`#include <metl/...>`.

Build the bundled sample
([`examples/esp-idf/metl_hello`](../examples/esp-idf/metl_hello)) — its top-level
`CMakeLists.txt` adds this repo's `components/` directory via
`EXTRA_COMPONENT_DIRS`, and `main/` declares `REQUIRES metl`:

```sh
# From an ESP-IDF environment (idf.py on PATH, IDF_PATH set):
cd examples/esp-idf/metl_hello
idf.py set-target esp32       # or esp32c3 (RISC-V), esp32s3, ...
idf.py build
```

Application code just includes the headers; ESP-IDF compiles `.cpp` as C++17
or later by default and calls `app_main()` (which needs C linkage):

```cpp
#include <cstdio>
#include <metl/fixed_vector.hpp>
#include <metl/expected.hpp>

extern "C" void app_main(void) {
    metl::fixed_vector<int, 8> v;
    v.push_back(42);
    std::printf("metl on ESP-IDF: %d\n", v[0]);
}
```

To consume METL from your own IDF project without vendoring it, point
`EXTRA_COMPONENT_DIRS` at this checkout's `components/` directory, or add a local
`path:` dependency on `components/metl` in your `main/idf_component.yml`.

> The `esp-idf` CI job builds the sample for `esp32` and `esp32c3` in the
> official Espressif Docker image, and is **blocking**.
