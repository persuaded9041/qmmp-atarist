# Qmmp Atari Audio

An input plugin for Qmmp 2.3.3 / Qt 6 on Linux, using
[AtariAudio 1.31](https://github.com/arnaud-carre/AtariAudio) by Arnaud Carré.
It plays Atari YM and SNDH files, including LZH-packed YM and ICE-packed SNDH.

- YM2149 and Atari ST/STE audio emulation; SNDH music drivers run on an emulated 68000.
- 44.1 kHz, 16-bit stereo PCM with identical left and right channels (no artificial stereo).
- Background PCM cache for seeking without replaying from the beginning.
- Separate playlist entries for SNDH subsongs, native tags and optional album metadata.
- One playback pass by default. A confirmed loop continues naturally for five
  seconds with a fade-out; the preceding audio is unchanged.
- Configurable minimum duration for automatic fade-out (10 seconds by default).
  Explicit nonzero YM3b/YM5/YM6 loop points and per-track metadata overrides
  take precedence. The loop-count setting applies to explicit YM loop points.
- SNDH and YM without an explicit loop point use a bounded audio-recurrence
  analysis. Ambiguous results, unknown timing and short tracks are not faded
  automatically. A repeated jingle can still be musically non-looping, so
  automatic detection is a heuristic, not authoritative metadata.
  SNDH without known timing uses a three-minute estimate.

## Build and install

Requires Qmmp 2.3.3, a matching Qt 6 development environment, CMake 3.20+,
a C++20 compiler and Python 3 (tests).

```sh
bash install.sh --system
ctest --test-dir build --output-on-failure
```

Restart Qmmp. In Settings → Plugins → Input, enable **Atari YM / SNDH
(AtariAudio)** and disable the legacy YM Audio Plugin to avoid decoder conflicts.
The installer does not remove or overwrite the legacy decoder.

In the Atari plugin settings, set **Minimum duration for automatic fade-out**
to the desired number of seconds (0 removes the minimum). Reload existing
playlist entries after changing playback settings to refresh their displayed
durations.

For a separate launcher, run `bash install.sh` without `--system`, then
`~/.local/bin/qmmp-atari`. The renderer is installed at
`~/.local/libexec/qmmp-atari-helper`. Use `QMMP_ATARI_DEBUG=1` for diagnostics.

## Test fixtures

Generate original diagnostic tones (including a two-subsong SNDH executable):

```sh
python3 tests/renderer-test.py --fixtures ./test-audio
```

Open `test-audio/diagnostic.sndh` in Qmmp. It should produce two playlist entries
with different tones and durations of approximately two and three seconds.
These are test signals, not songs. To build only the standalone renderer:

```sh
cmake -S . -B build-helper -DATARI_BUILD_PLUGIN=OFF
cmake --build build-helper
ctest --test-dir build-helper --output-on-failure
```

To build release artifacts in Docker:

```sh
docker build --target artifacts --output type=local,dest=dist .
```

The produced plugin must match the installed Qmmp and Qt ABI.

## Metadata

Native title, author, year, ripper and converter/comment are read when available.
An optional `metadata.json` in the album directory uses the same schema as
qmmp-pmd, qmmp-fmp and qmmp-vgm:

```json
{
  "version": 1,
  "album": "Album name",
  "year": 1990,
  "cover": "cover.jpg",
  "tracks": {
    "01 Track.ym": {"track": 1, "title": "Track", "composer": "Composer"},
    "Music.sndh#2": {"track": 2, "title": "Second subsong", "loop": true},
    "Music.sndh#7": {"loop": false}
  }
}
```

The optional boolean `loop` forces the five-second continuation on or off,
regardless of the automatic threshold. Without it, detection is automatic.
For an SNDH with multiple subsongs, append `#N` (1-based) to the exact filename;
a subsong override takes precedence over a file-wide value.

Source files are never modified. See `vendor/README.md` for third-party credits.
GPL-2.0-only for the plugin; upstream licenses are retained.
