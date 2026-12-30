#!/usr/bin/env bash
# Build, test and package the exact committed source on a Linux/amd64 Docker host.
set -euo pipefail

cd "$(dirname "$(realpath "$0")")/.."
version="$(sed -nE 's/^project\(qmmp_atari VERSION ([0-9]+\.[0-9]+\.[0-9]+) .*/\1/p' CMakeLists.txt)"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "Invalid project version" >&2; exit 1; }
if [[ "${GITHUB_REF_TYPE:-}" == tag && "${GITHUB_REF_NAME:-}" != "v$version" ]]; then
    echo "Tag must match the CMake project version: v$version" >&2
    exit 1
fi

# The source archive must match the binary, including all vendored sources.
if [[ -n "$(git status --porcelain --untracked-files=normal)" ]]; then
    echo "Commit or stash local changes before packaging a release." >&2
    exit 1
fi

name="qmmp-atari-$version-linux-x86_64-ubuntu26.10-qmmp2.3.3"
source_name="qmmp-atari-$version-source"
out="$PWD/dist/release"
mkdir -p "$out"
stage="$(mktemp -d)"
trap 'rm -rf -- "$stage"' EXIT

docker buildx build --platform linux/amd64 --target artifacts \
    --build-arg "BUILD_JOBS=${BUILD_JOBS:-2}" \
    --output "type=local,dest=$stage/$name" .
info="$stage/$name/BUILD-INFO.txt"
for line in "plugin_version=$version" "qmmp_version=2.3.3" "os=ubuntu" "os_version=26.10" "architecture=x86_64"; do
    grep -Fxq "$line" "$info" || { echo "Unexpected build target: $line" >&2; exit 1; }
done
for file in libatariaudio.so qmmp-atari-helper install.sh; do
    [[ -s "$stage/$name/$file" ]] || { echo "Missing artifact: $file" >&2; exit 1; }
done
qt_version="$(sed -n 's/^qt_version=//p' "$info")"
[[ "$qt_version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || exit 1

tar -C "$stage" -czf "$out/$name.tar.gz" "$name"
git archive --format=tar.gz --prefix="qmmp-atari-$version/" \
    --output="$out/$source_name.tar.gz" HEAD

(
    cd "$out"
    sha256sum "$name.tar.gz" "$source_name.tar.gz" > SHA256SUMS
)
printf 'Prebuilt package for Linux x86_64, Ubuntu 26.10, Qmmp 2.3.3, Qt %s.\nExtract the binary archive and run `bash install.sh --system`.\nFor other ABI targets, build the accompanying source archive locally.\n' \
    "$qt_version" > "$out/RELEASE-NOTES.md"
printf 'Packaged version %s in %s\n' "$version" "$out"
