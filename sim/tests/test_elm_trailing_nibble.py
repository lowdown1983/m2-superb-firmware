#!/usr/bin/env python3
"""ELM trailing-nibble tolerance (vA20.0): one trailing hex nibble forgiven
in the ELM OBD path only (obdRequest), per the parked edit list
~/workspace/your_files/elm-trailing-nibble-tolerance-edit-list.md.

T1: 0100F returns the same 4100 bitfield as plain 0100 (not '?').
T2: 22F810F reply byte-identical to 22F810 (echo OFF, so the comparison
    is exact; proves the nibble is dropped, not reinterpreted).
T3: 0100Z answers '?' (non-hex trailing stays rejected).
T4: 'F' alone answers '?' (drop-to-empty stays rejected).
T5: even-length regression is covered by existing test_g / test_f in
    test_vehicle_elm.py; run both files in the same gate run.

Negative control: pre-fix tree fails T1 and T2 with '?' while T3/T4 pass.

Requires: pio run -e sim_m2 -e sim_superb (binaries under .pio/build/).
Same process-fixture pattern as test_vehicle_elm.py.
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
BT_PORT = 14024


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

    def expect(self, needle: bytes, timeout=15):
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
                             % (needle, self.buf[-200:]))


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
        assert wait_port(18080, 25), "SuperB web :18080 never came up"
        assert wait_port(BT_PORT, 25), "SuperB BT shim :14024 never came up"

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


def _bt_session(cmd: bytes, timeout=12):
    """Send one ELM command over the BT shim; return response bytes."""
    s = socket.create_connection(("127.0.0.1", BT_PORT), timeout=10)
    try:
        s.settimeout(0.5)
        s.sendall(cmd)
        deadline = time.time() + timeout
        buf = b""
        while time.time() < deadline:
            try:
                chunk = s.recv(1024)
            except socket.timeout:
                if b">" in buf:
                    break
                continue
            if not chunk:
                break
            buf += chunk
            if b">" in buf:
                break
        return buf
    finally:
        s.close()


def _line_setup():
    """Echo OFF (exact reply comparison) + protocol 6. Safe to repeat:
    ELM settings are global engine state, not per BT connection."""
    buf = _bt_session(b"ATE0\r")
    assert b">" in buf, "ATE0 failed: %r" % buf[-200:]
    buf = _bt_session(b"ATSP6\r")
    assert b"OK" in buf or b">" in buf, "ATSP6 failed: %r" % buf[-200:]


def _setup(sims):
    """Boot into ELM mode (boot default is elm327; be explicit), then line setup."""
    m2 = sims["m2"]
    con = PipeReader(m2.stdout)
    con.expect(b"M2-MULTIMODE", timeout=20)
    m2.stdin.write(b"mode elm327\n")
    m2.stdin.flush()
    time.sleep(0.5)
    _line_setup()


def test_t1_0100f_matches_0100(sims):
    """T1: 0100F returns the same 4100 bitfield as plain 0100."""
    _setup(sims)
    plain = _bt_session(b"0100\r", timeout=15)
    assert b"41" in plain and b"08" in plain and b"3A" in plain, \
        "plain 0100 did not return the bitfield (got %r)" % plain[-300:]
    forgiven = _bt_session(b"0100F\r", timeout=15)
    assert forgiven == plain, \
        "0100F reply differs from 0100 (0100F %r vs 0100 %r)" \
        % (forgiven[-300:], plain[-300:])
    assert b"?" not in forgiven.replace(b">", b""), \
        "0100F answered '?' (got %r)" % forgiven[-300:]
    print("PASS: 0100F -> same 4100 bitfield as 0100")


def test_t2_22f810f_matches_22f810(sims):
    """T2: 22F810F reply byte-identical to 22F810 (nibble dropped)."""
    _line_setup()
    base = _bt_session(b"22F810\r", timeout=15)
    # Non-vacuous guard: if the base reply were itself '?', equality
    # would prove nothing. NO DATA or a real response both pass this.
    assert b"?" not in base, \
        "22F810 base reply is '?' — T2 cannot distinguish (got %r)" % base[-300:]
    forgiven = _bt_session(b"22F810F\r", timeout=15)
    assert forgiven == base, \
        "22F810F reply differs from 22F810 (F %r vs plain %r)" \
        % (forgiven[-300:], base[-300:])
    print("PASS: 22F810F -> byte-identical to 22F810 (%r)" % base[-200:])


def test_t3_0100z_rejected(sims):
    """T3: 0100Z (non-hex trailing) still answers '?'."""
    _line_setup()
    buf = _bt_session(b"0100Z\r", timeout=15)
    assert b"?" in buf, "0100Z should answer '?' (got %r)" % buf[-300:]
    assert b"41" not in buf, "0100Z must not return data (got %r)" % buf[-300:]
    print("PASS: 0100Z -> ?")


def test_t4_single_nibble_rejected(sims):
    """T4: 'F' alone (drop-to-empty) still answers '?'."""
    _line_setup()
    buf = _bt_session(b"F\r", timeout=15)
    assert b"?" in buf, "single 'F' should answer '?' (got %r)" % buf[-300:]
    print("PASS: F -> ?")
