#!/usr/bin/env python3
"""P2-2 AE-aware responder round-trip.

Configures the firmware for EXTENDED addressing (addrtype 3) with a known
AE byte, then issues a short UDS request.  Without the sim AE responder
the request is ignored (PCI parse fails) and the console reports NO DATA
/ timeout.  With the responder the AE is echoed, the firmware accepts the
frame, and the positive response is collected.

Requires: pio run -e sim_m2 -e sim_superb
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
    return m2, con


def _cmd(m2, con, line: bytes, wait=0.6):
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    time.sleep(wait)
    return con.drain(0.4)


def test_ae_roundtrip_session_control(uds_console):
    """EXTENDED addressing: request with AE → response with AE → collected.

    Without the sim AE responder the firmware's AE-prefixed frames are
    ignored by the ECU and the console times out / reports NO DATA.
    """
    m2, con = uds_console
    # EXTENDED = 3, AE = 0xF1 (arbitrary non-zero target address)
    out = _cmd(m2, con, b"isotp set addrtype 3")
    out = _cmd(m2, con, b"isotp set addrext f1")
    out = _cmd(m2, con, b"uds 10 01", wait=2.0)
    assert b"50 01" in out, \
        "AE round-trip failed (want 50 01 session response): %r" % out[-400:]
    assert b"NO DATA" not in out, \
        "AE round-trip got NO DATA (sim did not echo AE?): %r" % out[-400:]
    print("PASS: P2-2 AE round-trip session control collected")


def test_ae_roundtrip_tester_present(uds_console):
    """Same AE path with TesterPresent (shorter payload)."""
    m2, con = uds_console
    _cmd(m2, con, b"isotp set addrtype 3")
    _cmd(m2, con, b"isotp set addrext a5")
    out = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out, \
        "AE TesterPresent failed (want 7E 00): %r" % out[-400:]
    print("PASS: P2-2 AE round-trip TesterPresent collected")


def test_normal_framing_still_works(uds_console):
    """Regression: after AE tests, normal (addrtype AUTO/0) still answers."""
    m2, con = uds_console
    _cmd(m2, con, b"isotp set addrtype 0")
    _cmd(m2, con, b"isotp set addrext 0")
    out = _cmd(m2, con, b"uds 10 01", wait=2.0)
    assert b"50 01" in out, \
        "normal framing regression after AE tests: %r" % out[-400:]
    print("PASS: P2-2 normal framing still works after AE")
