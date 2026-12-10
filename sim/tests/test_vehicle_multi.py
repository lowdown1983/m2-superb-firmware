#!/usr/bin/env python3
"""vehicle_ecu multi-ECU + fire-and-forget broadcasts (slice 1).

Coverage:
  - ECU0 physical 7E0 → 7E8 (regression)
  - ECU1 physical 7E1 → 7E9
  - Functional 7DF → only ECU0 (7E8), not 7E9
  - 29-bit ECU1 physical 18DA11F1 → 18DAF111
  - Broadcasts default OFF (no frames on tick)
  - Broadcast on + tick → four IDs on Can0
  - Broadcast off restores silence
  - MF exact-count safety: with broadcasts left OFF, BS=1 still len==1
"""
import os
import select
import socket
import subprocess
import sys
import time

import pytest

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
M2_BIN = os.path.join(PROJ, ".pio/build/sim_m2/program")
SB_BIN = os.path.join(PROJ, ".pio/build/sim_superb/program")
BROKER = os.path.join(PROJ, "sim", "broker.py")


def wait_port(port, timeout=20):
    deadline = time.time() + timeout
    while time.time() < deadline:
        s = socket.socket()
        s.settimeout(0.5)
        try:
            s.connect(("127.0.0.1", port))
            s.close()
            return True
        except OSError:
            time.sleep(0.2)
        finally:
            s.close()
    return False


class PipeReader:
    def __init__(self, fobj):
        self.fd = fobj.fileno()
        self.buf = b""

    def expect(self, needle: bytes, timeout=12):
        deadline = time.time() + timeout
        while time.time() < deadline:
            i = self.buf.find(needle)
            if i >= 0:
                out = self.buf[:i + len(needle)]
                self.buf = self.buf[i + len(needle):]
                return out
            r, _, _ = select.select([self.fd], [], [], 0.2)
            if r:
                chunk = os.read(self.fd, 4096)
                if not chunk:
                    break
                self.buf += chunk
        raise AssertionError("timeout waiting for %r (tail %r)"
                             % (needle, self.buf[-400:]))

    def drain(self, settle=0.2):
        time.sleep(settle)
        while True:
            r, _, _ = select.select([self.fd], [], [], 0.05)
            if not r:
                break
            chunk = os.read(self.fd, 4096)
            if not chunk:
                break
            self.buf += chunk
        out = self.buf
        self.buf = b""
        return out


def send(m2, con, line: bytes, needle: bytes, timeout=10):
    con.drain(0.05)
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    return con.expect(needle, timeout=timeout)


def rx_frames(m2, con, bus=0):
    """Return list of 'ID#DATA' strings from can rx."""
    out = send(m2, con, b"can rx %d\n" % bus, b"OK rx", timeout=5)
    out += con.drain(0.15)
    frames = []
    for line in out.splitlines():
        line = line.strip()
        if b"#" in line and not line.startswith(b"OK"):
            frames.append(line.strip().decode("ascii", "replace"))
    return frames


@pytest.fixture(scope="module")
def multi_console():
    for p in (M2_BIN, SB_BIN):
        assert os.path.isfile(p), "missing binary %s — run pio build first" % p
    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        assert wait_port(14001), "broker not up"
        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT)
        procs.append(m2)
        sb = subprocess.Popen(
            [SB_BIN], cwd=PROJ,
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL)
        procs.append(sb)
        con = PipeReader(m2.stdout)
        con.expect(b"M2-MULTIMODE", timeout=20)
        con.drain(0.5)
        # Ensure broadcasts start OFF
        send(m2, con, b"vehicle broadcast off\n", b"OK broadcast off")
        yield m2, con
    finally:
        for p in reversed(procs):
            try:
                p.terminate()
                p.wait(timeout=3)
            except Exception:
                try:
                    p.kill()
                except Exception:
                    pass


def test_ecu0_physical_7e0(multi_console):
    """ECU0: 7E0 Mode01 PID 0C → response on 7E8."""
    m2, con = multi_console
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"can tx 0 7E0 02010C\n", b"OK tx")
    frames = rx_frames(m2, con, 0)
    assert any("7E8#" in f.upper() for f in frames), \
        "ECU0 physical expected 7E8, got %r" % frames
    print("PASS: ECU0 7E0 → 7E8")


def test_ecu1_physical_7e1(multi_console):
    """ECU1: 7E1 Mode01 PID 0C → response on 7E9."""
    m2, con = multi_console
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"can tx 0 7E1 02010C\n", b"OK tx")
    frames = rx_frames(m2, con, 0)
    assert any("7E9#" in f.upper() for f in frames), \
        "ECU1 physical expected 7E9, got %r" % frames
    assert not any("7E8#" in f.upper() for f in frames), \
        "ECU1 must not also answer on 7E8, got %r" % frames
    print("PASS: ECU1 7E1 → 7E9")


def test_functional_7df_only_ecu0(multi_console):
    """Functional 7DF → only ECU0 (7E8), never 7E9."""
    m2, con = multi_console
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"can tx 0 7DF 02010C\n", b"OK tx")
    frames = rx_frames(m2, con, 0)
    assert any("7E8#" in f.upper() for f in frames), \
        "functional must hit ECU0 7E8, got %r" % frames
    assert not any("7E9#" in f.upper() for f in frames), \
        "functional must NOT multi-respond on 7E9, got %r" % frames
    print("PASS: functional 7DF → ECU0 only")


def test_ecu1_29bit(multi_console):
    """ECU1 29-bit physical 18DA11F1 → 18DAF111."""
    m2, con = multi_console
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"can tx 0 18DA11F1 02010C\n", b"OK tx")
    frames = rx_frames(m2, con, 0)
    assert any("18DAF111" in f.upper() for f in frames), \
        "ECU1 29-bit expected 18DAF111, got %r" % frames
    print("PASS: ECU1 29-bit 18DA11F1 → 18DAF111")


def test_broadcast_default_off(multi_console):
    """tick with broadcasts OFF injects nothing."""
    m2, con = multi_console
    send(m2, con, b"vehicle broadcast off\n", b"OK broadcast off")
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"vehicle broadcast tick\n", b"OK tick")
    frames = rx_frames(m2, con, 0)
    assert frames == [], "broadcast off must not inject, got %r" % frames
    print("PASS: broadcast default/off → no frames on tick")


def test_broadcast_on_tick(multi_console):
    """broadcast on + tick → four Bolt-shaped IDs on Can0."""
    m2, con = multi_console
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"vehicle broadcast on\n", b"OK broadcast on")
    send(m2, con, b"vehicle broadcast tick\n", b"OK tick")
    frames = rx_frames(m2, con, 0)
    ids = set()
    for f in frames:
        # "C9#..." or "0C9#..." or "3E9#..."
        part = f.split("#")[0].replace("ext:", "").strip().upper()
        ids.add(part)
    # normalize: 0C9 → C9 for comparison flexibility
    norm = set()
    for x in ids:
        norm.add(x.upper().lstrip("0") or "0")
    for need in ("C9", "3E9", "1A1", "1F5"):
        assert need in norm or need in ids, \
            "missing broadcast %s in %r (norm=%r)" % (need, frames, norm)
    assert len(frames) == 4, "expected 4 broadcast frames, got %r" % frames
    # Review fix: payloads must decode per BOLT_EV_TEST.md (parked-idle set).
    by_id = {}
    for f in frames:
        raw_id, _, data = f.partition("#")
        by_id[raw_id.strip().upper().lstrip("0") or "0"] = data.strip().upper()
    assert by_id.get("C9") == "C00BB80000000000", \
        "0x0C9 must be ign ON + 750 rpm, got %r" % by_id
    assert by_id.get("1F5", "")[8:10] == "01", \
        "0x1F5 d[4] must be 1 (Park), got %r" % by_id
    # restore OFF so later tests stay clean
    send(m2, con, b"vehicle broadcast off\n", b"OK broadcast off")
    print("PASS: broadcast on+tick → 4 frames %r" % frames)


def test_broadcast_off_restores_silence(multi_console):
    m2, con = multi_console
    send(m2, con, b"vehicle broadcast off\n", b"OK broadcast off")
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"vehicle broadcast tick\n", b"OK tick")
    frames = rx_frames(m2, con, 0)
    assert frames == [], "after off, tick must be silent, got %r" % frames
    print("PASS: broadcast off restores silence")


def test_cross_ecu_fc_rejected(multi_console):
    """Review fix: an FC on ECU1's address must not continue ECU0's transfer."""
    m2, con = multi_console
    send(m2, con, b"vehicle broadcast off\n", b"OK broadcast off")
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"can tx 0 7E0 0322F190\n", b"OK tx")
    rx_frames(m2, con, 0)  # consume FF
    send(m2, con, b"can tx 0 7E1 300000\n", b"OK tx")  # FC on ECU1, wrong owner
    frames = rx_frames(m2, con, 0)
    assert frames == [], "cross-ECU FC must not emit CFs, got %r" % frames
    send(m2, con, b"can tx 0 7E0 300000\n", b"OK tx")  # FC on ECU0, BS=0
    frames = rx_frames(m2, con, 0)
    assert len(frames) == 2, "owner FC must emit both CFs, got %r" % frames
    print("PASS: cross-ECU FC rejected, owner FC continues")


def test_mf_bs1_still_exact_with_bcast_off(multi_console):
    """Safety: broadcasts OFF does not disturb MF BS=1 exact count."""
    m2, con = multi_console
    send(m2, con, b"vehicle broadcast off\n", b"OK broadcast off")
    send(m2, con, b"can rx 0\n", b"OK rx")
    send(m2, con, b"can tx 0 7E0 0322F190\n", b"OK tx")
    rx_frames(m2, con, 0)  # consume FF
    send(m2, con, b"can tx 0 7E0 300100\n", b"OK tx")  # BS=1
    frames1 = rx_frames(m2, con, 0)
    assert len(frames1) == 1, "BS=1 must still be exact 1 CF, got %r" % frames1
    print("PASS: MF BS=1 exact count with bcast off")
