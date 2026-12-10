"""SD logging Phase 3 (vA8.0, CAN frames to CRTD) contract tests — sim-side.

The sim has no SD hardware, so these tests pin the ring/format/drain/
prune contract via the SIM_M2-only console hooks (`sdlog cannote`,
`canflood`, `candump`, `candrain`, `canfiles`, `canopen`, `canrotsize`),
which drive sdlog::canTapNote() directly. The sim shim's due_can.h
deliberately does NOT call the tap — hook placement in the vendored
due_can fork (lib/due_can) is verified by review, not sim.

Test order matters (module-scoped sim): tests 1-3 never open a CAN
file (no candrain/canopen), so test 4 owns the RAM file model from a
known-empty state; test 5 only checks the capturing gate.

  1. tap counters via `sdlog status` (frames/dropped/pending)
  2. CRTD line format (bus prefix, R11/R29/T11/T29, 6-decimal ts, CBC header)
  3. overwrite-oldest + drop counting (canflood past the 1638 ring)
  4. drain -> RAM files, rotation, keep-N=10 pruning
  5. `sdlog stop` gates the tap; `sdlog start` re-enables it

Boots broker + sim_m2 only (no SuperB — sdlog is M2-side).
Requires: pio run -e sim_m2
"""
import os
import re
import subprocess
import sys

import pytest

from sim.tests.test_vehicle_uds import PipeReader, wait_port, M2_BIN, BROKER
from sim.tests.test_vehicle_uds import PROJ


@pytest.fixture(scope="module")
def m2console():
    assert os.path.isfile(M2_BIN), "missing binary %s — run pio build first" % M2_BIN
    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        assert wait_port(14001), "broker :14001 never came up"
        assert wait_port(14002), "broker :14002 never came up"
        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        con = PipeReader(m2.stdout)
        con.expect(b"M2-MULTIMODE", timeout=20)
        con.drain(0.2)
        yield m2, con
    finally:
        for p in reversed(procs):
            try:
                p.terminate()
            except OSError:
                pass
        for p in reversed(procs):
            try:
                p.wait(timeout=5)
            except (OSError, subprocess.TimeoutExpired):
                try:
                    p.kill()
                except OSError:
                    pass


def _console(m2, con, line: bytes, settle=0.5) -> bytes:
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    return con.drain(settle)


def _can_status(m2, con) -> dict:
    out = _console(m2, con, b"sdlog status")
    m = re.search(
        rb"SD CAN: frames=(\d+) dropped=(\d+) pruned=(\d+) files=(\d+) bytes=(\d+)",
        out)
    assert m, "SD CAN status line missing: %r" % out[-400:]
    mp = re.search(rb"SD CAN pending: (\d+)", out)
    assert mp, "SD CAN pending line missing: %r" % out[-400:]
    return {
        "frames": int(m.group(1)),
        "dropped": int(m.group(2)),
        "pruned": int(m.group(3)),
        "files": int(m.group(4)),
        "bytes": int(m.group(5)),
        "pending": int(mp.group(1)),
    }


def test_tap_counters(m2console):
    """cannote pushes frames; status counters track them."""
    m2, con = m2console
    before = _can_status(m2, con)
    assert before["frames"] == 0 and before["pending"] == 0
    out = _console(m2, con, b"sdlog cannote 1 r 7E8 0 8 0102030405060708")
    assert b"OK cannote" in out
    _console(m2, con, b"sdlog cannote 2 t 1FFFFFFF 1 0")
    _console(m2, con, b"sdlog cannote 3 r 100 0 2 AABB")
    after = _can_status(m2, con)
    assert after["frames"] == before["frames"] + 3
    assert after["dropped"] == 0
    assert after["pending"] == 3


def test_cannote_bad_args(m2console):
    """Malformed cannote prints usage and pushes nothing."""
    m2, con = m2console
    before = _can_status(m2, con)
    out = _console(m2, con, b"sdlog cannote 9 r 100 0 1 AA")
    assert b"usage: sdlog cannote" in out
    out = _console(m2, con, b"sdlog cannote 1 r 100 0 2 AAB")  # short data
    assert b"usage: sdlog cannote" in out
    after = _can_status(m2, con)
    assert after["frames"] == before["frames"], "bad cannote must not push"


def test_crtd_line_format(m2console):
    """CRTD lines: 6-decimal ts, bus prefix, R/T + 11/29, hex ID/data; CBC header first."""
    m2, con = m2console
    out = _console(m2, con, b"sdlog candump", settle=1.0)
    lines = out.decode("ascii", errors="replace").splitlines()
    assert lines[0].startswith("# CRTD capture: M2-SuperB"), lines[:2]
    hdr = "\n".join(lines[:4])
    assert "1=CAN0 2=CAN1 3=SWCAN" in hdr, "bus map missing from CBC header"
    assert "seconds since boot" in hdr, "timestamp basis missing from CBC header"
    body = [ln for ln in lines if not ln.startswith("#")]
    # the three frames from test_tap_counters must be present verbatim
    assert re.search(r"^\d+\.\d{6} 1 R11 7E8 01 02 03 04 05 06 07 08$", body[0]), body[0]
    assert re.search(r"^\d+\.\d{6} 2 T29 1FFFFFFF$", body[1]), body[1]
    assert re.search(r"^\d+\.\d{6} 3 R11 100 AA BB$", body[2]), body[2]


def test_overwrite_oldest_and_drops(m2console):
    """Ring is 1638 entries; flooding past it drops the oldest, counted."""
    m2, con = m2console
    before = _can_status(m2, con)
    out = _console(m2, con, b"sdlog canflood 2000", settle=1.0)
    assert b"OK canflood" in out
    after = _can_status(m2, con)
    assert after["pending"] == 1638, "ring must hold exactly 1638: %r" % after
    # drops = pushed - free space (1638 - pending_before)
    expect_drops = 2000 - (1638 - before["pending"])
    assert after["dropped"] - before["dropped"] == expect_drops, after
    assert after["frames"] - before["frames"] == 2000
    # oldest surviving frame is flood i=362 (6 pre-flood frames + 362
    # flood frames dropped): id 0x26A, R11, data 6A..71
    out = _console(m2, con, b"sdlog candump", settle=2.0)
    body = [ln for ln in out.decode("ascii", errors="replace").splitlines()
            if not ln.startswith("#")]
    assert len(body) == 1638, len(body)
    assert re.match(
        r"^\d+\.\d{6} 1 R11 26A 6A 6B 6C 6D 6E 6F 70 71$", body[0]), body[0]


def test_drain_rotation_pruning(m2console):
    """Drain -> CAN files; adaptive rotation threshold -> one rotation per
    drain; keep-N=10 pruning deletes the oldest.

    The rotation threshold is DERIVED from the measured header size H
    and per-line size L (read from `sdlog status` bytes): rot is picked
    in (H+L, H+2L], so a fresh file stays under threshold, one line
    stays under (the drain uses >=), and two lines always push over —
    exactly one rotation per 2-line drain, with ~L/2 margins on both
    sides. If a future header change breaks the premise, the test
    fails loudly here instead of asserting a wrong hardcoded count.
    """
    m2, con = m2console
    # drain the 1638 pending frames into the first file (10 MB default
    # threshold: no rotation)
    out = _console(m2, con, b"sdlog candrain", settle=1.0)
    assert b"OK candrain" in out
    st = _can_status(m2, con)
    assert st["pending"] == 0
    assert st["files"] == 1, st
    out = _console(m2, con, b"sdlog canfiles")
    assert b"CANFILE CAN00001.CRD" in out, out[-200:]
    # measure H (fresh-file header bytes) and L (bytes per line)
    b0 = st["bytes"]
    f0 = st["files"]
    _console(m2, con, b"sdlog canopen")
    st = _can_status(m2, con)
    assert st["files"] == f0 + 1
    H = st["bytes"] - b0
    assert H > 64, "header implausibly small: %d" % H
    _console(m2, con, b"sdlog cannote 1 r 7E8 0 8 0102030405060708",
             settle=0.15)
    _console(m2, con, b"sdlog cannote 1 r 7E8 0 8 0102030405060708",
             settle=0.15)
    _console(m2, con, b"sdlog candrain", settle=0.3)
    st = _can_status(m2, con)
    L2 = st["bytes"] - (b0 + H)
    assert L2 > 0, "2-line drain bytes: %d" % L2
    L = L2 // 2  # floor; the rot margins below tolerate a 1-byte straddle
    # rot in (H+L, H+2L]: a fresh file (H) stays under, one line (H+L)
    # stays under (drain uses >=, so rot must EXCEED H+L), two lines
    # (H+2L) always push over -> exactly one rotation per 2-line drain.
    # ~L/2 margins on both sides; measured live so a future header
    # change adapts instead of asserting a wrong hardcoded count.
    rot = H + L + (L // 2)
    assert rot > H + L and rot <= H + 2 * L, (H, L, rot)
    out = _console(m2, con, b"sdlog canrotsize %d" % rot)
    assert b"OK canrotsize" in out
    files_before = st["files"]
    N = 15
    for _ in range(N):
        _console(m2, con, b"sdlog cannote 1 r 7E8 0 8 0102030405060708",
                 settle=0.15)
        _console(m2, con, b"sdlog cannote 1 r 7E8 0 8 0102030405060708",
                 settle=0.15)
        out = _console(m2, con, b"sdlog candrain", settle=0.3)
        assert b"OK candrain" in out
    st = _can_status(m2, con)
    # 1 per iteration, no more, no less
    assert st["files"] == files_before + N, st
    # keep-10: every opened file is either present or pruned
    out = _console(m2, con, b"sdlog canfiles")
    names = re.findall(rb"CANFILE (CAN\d{5}\.CRD)", out)
    assert len(names) == 10, names
    assert st["pruned"] == st["files"] - 10, st
    first = st["files"] - 9
    assert names == [b"CAN%05d.CRD" % i for i in range(first, st["files"] + 1)], names


def test_stop_gates_tap(m2console):
    """sdlog stop blocks the tap; sdlog start re-enables it."""
    m2, con = m2console
    before = _can_status(m2, con)
    _console(m2, con, b"sdlog stop")
    _console(m2, con, b"sdlog cannote 1 r 123 0 1 AA")
    st = _can_status(m2, con)
    assert st["frames"] == before["frames"], "tap must not push while stopped"
    _console(m2, con, b"sdlog start")
    _console(m2, con, b"sdlog cannote 1 r 123 0 1 AA")
    st = _can_status(m2, con)
    assert st["frames"] == before["frames"] + 1
