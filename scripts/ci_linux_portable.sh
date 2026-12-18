#!/usr/bin/env bash
# Run only inside the pinned Endstone manylinux container, with /workspace bound.
set -euo pipefail
export PATH=/opt/python/cp314-cp314/bin:/opt/clang/bin:$PATH
root=$(cd "$(dirname "$0")/.." && pwd)
[[ "$root" == /workspace ]] || { echo 'Use the CI container with /workspace mounted.' >&2; exit 1; }
: "${WORLDCHUNKS_HOST_UID:?Missing host UID}"
: "${WORLDCHUNKS_HOST_GID:?Missing host GID}"
proof="$root/evidence/endstone-0.11.18/linux_x86_64"
lab=/tmp/worldchunks-glibc231-qualification
mkdir -p "$proof"
finish() {
  result=$?
  for name in server.log native-server.log; do
    if [[ -f "$lab/$name" ]]; then cp "$lab/$name" "$proof/glibc231-$name"; fi
  done
  for folder in "$root/build" "$root/dist" "$proof"; do
    if [[ -d "$folder" ]]; then chown -R "$WORLDCHUNKS_HOST_UID:$WORLDCHUNKS_HOST_GID" "$folder"; fi
  done
  exit "$result"
}
trap finish EXIT
python -m pip install conan==2.31.1 cmake ninja endstone==0.11.18 pyelftools==0.32
conan remote add endstone https://conan.cloudsmith.io/endstone/conan/ --force
conan remote add conancenter https://center2.conan.io --force
python -c 'import platform; assert platform.libc_ver() == ("glibc", "2.31"), platform.libc_ver()'
bash scripts/build.sh
ctest --test-dir build --output-on-failure
python scripts/check_linux_abi.py build/endstone_worldchunks.so build/endstone_worldchunks_optimizer.so \
  --max-glibc 2.31 --output "$proof/linux-abi.json"
python scripts/build_wheel.py linux_x86_64
python scripts/build_wheel.py sdk
python tests/qualify_runtime.py --build-dir build \
  --wheel dist/endstone_worldchunks_bundle-0.5.4-py3-none-linux_x86_64.whl \
  --sdk-wheel dist/endstone_worldchunks_api-0.5.4-py3-none-any.whl \
  --server "$lab" --output "$proof/qualification-glibc231.json"
