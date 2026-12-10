#!/usr/bin/env python3
"""Tier B (B5) txsched gates, via the sim console — the only Tier B
paths in this change set that the sim harness can observe.

Covered here (console-visible, no hardware needed):
  - TX slot add/start require ALLOW_TRANSMIT (MITM READ_ONLY refuses).
  - Mode switches suspend TX-enabled slots (restart explicitly).
  - TX firing is suppressed while the current mode is PROG.

NOT covered here, honestly: S-pin restore (sim has no GPIO), the EFC
FRDY timeout (sim has no EFC), button cycling (sim has no button),
HARNESS loopback gating (needs the physical loopback pair), and the
mm-autodet deferral (the divert pump inside a sim mode loop is covered
by test_f1_deferred_switch.py for switches; autodet itself is a
multi-second blocking scan). Those stay bench/field items.

Harness: boots broker + sim_superb + sim_m2 like test_vehicle_uds
and drives the USB console. Tests share one module console, so each
test clears the scheduler and sets its own mode explicitly.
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
                             % (needle, self.buf[-300:]))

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
def console():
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


def _send(m2, con, line: bytes, needle: bytes, timeout=15) -> bytes:
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    out = con.expect(needle, timeout=timeout)
    out += con.drain(0.5)
    return out


def _slot_row(m2, con, idx: int) -> list:
    out = _send(m2, con, b"txsched list",
                b"slot bus id period offset count active fires")
    for line in out.split(b"\n"):
        toks = line.split()
        if toks and toks[0] == str(idx).encode():
            return toks
    raise AssertionError("slot %d not listed: %r" % (idx, out[-300:]))


def test_t1_mitm_readonly_refuses_and_switch_suspends(console):
    """ELM (DIAGNOSTIC_WRITE) can add a TX slot; switching to MITM
    (READ_ONLY) suspends it; add/start in MITM are refused until a
    TRANSMIT grant, after which an explicit start re-arms it."""
    m2, con = console
    # Fixture boots into ELM327, so a bare `mode elm327` would print
    # "Already in that mode." instead of the mode name. Switch away
    # and back to guarantee ELM mode regardless of boot mode.
    _send(m2, con, b"mode m2ret", b"m2ret")
    _send(m2, con, b"mode elm327", b"elm327")
    _send(m2, con, b"txsched clear", b"Scheduler cleared.")
    _send(m2, con, b"txsched add 0 7DF 1000 010C", b"Slot 0")
    out = _send(m2, con, b"mode mitm", b"Switched to mode: mitm")
    assert b"TX slots suspended on mode switch" in out, \
        "switch did not report suspension: %r" % out[-300:]
    row = _slot_row(m2, con, 0)
    assert row[6] == b"off", "slot not suspended after switch: %r" % row
    # MITM default grant is READ_ONLY: add and start both refuse.
    out = _send(m2, con, b"txsched add 0 7DF 1000", b"REFUSED")
    assert b"txsched add" in out and b"ALLOW_TRANSMIT" in out, \
        "add refusal missing grant detail: %r" % out[-300:]
    _send(m2, con, b"txsched start 0",
          b"Refused: txsched start needs ALLOW_TRANSMIT.")
    row = _slot_row(m2, con, 0)
    assert row[6] == b"off", "refused start re-armed the slot: %r" % row
    # MITM ceiling is TRANSMIT: escalate, then an explicit start works.
    _send(m2, con, b"cap grant 1", b"Grant now: ALLOW_TRANSMIT")
    _send(m2, con, b"txsched start 0", b"OK")
    row = _slot_row(m2, con, 0)
    assert row[6] == b"on", "explicit start did not re-arm: %r" % row
    _send(m2, con, b"txsched clear", b"Scheduler cleared.")
    _send(m2, con, b"mode elm327", b"elm327")


def test_t2_prog_suppresses_tx_firing(console):
    """A TX slot added while in PROG never fires while PROG is
    current: after its due time it is still listed active with zero
    fires (suppressed, not consumed — not a bus-absence artifact,
    since fire() would otherwise count the attempt)."""
    m2, con = console
    _send(m2, con, b"mode prog", b"Switched to mode: prog")
    _send(m2, con, b"txsched clear", b"Scheduler cleared.")
    # One-shot (period 0), count 1, due after 200 ms.
    _send(m2, con, b"txsched add 0 7DF 0 010C 1 200", b"Slot 0")
    time.sleep(1.5)
    row = _slot_row(m2, con, 0)
    assert row[6] == b"on", "suppressed slot deactivated: %r" % row
    assert row[7] == b"0", "slot fired in PROG mode: %r" % row
    _send(m2, con, b"txsched clear", b"Scheduler cleared.")
    _send(m2, con, b"mode elm327", b"elm327")
