#!/usr/bin/env bash
# Install the Qmmp Atari plugin from a source or binary package.
set -euo pipefail

die() { echo "$*" >&2; exit 1; }

system_install=false
case "${1:-}" in
    --system) system_install=true; shift ;;
    --help|-h) echo "Usage: bash install.sh [--system]"; exit 0 ;;
esac
[[ $# == 0 ]] || die "Usage: bash install.sh [--system]"
cd "$(dirname "$(realpath "$0")")"

for tool in ldd awk install; do
    command -v "$tool" >/dev/null || die "Missing tool: $tool"
done

qmmp_bin="${QMMP_BIN:-$(command -v qmmp || true)}"
[[ -n "$qmmp_bin" && -x "$qmmp_bin" ]] || die "Qmmp not found; set QMMP_BIN"
versions="$(LC_ALL=C "$qmmp_bin" --version 2>&1)"
printf '%s\n' "$versions"
qmmp_version="$(awk '/^QMMP version:/ {print $3; exit}' <<<"$versions")"
qt_runtime="$(awk '/^Using Qt version:/ {print $NF; exit}' <<<"$versions")"
[[ "$qmmp_version" =~ ^2\.[234]\.[0-9]+$ && "$qt_runtime" =~ ^6\.[0-9]+\.[0-9]+$ ]] ||
    die "Qmmp 2.2–2.4 with Qt 6 is required."

deps="$(ldd "$(realpath "$qmmp_bin")")"
qmmp_library="${QMMP_LIBRARY:-$(awk '$1 ~ /^libqmmp\.so/ && $2 == "=>" && !found {print $3; found=1}' <<<"$deps")}"
[[ -n "$qmmp_library" && -f "$qmmp_library" ]] ||
    die "Unable to locate libqmmp; set QMMP_LIBRARY"

plugins="${QMMP_ORIGINAL_PLUGINS:-}"
if [[ -z "$plugins" ]]; then
    first_plugin=""
    if command -v dpkg >/dev/null; then
        first_plugin="$(dpkg -L qmmp 2>/dev/null | awk '/\/Input\/[^/]+\.so$/ && !found {print; found=1}' || true)"
    elif command -v rpm >/dev/null; then
        first_plugin="$(rpm -ql qmmp 2>/dev/null | awk '/\/Input\/[^/]+\.so$/ && !found {print; found=1}' || true)"
    elif command -v pacman >/dev/null; then
        first_plugin="$(pacman -Qlq qmmp 2>/dev/null | awk '/\/Input\/[^/]+\.so$/ && !found {print; found=1}' || true)"
    fi
    if [[ -n "$first_plugin" && -f "$first_plugin" ]]; then
        plugins="$(dirname "$(dirname "$first_plugin")")"
    fi
fi
[[ -d "$plugins/Input" ]] ||
    die "Set QMMP_ORIGINAL_PLUGINS to the directory containing Input and Output"

echo "Qmmp library: $qmmp_library"
echo "Qmmp plugins: $plugins"

if [[ -f BUILD-INFO.txt ]]; then
    # Read the manifest as data; do not execute it.
    manifest() { awk -F= -v key="$1" '$1 == key {print substr($0,length(key)+2); exit}' BUILD-INFO.txt; }
    cat BUILD-INFO.txt
    [[ -s libatariaudio.so && -x qmmp-atari-helper ]] ||
        die "Incomplete binary package"
    [[ "$(manifest qmmp_version)" == "$qmmp_version" ]] ||
        die "Qmmp version mismatch ($(manifest qmmp_version) vs $qmmp_version). Build from source instead."
    [[ "$(manifest architecture)" == "$(uname -m)" ]] ||
        die "Wrong CPU architecture. Build from source instead."
    [[ -r /etc/os-release ]] || die "Unable to identify the operating system"
    # This file is supplied by the operating system, not the release archive.
    . /etc/os-release
    if [[ "${ID:-}" == arch ]]; then VERSION_ID=rolling; fi
    [[ "$(manifest os)" == "${ID:-}" && "$(manifest os_version)" == "${VERSION_ID:-rolling}" ]] ||
        die "This binary targets a different Linux distribution/version. Build from source instead."
    qt_build="$(manifest qt_version)"
    [[ "$qt_build" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && "$qt_runtime" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ &&
        "${qt_build%.*}" == "${qt_runtime%.*}" ]] ||
        die "Qt version mismatch ($qt_build vs $qt_runtime). Build from source instead."

    plugin_file="$PWD/libatariaudio.so"
    helper_file="$PWD/qmmp-atari-helper"
    qt_core="$(awk '$1 ~ /^libQt6Core\.so/ && $2 == "=>" && !found {print $3; found=1}' <<<"$deps")"
    libpaths="$(dirname "$qmmp_library")"
    [[ -z "$qt_core" ]] || libpaths="$libpaths:$(dirname "$qt_core")"
    for binary in "$plugin_file" "$helper_file"; do
        if ! report="$(LD_LIBRARY_PATH="$libpaths${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ldd -r "$binary" 2>&1)" ||
            grep -Eq 'not found|undefined symbol' <<<"$report"; then
            printf '%s\n' "$report" >&2
            die "Binary dependencies are incompatible. Build from source instead."
        fi
    done
else
    [[ -f CMakeLists.txt ]] || die "No source files or complete binary package found"
    for tool in cmake cc c++; do
        command -v "$tool" >/dev/null || die "Missing tool: $tool"
    done
    header_version() {
        local file="$1/qmmp/qmmp.h"
        [[ -f "$file" ]] || return 1
        local part
        local values=()
        for part in MAJOR MINOR PATCH; do
            values+=("$(awk -v key="QMMP_VERSION_$part" '$1=="#define" && $2==key {print $3; exit}' "$file")")
        done
        printf '%s.%s.%s' "${values[@]}"
    }
    headers="${QMMP_INCLUDE_DIR:-}"
    if [[ -z "$headers" ]]; then
        for candidate in /usr/include /usr/local/include "$PWD/vendor/qmmp-2.3.3/include"; do
            if [[ "$(header_version "$candidate" || true)" == "$qmmp_version" ]]; then
                headers="$candidate"
                break
            fi
        done
    fi
    [[ -n "$headers" && "$(header_version "$headers" || true)" == "$qmmp_version" ]] ||
        die "Matching Qmmp $qmmp_version headers not found. Set QMMP_INCLUDE_DIR (the parent of qmmp/)."
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DATARI_BUILD_PLUGIN=ON \
        -DQMMP_LIBRARY="$qmmp_library" -DQMMP_INCLUDE_DIR="$headers"
    cmake --build build --parallel "${JOBS:-2}"
    plugin_file="$PWD/build/libatariaudio.so"
    helper_file="$PWD/build/qmmp-atari-helper"
fi

data="$HOME/.local/share/qmmp-atari"
helper="$HOME/.local/libexec/qmmp-atari-helper"
mkdir -p "$data" "$(dirname "$helper")"
install -m 755 "$helper_file" "$helper"
if [[ -d licenses ]]; then
    mkdir -p "$data/licenses"
    cp -a licenses/. "$data/licenses/"
fi

if "$system_install"; then
    sudo install -m 755 "$plugin_file" "$plugins/Input/libatariaudio.so"
    echo "Installed Atari decoder. Restart Qmmp and disable the legacy YM decoder if necessary."
    exit 0
fi

# Isolated install: keep system plugins untouched and expose the local decoder.
mkdir -p "$HOME/.local/bin"
tree="$(mktemp -d "$data/plugins.XXXXXXXX")"
mkdir -p "$tree/Input"
shopt -s nullglob
for item in "$plugins"/*; do
    [[ "$(basename "$item")" == Input ]] && continue
    ln -s "$item" "$tree/$(basename "$item")"
done
for item in "$plugins/Input"/*; do
    [[ "$(basename "$item")" == libatariaudio.so ]] && continue
    ln -s "$item" "$tree/Input/$(basename "$item")"
done
install -m 755 "$plugin_file" "$tree/Input/libatariaudio.so"

launcher="$HOME/.local/bin/qmmp-atari"
temporary="$(mktemp "$HOME/.local/bin/.qmmp-atari.XXXXXXXX")"
{
    printf '#!/usr/bin/env bash\n'
    printf 'export QMMP_PLUGINS=%q\n' "$tree"
    printf 'export QMMP_ATARI_HELPER=%q\n' "$helper"
    printf 'exec %q "$@"\n' "$qmmp_bin"
} > "$temporary"
chmod 755 "$temporary"
mv -f "$temporary" "$launcher"
echo "Installed $launcher. Close Qmmp before using it."
