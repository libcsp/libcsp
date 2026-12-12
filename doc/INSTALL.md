# How to install LibCSP

```{contents}
:depth: 3
```

CSP supports three build systems:

- [the Meson build system](https://mesonbuild.com/)
- [the Waf build system](https://waf.io/)
- [the CMake build system](https://cmake.org/)

## Using Meson

In order to compile CSP with `meson`, you
run the following commands:

```shell
meson setup builddir
cd builddir
ninja
```

You can use `meson configure` to change the
core options as well as compiler or project options.

## Using Waf

In order to compile CSP with `waf`, you
first need to configure the toolchain, what operating system to compile
for, the location of required libraries and whether to enable certain
optional features.

To configure CSP to build with the AVR32 toolchain for FreeRTOS and
output the compiled libcsp.a and header files to the install directory,
issue:

```shell
./waf configure --toolchain=avr32- --with-os=freertos --prefix=install
```

When compiling for FreeRTOS, the path to the FreeRTOS header files must
be specified with `--includes=PATH`.

A number of optional features can be enabled by from the configure
script.
`./waf configure --help` to list the
available configure options.

The CAN driver (based on socketcan) can be enabled by appending the
configure option `--enable-can-socketcan`.

To build and copy the library to the location specified with --prefix,
use:

```shell
./waf build install
```

## Using CMake

Make sure [Ninja](https://ninja-build.org/) is installed on your system first.
You can now run the following commands to compile CSP with `cmake`:

```shell
cmake -G Ninja -B builddir
cmake --build builddir
```

Please note that other build system generators might work as well, but `Ninja` is the officially
supported and tested build system when using CMake.
To install the compiled libcsp.so and header files to the install directory,
you run the following command:

```shell
cmake --install builddir
```

Please note that `sudo` might be required to install files into the default install directories.
By default, it will be installed in `/usr/local/lib` and `/usr/local/include`,
but if you wish to change it, you can specify `-DCMAKE_INSTALL_PREFIX=<path>`
during the build process, and it will be installed in `<path>/lib` and `<path>/include`.

To install only the libcsp.so runtime library,
use the following command:

```shell
cmake --install builddir --component runtime
```

### Building All Samples with CMake

if you want to build tools and samples, define `CSP_BUILD_SAMPLES=ON`
when you run `cmake`.

```shell
cmake -B builddir -DCSP_BUILD_SAMPLES=ON
```

### Cross Compiling for QNX with CMake

libcsp builds for QNX 8.0 with the `qcc` compiler from the QNX
Software Development Platform. Source the SDP environment script, then
point CMake at a toolchain file such as this one (`qnx-x86_64.cmake`;
use `aarch64le` in place of `x86_64` for 64 bit ARM targets):

```cmake
set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER qcc)
set(CMAKE_C_COMPILER_TARGET gcc_ntox86_64)
set(CMAKE_SYSROOT $ENV{QNX_TARGET})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# Keep pkg-config away from the libraries of the build host
set(ENV{PKG_CONFIG_PATH} "")
set(ENV{PKG_CONFIG_LIBDIR} "$ENV{QNX_TARGET}/x86_64/usr/lib/pkgconfig")
set(ENV{PKG_CONFIG_SYSROOT_DIR} "$ENV{QNX_TARGET}/x86_64")
```

```shell
source ~/qnx800/qnxsdp-env.sh
cmake -G Ninja -B builddir -DCMAKE_TOOLCHAIN_FILE=qnx-x86_64.cmake
cmake --build builddir
```

The loopback, UDP, KISS and ZeroMQ interfaces and the POSIX USART
driver are available on QNX. The SocketCAN and raw Ethernet drivers
are Linux only. Only CMake knows about QNX; Meson and Waf do not.

### Python Bindings with CMake

If you want to build Python bindings, define
`CSP_ENABLE_PYTHON3_BINDINGS=ON` when you run `cmake`. You also need
to enable the routing table (`CSP_USE_RTABLE`) when building the
Python bindings.

```shell
cmake -B builddir -DCSP_ENABLE_PYTHON3_BINDINGS=ON -DCSP_USE_RTABLE=ON
```

To use the bindings, you need to install them to a location where
Python searches by default or specify the path to Python:

```shell
PYTHONPATH=builddir python3 -c 'import libcsp_py3 as csp'
```

CMake installs the Python bindings only when
`CSP_PYTHON3_INSTALL_DIR` is set. The value is passed directly to
CMake's `install()` command. A relative path is interpreted relative to
`CMAKE_INSTALL_PREFIX`, while an absolute path is used verbatim.

For example, the following installs libcsp under `/usr/local` and its
Python bindings in the platform-module directory reported by Python:

```shell
python_install_dir=$(python3 -c 'import sysconfig; print(sysconfig.get_path("platlib"))')
cmake -G Ninja -B builddir \
    -DCSP_ENABLE_PYTHON3_BINDINGS=ON \
    -DCSP_USE_RTABLE=ON \
    -DCMAKE_INSTALL_PREFIX=/usr/local \
    -DCSP_PYTHON3_INSTALL_DIR="$python_install_dir"
cmake --build builddir
sudo cmake --install builddir
sudo ldconfig
```

This allows Python to select its versioned `site-packages` or
`dist-packages` directory. Packagers can instead provide the destination
required by their package layout.

To install into an activated Python virtual environment, use the
virtual environment as the CMake install prefix and determine its
platform-module directory with Python:

```shell
python_install_dir=$(python -c 'import os, sys, sysconfig; print(os.path.relpath(sysconfig.get_path("platlib"), sys.prefix))')
cmake -G Ninja -B builddir \
    -DCSP_ENABLE_PYTHON3_BINDINGS=ON \
    -DCSP_USE_RTABLE=ON \
    -DCMAKE_INSTALL_PREFIX="$VIRTUAL_ENV" \
    -DCSP_PYTHON3_INSTALL_DIR="$python_install_dir" \
    '-DCMAKE_INSTALL_RPATH=$ORIGIN/../..'
cmake --build builddir
cmake --install builddir --component runtime
```

The install RPATH in this example allows the Python module to load the
`libcsp.so` installed in the virtual environment's `lib` directory. It
applies only to this build configuration and does not change libcsp's
default RPATH policy.

## Selecting a USART driver

CMake and Meson default to the `linux` USART driver on Linux.
CMake defaults to `posix` on Cygwin. Waf builds a USART driver only
when you select one with `--with-driver-usart`.

- `linux` uses `termios2` to configure arbitrary baud rates, subject to
  hardware and kernel driver support.
- `posix` uses POSIX `termios` and supports a fixed set of baud rates.

Linux on PowerPC does not provide `termios2`. Select `posix` when building
for PowerPC to avoid compilation errors in the `linux` driver.

For CMake, set `CSP_DRIVER_USART`:

```shell
cmake -G Ninja -B builddir -DCSP_DRIVER_USART=posix
cmake --build builddir
```

For Meson, set `driver_usart`:

```shell
meson setup builddir -Ddriver_usart=posix
meson compile -C builddir
```

For an existing Meson build directory, use
`meson configure builddir -Ddriver_usart=posix` before rebuilding.

For Waf, set `--with-driver-usart`:

```shell
./waf configure --with-driver-usart=posix
./waf build
```

Use `linux` instead of `posix` to select the `termios2` driver on
architectures that provide `termios2`.

## Reproducible Builds

libcsp supports Reproducible Builds. To enable it, set
`CSP_REPRODUCIBLE_BUILDS` to `1`.

Please note that, when reproducible builds are enabled,
`CSP_CMP_IDENT` does not return the compilation date and time.

When reproducible builds are enabled, both the BuildID and hash values
of generated binaries remain consistent for each build. Our
reproducible builds also support building in different directories.
Thus, different users should generate precisely the same binaries,
given the same source code and build environment.

You can learn more about reproducible builds at
https://reproducible-builds.org/.

Use the following commands for each build system:

### Waf

```shell
./waf configure --enable-reproducible-builds
```

### Meson

```shell
meson setup builddir . -Denable_reproducible_builds=true
```

### CMake

```shell
cmake -G Ninja -B builddir -DCSP_REPRODUCIBLE_BUILDS=ON
```

Note: By default, CMake embeds the build directory in the binaries,
resulting in non-deterministic builds. To address this, use
`CMAKE_BUILD_RPATH_USE_ORIGIN=ON` or `CMAKE_SKIP_RPATH=ON` as follows:

```shell
cmake -G Ninja -B builddir -DCSP_REPRODUCIBLE_BUILDS=ON -DCMAKE_BUILD_RPATH_USE_ORIGIN=ON
```

See [Reproducible Builds site][1] or [CMake document][2] for more details.

[1]: https://reproducible-builds.org/docs/deterministic-build-systems/
[2]: https://cmake.org/cmake/help/latest/prop_tgt/BUILD_RPATH.html
