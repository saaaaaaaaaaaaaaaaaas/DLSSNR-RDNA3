#!/usr/bin/env bash
# PE / MinHook regression, without a GPU. Downloads are provided by fetch_deps.sh.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
source linux/build/reproducible.sh
out=$(realpath -m -- "${1:-build/dxgi-factories}")
prefix=$(realpath -m -- "${NR_TEST_WINEPREFIX:-$out/wine-prefix}")
for path in "$out" "$prefix"; do
    case "$path" in "$(pwd)"/*) ;; *) echo 'test output and Wine prefix must be in the project' >&2; exit 2;; esac
done
mkdir -p "$out"
cxx=${NR_MINGW:-x86_64-w64-mingw32-g++}
cc=${NR_MINGW_CC:-x86_64-w64-mingw32-gcc}
wine=${NR_WINE:-wine}
mh=artifacts/ref/DLSS5-Feeder/external/minhook
for unit in buffer hook trampoline hde/hde64; do
    "$cc" -O2 -I"$mh/include" -I"$mh/src" -c "$mh/src/$unit.c" -o "$out/mh_${unit##*/}.o"
done
for role in proxy system; do
    defs=(); [[ "$role" != proxy ]] || defs=(-DNR_TEST_PROXY)
    "$cxx" -std=c++17 -O2 -shared -Wl,--no-insert-timestamp "${defs[@]}" linux/test/dxgi_factory_fixture.cpp \
        linux/test/dxgi_factory_fixture.def -o "$out/nr_dxgi_$role.dll" -static -static-libgcc -static-libstdc++
done
"$cxx" -std=c++17 -O2 -Wl,--no-insert-timestamp -Ilinux/src/pe -I"$mh/include" linux/test/dxgi_factories.cpp \
    "$out"/mh_*.o -o "$out/dxgi_factories.exe" -static -static-libgcc -static-libstdc++
export WINEPREFIX="$prefix" WINEDEBUG=-all
cd "$out"
"$wine" dxgi_factories.exe > positive.log 2>&1
"$wine" dxgi_factories.exe same-module > same-module.log 2>&1
if "$wine" dxgi_factories.exe outer-only > negative.log 2>&1; then
    echo 'FAIL: outer-only regression was not detected' >&2; exit 1
fi
rg -q 'inner factories observed separately' negative.log
cat positive.log same-module.log
echo 'PASS: outer-only negative control fails as expected'
