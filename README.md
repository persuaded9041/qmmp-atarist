# qmmp-atarist

Atari ST/STE YM and SNDH input plugin for Qmmp 2.2–2.4 / Qt 6 on Linux and Qmmp 2.4.3 x64 on Windows, powered by
[AtariAudio 1.31](https://github.com/arnaud-carre/AtariAudio) by Arnaud Carré,
the engine behind [SNDH and YM Archive Player](https://github.com/arnaud-carre/sndh-player).

Supports packed YM/SNDH files, Atari ST/STE audio, SNDH subsongs, cached seeking,
native metadata, album covers and loop-aware fades.

## Install

### Linux

Download the matching Linux x86_64 package from Releases (Debian 13, Ubuntu
26.04/26.10, Fedora 45 or Arch Linux), or extract the source archive.
For a source build, install matching Qmmp and Qt 6 development headers,
CMake 3.20+, a C++20 compiler and Python 3. The included Qmmp 2.3.3
headers also support local builds of that version.

From the extracted directory:

```sh
bash install.sh --system
```

Restart Qmmp, enable **Atari YM / SNDH (AtariAudio)** under Input plugins and
disable the legacy YM decoder. For an isolated installation, omit `--system`
and launch `~/.local/bin/qmmp-atari`.

The binary package checks the target ABI before installing; use the source
archive for other distributions or Qt versions.

### Windows

Download the Windows x64 ZIP from Releases for the official Qmmp 2.4.3
installer (Qt 6.11.3 / MinGW 13.1.0).
Close Qmmp, extract the package and merge its `bin` and `lib` directories into
the matching Qmmp installation. Do not copy Qt or compiler runtime DLLs over
the existing player. Restart Qmmp and enable the Atari decoder.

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
bash scripts/package-release.sh ubuntu26.04
```

GitHub Actions builds and tests each Linux target against its distribution's
Qmmp and Qt packages and the Windows package against the official installer.
A tag matching `CMakeLists.txt` publishes all six binary packages and the
source archive with SHA-256 checksums after every build passes.
Run the packaging command from a clean Git checkout.

This project was developed with the assistance of ChatGPT (OpenAI) and tested and validated by its maintainer.

## License

GPL-2.0-only. AtariAudio and Musashi are MIT-licensed; see
[third-party credits and licenses](vendor/README.md) (also included in the
binary package under `licenses/`).
