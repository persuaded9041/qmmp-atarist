# qmmp-atari

YM and SNDH input plugin for Qmmp 2.3.3 / Qt 6 on Linux, powered by
[AtariAudio 1.31](https://github.com/arnaud-carre/AtariAudio) by Arnaud Carré,
the engine behind [SNDH and YM Archive Player](https://github.com/arnaud-carre/sndh-player).

Supports packed YM/SNDH files, Atari ST/STE audio, SNDH subsongs, cached seeking,
native metadata, album covers and loop-aware fades.

## Install

Download the binary package from Releases (Ubuntu 26.10, x86_64, Qmmp 2.3.3)
or extract the source archive. For a source build, install a matching Qt 6
development environment, CMake 3.20+, a C++20 compiler and Python 3.

From the extracted directory:

```sh
bash install.sh --system
```

Restart Qmmp, enable **Atari YM / SNDH (AtariAudio)** under Input plugins and
disable the legacy YM decoder. For an isolated installation, omit `--system`
and launch `~/.local/bin/qmmp-atari`.

The binary package checks the target ABI before installing; use the source
archive for other distributions or Qt versions.

## Settings and metadata

One playback pass by default. Explicit or detected loops receive a five-second
fade after the normal duration. Automatic detection is heuristic and applies
to tracks of at least 10 seconds by default (configurable in plugin settings).
Reload playlist entries after changing playback settings.

Optional `metadata.json` in the album directory:

```json
{
  "version": 1,
  "album": "Album name",
  "cover": "cover.jpg",
  "tracks": {
    "Music.sndh#1": {"title": "First subsong", "track": 1, "loop": true},
    "Music.sndh#2": {"track": 2, "loop": false}
  }
}
```

`loop` overrides detection and the duration threshold. Use the exact filename;
append `#N` for a 1-based subsong. Source music files are never altered.

## Development and releases

```sh
ctest --test-dir build --output-on-failure
docker buildx build --target artifacts --output type=local,dest=dist/bin .
```

GitHub Actions builds and tests commits to `main` and pull requests. A tag
matching the version in `CMakeLists.txt` publishes binary and source packages
with SHA-256 checksums. The same packaging command runs locally from a clean Git
checkout: `bash scripts/package-release.sh`.

## License

GPL-2.0-only. AtariAudio and Musashi are MIT-licensed; see
[third-party credits and licenses](vendor/README.md) (also included in the
binary package under `licenses/`).
