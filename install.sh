#!/usr/bin/env bash
# Build and install the Qmmp ATARI input plugin.
set -euo pipefail

die() {
    echo "$*" >&2
    exit 1
}

system_install=false
case "${1:-}" in
    --system) system_install=true; shift ;;
    --help|-h) echo "Usage: bash install.sh [--system]"; exit 0 ;;
esac
[[ $# == 0 ]] || die "Usage: bash install.sh [--system]"

cd "$(dirname "$(realpath "$0")")"
for tool in cmake cc c++ ldd awk; do
    command -v "$tool" >/dev/null || die "Missing tool: $tool"
done

qmmp_bin="${QMMP_BIN:-$(command -v qmmp || true)}"
[[ -n "$qmmp_bin" && -x "$qmmp_bin" ]] || die "Qmmp not found; set QMMP_BIN"
versions="$("$qmmp_bin" --version 2>&1)"
printf '%s\n' "$versions"
grep -Eq 'QMMP version: 2\.3\.3([[:space:]]|$)' <<<"$versions" ||
    die "This plugin targets Qmmp 2.3.3. Build against the corresponding API headers."

qmmp_library="${QMMP_LIBRARY:-$(ldd "$(realpath "$qmmp_bin")" |
    awk '$1 ~ /^libqmmp\.so/ && $2 == "=>" && !found {print $3; found=1}')}"
[[ -n "$qmmp_library" && -f "$qmmp_library" ]] ||
    die "Unable to locate libqmmp; set QMMP_LIBRARY"

plugins="${QMMP_ORIGINAL_PLUGINS:-}"
if [[ -z "$plugins" ]]; then
    command -v dpkg >/dev/null || die "Set QMMP_ORIGINAL_PLUGINS on non-Debian systems"
    first_plugin="$(dpkg -L qmmp 2>/dev/null |
        awk '/\/Input\/[^/]+\.so$/ && !found {print; found=1}' || true)"
    if [[ -n "$first_plugin" && -f "$first_plugin" ]]; then
        plugins="$(dirname "$(dirname "$first_plugin")")"
    fi
fi
[[ -d "$plugins/Input" ]] ||
    die "Set QMMP_ORIGINAL_PLUGINS to the directory containing Input and Output"

echo "Qmmp library: $qmmp_library"
echo "Qmmp plugins: $plugins"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DATARI_BUILD_PLUGIN=ON -DQMMP_LIBRARY="$qmmp_library"
cmake --build build --parallel "${JOBS:-2}"

data="$HOME/.local/share/qmmp-atari"
helper="$HOME/.local/libexec/qmmp-atari-helper"
mkdir -p "$data" "$(dirname "$helper")"
install -m 755 build/qmmp-atari-helper "$helper"

if "$system_install"; then
    sudo install -m 755 build/libatariaudio.so "$plugins/Input/libatariaudio.so"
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
install -m 755 build/libatariaudio.so "$tree/Input/libatariaudio.so"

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
