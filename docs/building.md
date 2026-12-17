# Building WorldChunks

Build each platform against the pinned Endstone 0.11.18 SDK. The native adapter
also checks the BDS and Endstone runtime binaries at startup; a successful build
does not make another server version compatible.

## Linux x86-64

Release builds run in the pinned
`ghcr.io/endstonemc/manylinux_2_31_x86_64_clang20` image recorded in
`compatibility/linux-build-baseline.json`. This matches Endstone's own glibc
2.31 baseline. Building on a newer distribution can silently introduce newer
glibc requirements, including the C23 symbols that prevented 0.5.0 from loading
in older hosting containers.

`scripts/ci_linux_portable.sh` builds all native dependencies from source,
audits both ELF libraries and runs native/SDK qualification inside that image.
CI then tests the same files on Ubuntu 24.04. The publisher requires both
runtime reports and the SHA-256-bound ABI audit. Never relabel a wheel to lower
its glibc requirement; rebuild its native libraries on the older baseline.

Install Clang 20 with libc++/libc++abi 20, CMake 3.29 or newer, Ninja, Python 3.14,
Conan 2, Git, Perl, and the usual C/C++ build tools. Endstone plugins use libc++.
Then run:

```sh
bash scripts/build.sh
```

The script exports the bundled funchook recipe, installs locked dependencies,
fetches the pinned SDK, and writes both `.so` files to `build/`. If a checkout
exists at `research/endstone`, it is used as the SDK source instead.

## Windows x86-64

Install Visual Studio C++ Build Tools with the v144 runtime toolset and Windows SDK,
LLVM 20 (including clang-cl and lld-link), Python 3.14, CMake, Ninja, and Conan 2.
From an x64 developer PowerShell with those tools on PATH:

```powershell
./scripts/build.ps1
```

Both build scripts also build the deterministic policy/configuration tests. Run
`ctest --test-dir build-windows --output-on-failure` (Windows) or
`ctest --test-dir build --output-on-failure` (Linux) after compiling. Direct CMake
users can enable them with `-DWORLDCHUNKS_BUILD_POLICY_TESTS=ON`.

The DLLs are written to `build-windows/`. Use the release runtime (`/MD`); the
adapter shares C++ ownership objects with BDS and must match its ABI.

## Wheels and release archives

Build the native binaries first, then run:

```sh
python scripts/build_wheel.py linux_x86_64
python scripts/build_wheel.py win_amd64
python scripts/build_wheel.py sdk
python scripts/package.py
python scripts/check_release.py
```

Each wheel contains both native plugins and a small Endstone loader. The wheel
loads its private binaries during startup; settings stay under
`plugins/worldchunks` and `plugins/worldchunks_optimizer`. Install one format
per server. Remove the previous wheel before copying an updated one.

Release artifacts go in `dist/`. BDS archives, worlds, runtime binaries, raw logs,
local tooling, and downloaded research repositories are excluded.

## Tests

Build the Python SDK wheel with `python scripts/build_wheel.py sdk`; the platform
bundle builders also include that Python module. Build and test all native
targets with the supplied platform build scripts and `ctest --test-dir build`
(or `build-windows`). Test-only SDK probe binaries are excluded from releases.
`tests/qualify_runtime.py` takes `--build-dir`, `--wheel`, `--sdk-wheel`,
`--server` (a new empty directory) and `--output` for raw/bundle qualification.

See [validation](validation.md) for the live checks and their limits. The pure
policy test can be compiled with any C++20 compiler:

```sh
clang++ -std=c++20 -Iinclude tests/optimizer_policy.cpp -o optimizer_policy
./optimizer_policy
```

`scripts/lab_server.py` runs a disposable flat server. On Linux it uses
`/opt/worldchunks-server`; on Windows it uses `lab/windows-server`. Place the
matching supplied server ZIP in the project root and launch the script using a
Python 3.14 environment with `endstone==0.11.18`. Add `--wheel` to test a wheel
installation. Linux test ports are 19142/19144; Windows ports are 19152/19154.
These are separate from the normal Bedrock ports.

The live scripts write commands to the lab console file. For Windows, set
`WORLDCHUNKS_LAB_PLATFORM=windows` before running them. Never point these tests at
a production world: they change blocks, ticking areas, and chunk policy.

The offline inspection tools require `capstone` and `pyelftools` for ELF, or
`capstone` and `pefile` for PE. For example:

```sh
python scripts/inspect_pe.py path/to/bedrock_server.exe 0x38dd630
python scripts/inspect_native.py path/to/bedrock_server
```

These tools inspect local binaries; they do not install hooks or establish
compatibility with untested server builds.
