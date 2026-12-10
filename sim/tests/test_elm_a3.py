#!/usr/bin/env python3
"""A3 ELM/STN emulation verification (vA11.0).

Drives the ELM AT channel over the SuperB BT shim (:14024):

- A3-1 ATRV: must return the measured V_SENSE voltage, not the hardcoded
  "12.4V". The sim returns the documented 12600 mV test double -> "12.6V".
- A3-2 SEARCHING...: after ATZ (protocol reset), the first OBD request must
  print SEARCHING... before the response, like a genuine ELM327.
- A3-3 ATRD: with no bus traffic it must answer NO DATA within the bounded
  wait (~2000 ms) instead of hanging; with broadcast traffic it returns
  exactly one frame.
"""
import os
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
        time.sleep(1.5)  # boot; M2 boots into ELM327 mode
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


def _bt(cmd: bytes, timeout=15):
    """Send one ELM command over the BT shim; read until the '>' prompt."""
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


def test_a3_atrv_real_voltage(sims):
    """A3-1: ATRV returns the measured voltage, not hardcoded 12.4V."""
    out = _bt(b"ATRV\r")
    assert b"12.4V" not in out, "ATRV still hardcoded: %r" % out[-200:]
    # Sim test double: mmGetVoltageCb returns 12600 mV -> "12.6V".
    assert b"12.6V" in out, "expected measured 12.6V, got %r" % out[-200:]
    print("PASS: A3-1 ATRV returns measured voltage")


def test_a3_searching_on_autodetect(sims):
    """A3-2: first OBD request after ATZ prints SEARCHING..."""
    out = _bt(b"ATZ\r", timeout=10)
    assert b"ELM327" in out, "ATZ failed: %r" % out[-200:]
    out = _bt(b"0100\r", timeout=25)
    assert b"SEARCHING..." in out, \
        "no SEARCHING... on auto-detect: %r" % out[-300:]
    assert b"41 00" in out or b"4100" in out, \
        "probe got no 0100 response after SEARCHING...: %r" % out[-300:]
    print("PASS: A3-2 SEARCHING... printed during auto-detect")


def test_a3_atrd_no_traffic(sims):
    """A3-3: ATRD with a quiet bus answers NO DATA within the bounded wait."""
    start = time.time()
    out = _bt(b"ATRD\r", timeout=12)
    elapsed = time.time() - start
    assert b"NO DATA" in out, "ATRD did not answer NO DATA: %r" % out[-300:]
    assert elapsed < 10, "ATRD took too long (hung?): %.1fs" % elapsed
    assert elapsed >= 1.5, \
        "ATRD returned in %.1fs — the 2000 ms bounded wait was not honored" % elapsed
    # vA12.0 (review): exactly one prompt — reply() already ends with prompt().
    assert out.count(b">") == 1, "doubled prompt in ATRD reply: %r" % out[-300:]
    print("PASS: A3-3 ATRD bounded wait -> NO DATA in %.1fs" % elapsed)


def test_a3_atrd_one_frame(sims):
    """A3-3: ATRD with traffic returns exactly one frame, then exits."""
    m2 = sims["m2"]
    m2.stdin.write(b"vehicle broadcast on\n")
    m2.stdin.flush()
    time.sleep(0.3)
    m2.stdin.write(b"vehicle broadcast tick\n")
    m2.stdin.flush()
    time.sleep(0.3)
    start = time.time()
    out = _bt(b"ATRD\r", timeout=12)
    elapsed = time.time() - start
    assert b"NO DATA" not in out, "ATRD missed the broadcast traffic: %r" % out[-300:]
    assert elapsed < 5, "ATRD was slow with traffic present: %.1fs" % elapsed
    # One frame: exactly one hex-data line before the prompt. The monitor
    # prints frames as space-separated hex bytes ("C0 0B B8 ...").
    import re
    frames = [l for l in out.split(b"\r")
              if re.fullmatch(rb"[0-9A-Fa-f]{2}( [0-9A-Fa-f]{2})+", l.strip())]
    assert len(frames) == 1, \
        "ATRD should return exactly 1 frame, got %d: %r" % (len(frames), out[-300:])
    print("PASS: A3-3 ATRD returned exactly 1 frame in %.1fs" % elapsed)
