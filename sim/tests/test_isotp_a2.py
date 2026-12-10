#!/usr/bin/env python3
"""A2 ISO-TP hardening verification (vA10.0).

Drives the firmware's own ISO-TP stack through the UDS console + sim ECU:

- A2-1 FC-per-block: `isotp set bs 1`, then `uds 22 F1 90` (VIN = FF + 2 CFs).
  The sim ECU sends CF1 then waits for a second FC. Without the fix the
  transfer stalls at the N_Cr watchdog; with it the full 17-byte VIN
  reassembles.
- A2-3 TesterPresent suppress bit: `uds tp 100` enables the keepalive. The
  sim ECU answers 0x3E only when the suppress bit is clear (B1 behavior:
  `if (req[1] == 0x80) return true;`). Observed via `busstat`: with the fix
  (0x3E 0x80) txFrames rises and rxFrames stays 0.
- A2-4 P2/P2* adoption: `uds 10 03` (ECU replies 50 03 0032 01F4, B1 fixture),
  then `isotp show` must report the adopted p2=50 / p2*=5000.

A2-2 (FC WAIT restarts N_Bs): `vehicle faultresp waitfc <N>` makes the
sim ECU emit N WAIT FCs then CTS on the next request-side multi-frame.
Covered by `test_a2_wait_fc` (waitfc 1 → transfer proceeds) and the P2
waitfc suite (2 OK / 3 timeout at the firmware consecutive-WAIT cap).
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
    # Multi-frame WRITE requests (0x2E) need ALLOW_DIAGNOSTIC_WRITE;
    # escalate in the sim (grant 2, test-only) — cf. test_isotp_p1_78.
    m2.stdin.write(b"cap grant 2\n")
    m2.stdin.flush()
    con.drain(0.2)
    return m2, con


def _cmd(m2, con, line: bytes, wait=0.6):
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    time.sleep(wait)
    return con.drain(0.4)


def test_a2_fc_per_block(uds_console):
    """A2-1: BS=1 advertised; VIN (FF + 2 CFs) must fully reassemble.

    The sim ECU sends CF1 then waits for a second FC. Before the fix the
    M2 never re-sent FC, so CF2 (VIN tail "0001") never arrived and the
    N_Cr watchdog fired.
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"isotp set bs 1")
    assert b"OK" in out, "isotp set bs 1 failed: %r" % out[-200:]
    out = _cmd(m2, con, b"isotp show")
    assert b"bs=1" in out, "bs not applied: %r" % out[-200:]
    out = _cmd(m2, con, b"uds 22 F1 90")
    assert b"NO DATA" not in out, "transfer stalled: %r" % out[-400:]
    # Full 17-char VIN; the tail "0001" rides in CF2, which only arrives
    # after the second Flow Control.
    assert b"5100001" in out, "VIN tail missing — FC-per-block broken: %r" % out[-400:]
    _cmd(m2, con, b"isotp set bs 0")  # restore default
    print("PASS: A2-1 FC re-sent per block, full VIN reassembled")


def test_a2_tester_present_suppressed(uds_console):
    """A2-3: keepalive uses 0x3E 0x80; the ECU must not answer it.

    Observable via busstat: each keepalive is 1 TX frame. With the suppress
    bit set the sim ECU sends no response (B1 behavior), so rxFrames stays 0.
    Before the fix (0x3E 0x00) the ECU answered every keepalive with 7E 00.
    """
    m2, con = uds_console
    import re
    _cmd(m2, con, b"busstat reset")
    out = _cmd(m2, con, b"uds tp 100")
    assert b"Tester-present every 100" in out, "tp not enabled: %r" % out[-200:]
    time.sleep(1.6)  # keepalive transact blocks ~500 ms with no response
    _cmd(m2, con, b"uds tp off")
    out = _cmd(m2, con, b"busstat")
    m = re.search(rb"CAN0:\s+(\d+)\s+(\d+)", out)
    assert m, "no CAN0 stats line: %r" % out[-300:]
    tx, rx = int(m.group(1)), int(m.group(2))
    assert tx >= 2, "keepalive never fired (tx=%d): %r" % (tx, out[-300:])
    assert rx == 0, \
        "ECU answered %d keepalive(s) — suppress bit not set: %r" % (rx, out[-300:])
    print("PASS: A2-3 TesterPresent suppressed (tx=%d, rx=%d)" % (tx, rx))


def test_a2_p2_p2star_adopted(uds_console):
    """A2-4: 0x50's P2/P2* bytes land in the ISO-TP default config.

    The B1 fixture (50 03 0032 01F4 -> P2=50, P2*=5000) coincides with the
    firmware defaults, so the test pre-seeds different values first — the
    assertion only passes if the 0x50 actually overwrites them.
    """
    m2, con = uds_console
    _cmd(m2, con, b"isotp set p2 111")
    _cmd(m2, con, b"isotp set p2star 2222")
    out = _cmd(m2, con, b"isotp show")
    assert b"p2=111" in out and b"p2*=2222" in out, \
        "pre-seed failed: %r" % out[-200:]
    out = _cmd(m2, con, b"uds 10 03")
    assert b"NO DATA" not in out, "no 0x50: %r" % out[-300:]
    out = _cmd(m2, con, b"isotp show")
    # B1 fixture: 50 03 0032 01F4 -> P2 = 50 ms, P2* = 500 x 10 ms.
    assert b"p2=50" in out, "P2 not adopted (still 111?): %r" % out[-200:]
    assert b"p2*=5000" in out, "P2* not adopted (still 2222?): %r" % out[-200:]
    print("PASS: A2-4 P2/P2* adopted from 0x50")


def test_a2_wait_fc(uds_console):
    """A2-2: one WAIT FC restarts N_Bs; transfer still completes (no FC_TIMEOUT).

    Arms waitfc 1, sends a multi-frame UDS request so the firmware TX path
    waits for FC. Sim ECU emits WAIT then CTS. Firmware must restart N_Bs
    on WAIT and accept the subsequent CTS (isotp.cpp A2-2 fix).
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp waitfc 1")
    assert b"OK" in out, "waitfc arm failed: %r" % out[-200:]
    # Multi-frame request (>7 bytes total after service)
    payload = b"uds 2E F1 90 " + b"55 " * 20
    _cmd(m2, con, payload.strip(), wait=1.0)  # arm-confirm warning
    out = _cmd(m2, con, payload.strip(), wait=5.0)  # identical repeat executes
    assert len(out) > 0, "A2-2 waitfc1: empty output (possible hang)"
    print("A2-2 waitfc1 characterize: %r" % out[-300:])
    assert b"NO DATA" not in out and b"RX 7E8" in out, \
        "A2-2 waitfc1: transfer did not complete after 1 WAIT: %r" % out[-300:]
    # Console still alive
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2,         "A2-2: follow-up TesterPresent failed: %r" % out2[-300:]
    print("PASS: A2-2 waitfc 1 → N_Bs restarted, transfer resolved, no hang")
