#!/usr/bin/env python3
"""P1 NRC 0x78 request-lifecycle verification (vA13.0).

Drives the firmware's 0x78 hold-open (isotp::requestMulti, vA13.0 P1-1)
through the UDS console + sim ECU.

Sim-ECU knob (requested in the sim thread — Grok's lane): a test-only
routine `uds 31 01 F0 <mode>` —
  mode 0x01: 7F 31 78 immediately, then 71 01 F0 01 (positive) after ~2 s
  mode 0x02: 7F 31 78, 7F 31 78, then the positive
  mode 0x03: 7F 31 78, then 7F 31 22 (final negative)
  mode 0x04: 7F 31 78, then silence (never answers)
Without the knob the sim ECU answers 7F 31 11 (serviceNotSupported) and
every test below skips cleanly.

Scenarios (per the approved P1 draft):
- 0x78 then positive after ~2 s -> final positive collected; the 0x78 is
  NOT reported as the answer (old behavior returned the 0x78 after the
  200 ms quiet window and dropped the real response).
- 0x78, 0x78 then positive -> each 0x78 restarts P2*; positive collected.
- 0x78 then final negative -> the final negative is returned.
- 0x78 then silence -> P2* expires and the stashed 0x78 is returned
  (previous behavior, as fallback).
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

    def drain(self, settle=0.3):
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


@pytest.fixture(scope="module")
def sims():
    for p in (M2_BIN, SB_BIN):
        assert os.path.isfile(p), "missing binary %s — run pio build first" % p
    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        assert wait_port(14001), "broker :14001 never came up"
        assert wait_port(14002), "broker :14002 never came up"

        sb = subprocess.Popen(
            [SB_BIN], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(sb)
        assert wait_port(18080, 25), "SuperB web never came up"

        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        yield {"m2": m2, "sb": sb, "broker": broker}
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


@pytest.fixture(scope="module")
def uds_console(sims):
    """Boot M2, switch to UDS mode, return (m2, PipeReader)."""
    m2 = sims["m2"]
    con = PipeReader(m2.stdout)
    deadline = time.time() + 20
    while time.time() < deadline:
        r, _, _ = select.select([con.fd], [], [], 0.3)
        if r:
            con.buf += os.read(con.fd, 4096)
        if b"M2-MULTIMODE" in con.buf:
            break
    assert b"M2-MULTIMODE" in con.buf, "no banner"
    con.buf = b""
    m2.stdin.write(b"mode uds\n")
    m2.stdin.flush()
    deadline = time.time() + 10
    while time.time() < deadline:
        r, _, _ = select.select([con.fd], [], [], 0.3)
        if r:
            con.buf += os.read(con.fd, 4096)
        if b"UDS mode" in con.buf:
            break
    assert b"UDS mode" in con.buf, "uds mode never came up"
    con.drain(0.2)
    # Routine control (0x31) needs ALLOW_DIAGNOSTIC_WRITE; the 0x78 knob is
    # a test-only routine, so escalate in the sim (grant 2, test-only).
    m2.stdin.write(b"cap grant 2\n")
    m2.stdin.flush()
    con.drain(0.2)
    return m2, con


def _cmd(m2, con, line: bytes, wait=0.6):
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    time.sleep(wait)
    return con.drain(0.4)


def _knob_present(uds_console):
    """Probe for the sim-ECU 0x78 knob; skip the module if absent."""
    m2, con = uds_console
    # NOTE (review fix 2026-10-19): the firmware silently stashes a received
    # 0x78 (hold-open), so the probe cannot look for the literal bytes
    # "7F 31 78" in the console output. Instead it waits out the knob's
    # ~2000 ms deferred positive: its arrival as the collected answer proves
    # the knob fired AND the 0x78 was stashed/held (old behavior would have
    # completed the request immediately and the late positive would never be
    # collected).
    out = _cmd(m2, con, b"uds 31 01 F0 01", wait=3.0)
    if b"7F 31 11" in out:
        pytest.skip("sim-ECU 0x78 knob absent (Grok's lane) — "
                    "got 7F 31 11 serviceNotSupported")
    assert b"71 01 F0 01" in out, \
        "unexpected knob response (want deferred positive 71 01 F0 01): %r" % out[-300:]
    return out


def test_p1_78_then_positive(uds_console):
    """0x78 then positive after ~2 s: the final positive must be collected.

    Old behavior: the 0x78 was returned after the 200 ms quiet window and
    the real response was dropped. New: the request stays open for P2*.
    """
    m2, con = uds_console
    _knob_present(uds_console)
    out = _cmd(m2, con, b"uds 31 01 F0 01", wait=4.0)
    assert b"71 01 F0 01" in out, \
        "final positive not collected after 0x78: %r" % out[-400:]
    print("PASS: P1 0x78 -> positive collected (not the 0x78)")


def test_p1_78_repeated(uds_console):
    """0x78, 0x78 then positive: each 0x78 restarts the P2* window."""
    m2, con = uds_console
    _knob_present(uds_console)
    out = _cmd(m2, con, b"uds 31 01 F0 02", wait=5.0)
    assert b"71 01 F0 01" in out, \
        "positive not collected after repeated 0x78: %r" % out[-400:]
    print("PASS: P1 repeated 0x78 -> positive collected")


def test_p1_78_then_negative(uds_console):
    """0x78 then a final negative: the final negative is the answer."""
    m2, con = uds_console
    _knob_present(uds_console)
    out = _cmd(m2, con, b"uds 31 01 F0 03", wait=4.0)
    assert b"7F 31 22" in out, \
        "final negative not returned after 0x78: %r" % out[-400:]
    print("PASS: P1 0x78 -> final negative returned")


def test_p1_78_silence(uds_console):
    """0x78 then silence: P2* expires, the stashed 0x78 is returned.

    Uses a shortened P2* (1500 ms) to keep the suite fast; restored after.
    """
    m2, con = uds_console
    _knob_present(uds_console)
    _cmd(m2, con, b"isotp set p2star 1500")
    try:
        out = _cmd(m2, con, b"uds 31 01 F0 04", wait=4.0)
        assert b"7F 31 78" in out, \
            "stashed 0x78 not returned after P2* silence: %r" % out[-400:]
        assert b"NO DATA" not in out or b"7F 31 78" in out, \
            "unexpected NO DATA: %r" % out[-400:]
    finally:
        _cmd(m2, con, b"isotp set p2star 5000")
    print("PASS: P1 0x78 -> silence returns stashed 0x78 (fallback)")
