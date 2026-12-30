#!/usr/bin/env python3
"""Generate original diagnostic register streams and a minimal 68000 SNDH."""
import argparse
import pathlib
import struct
import subprocess
import tempfile

RATE = 44100


def ym_fixture(loop=0):
    frames = 100
    registers = [bytearray(frames) for _ in range(16)]
    for i in range(frames):
        registers[0][i] = 180 if i < 50 else 120
        registers[7][i] = 0x3e
        registers[8][i] = 12
        registers[13][i] = 0xff
    return (b"YM5!LeOnArD!" +
            struct.pack(">IIHIHIH", frames, 1, 0, 2000000, 50, loop, 0) +
            b"YM diagnostic\0Qmmp Atari tests\0Original test tone\0" +
            b"".join(registers) + b"End!")


def sndh_fixture():
    # Three BRA.W entries (init, exit, play), followed by an SNDH header.
    # The init code programs PSG channel A. D0 is the selected subsong:
    # use a different divider in the second subsong to verify its selection.
    tags = (b"SNDHTITLSNDH diagnostic\0COMMQmmp Atari tests\0"
            b"##02#!2\0!V50\0FRMS" + struct.pack(">II", 100, 150) + b"HDNS")
    header = bytearray(b"\0" * 12 + tags)
    if len(header) % 2:
        header.append(0)
    init = len(header)

    def write(reg, value):
        # MOVE.B #imm, absolute long
        return (struct.pack(">HHI", 0x13fc, reg, 0xffff8800) +
                struct.pack(">HHI", 0x13fc, value, 0xffff8802))

    # Use known opcodes for conditional branching: CMPI.W #2,D0 / BNE.S .
    code = bytearray(struct.pack(">HH", 0x0c40, 2))
    code += struct.pack(">H", 0x6612)  # BNE.S skips the first write and BRA.S
    code += write(0, 150)
    code += struct.pack(">H", 0x6010)  # BRA.S skips alternate write
    code += write(0, 220)
    code += write(1, 0) + write(7, 0x3e) + write(8, 12) + b"\x4e\x75"
    exit_pos = init + len(code)
    code += write(8, 0) + b"\x4e\x75"
    play = init + len(code)
    code += b"\x4e\x75"
    for off, target in [(0, init), (4, exit_pos), (8, play)]:
        struct.pack_into(">Hh", header, off, 0x6000, target - off - 2)
    return bytes(header + code)


def sndh_timing_fixture(loop):
    """Original diagnostic driver: a changing tone, looping or muting at tick 600."""
    tags = (b"SNDHTITLTiming diagnostic\0COMMQmmp Atari tests\0"
            b"##01!V50\0FRMS" + struct.pack(">I", 600) + b"HDNS")
    header = bytearray(b"\0" * 12 + tags)
    if len(header) % 2:
        header.append(0)
    code = bytearray()
    labels = {}
    patches = []

    def mark(label):
        labels[label] = len(code)

    def word(*values):
        code.extend(struct.pack(">" + "H" * len(values), *values))

    def branch(opcode, label):
        patches.append((len(code), label))
        word(opcode, 0)

    def write(reg, value):
        code.extend(struct.pack(">HHI", 0x13fc, reg, 0xffff8800))
        code.extend(struct.pack(">HHI", 0x13fc, value, 0xffff8802))

    mark("init")
    branch(0x41fa, "state")  # LEA state(PC),A0
    word(0x4250)  # CLR.W (A0)
    write(1, 0)
    write(7, 0x3e)
    write(8, 12)
    write(0, 60)
    word(0x4e75)

    mark("exit")
    write(8, 0)
    word(0x4e75)

    mark("play")
    branch(0x41fa, "state")
    word(0x3010, 0x0c40, 600)  # MOVE.W (A0),D0 / CMPI.W #600,D0
    branch(0x6d00, "normal")  # BLT.W
    if loop:
        word(0x4250, 0x7000)  # Reset counter and D0
    else:
        write(8, 0)
        word(0x4e75)
    mark("normal")
    word(0x5250, 0x0240, 0x003f, 0x0640, 60)  # Counter++, mask, add a divider offset
    code.extend(struct.pack(">HHI", 0x13fc, 0, 0xffff8800))
    code.extend(struct.pack(">HI", 0x13c0, 0xffff8802))  # MOVE.B D0, absolute long
    word(0x4e75)
    mark("state")
    word(0)
    for offset, label in patches:
        struct.pack_into(">h", code, offset+2, labels[label]-offset-2)
    for offset, label in [(0, "init"), (4, "exit"), (8, "play")]:
        struct.pack_into(">Hh", header, offset, 0x6000, len(header)+labels[label]-offset-2)
    return bytes(header+code)


def generate(directory):
    directory.mkdir(parents=True, exist_ok=True)
    (directory / "diagnostic.ym").write_bytes(ym_fixture())
    (directory / "loop.ym").write_bytes(ym_fixture(50))
    plain = ym_fixture()
    registers = plain[34+len(b"YM diagnostic\0Qmmp Atari tests\0Original test tone\0"):-4]
    (directory / "loop-ym3b.ym").write_bytes(b"YM3b"+registers[:14*100]+struct.pack("<I",50))
    (directory / "diagnostic.sndh").write_bytes(sndh_fixture())
    (directory / "repeating.sndh").write_bytes(sndh_timing_fixture(True))
    (directory / "finite.sndh").write_bytes(sndh_timing_fixture(False))


def call(helper, mode, path, sub=0, loops=1, threshold=10, policy="auto"):
    return subprocess.check_output([helper, mode, str(path), str(sub), str(loops),
                                    str(threshold), policy], timeout=25)


def info(helper, path, sub=0, loops=1, threshold=10, policy="auto"):
    fields = call(helper, "info", path, sub, loops, threshold, policy).split(b"\n", 10)
    return list(map(int, fields[:10])), fields[10].split(b"\0")[:-1]


def verify_pcm(raw, expected_ms):
    assert len(raw) % 4 == 0
    assert abs(len(raw) // 4 * 1000 / RATE - expected_ms) < 1.1
    assert raw[0::4] == raw[2::4] and raw[1::4] == raw[3::4], "mono not mirrored"
    samples = raw[0::4]
    assert len(set(samples)) > 10, "silent or flat PCM"


def run(helper, directory):
    generate(directory)
    ym = directory / "diagnostic.ym"
    n, fields = info(helper, ym)
    assert 1950 <= n[0] <= 2050 and n[1] == 0 and n[2:4] == [1, 1]
    assert fields[0] == b"YM diagnostic" and fields[5] == b"YM 5"
    raw = call(helper, "play", ym)
    verify_pcm(raw, n[0])
    assert call(helper, "play", ym, loops=2) == raw, "non-looping track extended"
    lp = directory / "loop.ym"
    n1, _ = info(helper, lp)
    n2, _ = info(helper, lp, loops=2)
    assert 950 <= n1[1] <= 1050 and 6990 <= n1[0] <= 7050
    assert abs(n2[0] - n1[0] - n1[1]) <= 1
    loop_pcm = call(helper, "play", lp, loops=2)
    verify_pcm(loop_pcm, n2[0])
    assert loop_pcm[-4:] == b"\0" * 4
    old_loop, _ = info(helper, directory / "loop-ym3b.ym")
    assert old_loop[8:] == [1, 1] and abs(old_loop[0]-n1[0]) <= 1, old_loop
    sndh = directory / "diagnostic.sndh"
    d, fields = info(helper, sndh)
    assert d[2:4] == [2, 2] and fields[5] == b"SNDH", (d, fields)
    a, _ = info(helper, sndh, 1)
    b, _ = info(helper, sndh, 2)
    assert 1950 <= a[0] <= 2050 and 2950 <= b[0] <= 3050, (a, b)
    aa, bb = call(helper, "play", sndh, 1), call(helper, "play", sndh, 2)
    verify_pcm(aa, a[0])
    verify_pcm(bb, b[0])
    assert aa[:RATE*4] != bb[:RATE*4], "subsong selection ignored"
    # Explicit force-on ignores the minimum even for a short SNDH;
    # disabling an explicit YM loop also disables its extra passes.
    forced, _ = info(helper, sndh, 1, policy="on")
    assert forced[8:] == [1, 3] and forced[0] == a[0]+5000
    off, _ = info(helper, lp, loops=3, policy="off")
    assert off[8:] == [0, 4] and off[0] == n[0]
    forced_raw = call(helper, "play", sndh, 1, policy="on")
    verify_pcm(forced_raw, forced[0])
    assert forced_raw[:len(aa)] == aa and forced_raw[-4:] == b"\0"*4
    repeating = directory / "repeating.sndh"
    finite = directory / "finite.sndh"
    auto, _ = info(helper, repeating)
    base, _ = info(helper, repeating, threshold=20)
    stopped, _ = info(helper, finite)
    assert auto[8:] == [1, 2] and auto[0] == base[0]+5000, (auto, base)
    assert base[8:] == [0, 5]
    assert stopped[8:] == [0, 6] and stopped[0] == base[0], stopped
    full = call(helper, "play", repeating, policy="on")
    unfaded = call(helper, "play", repeating, policy="off")
    verify_pcm(full, auto[0])
    assert full[:len(unfaded)] == unfaded and full[-4:] == b"\0"*4
    assert len(full)-len(unfaded) == 5*RATE*4
    assert call(helper, "play", repeating) == full, "resolved policy differs from auto"

    assert subprocess.run([helper, "info", str(sndh), "3", "1"],
                          stdout=subprocess.DEVNULL, timeout=5).returncode
    bad = directory / "bad.ym"
    bad.write_bytes(b"not a music file" * 4)
    assert subprocess.run([helper, "info", str(bad), "0", "1"],
                          stdout=subprocess.DEVNULL, timeout=5).returncode
    print("YM, explicit loops, SNDH subsongs, automatic recurrence, threshold, overrides, fade and PCM: OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("helper", nargs="?")
    parser.add_argument("--fixtures", type=pathlib.Path)
    args = parser.parse_args()
    if args.fixtures:
        generate(args.fixtures)
    if args.helper:
        with tempfile.TemporaryDirectory() as temp:
            run(str(pathlib.Path(args.helper).resolve()), pathlib.Path(temp))
    elif not args.fixtures:
        parser.error("provide a helper executable or --fixtures DIR")
