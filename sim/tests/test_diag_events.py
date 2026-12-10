#!/usr/bin/env python3
"""D8: diagnostic-event lines reach the SD log (D1-D7 verification).

The property under test is the ALWAYS-ON SD mirror: with `debug off`
(the default), every dbg:: line is still queued to the SD log. The
SIM_M2 sdlog stub keeps the queue in RAM; the sim-only `sdlog evdump`
console hook peeks it (D-F1). Each test drives one mode, performs the
action, and asserts the group's event lines in the evdump output.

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

    def expect(self, needle, timeout=20):
        deadline = time.time() + timeout
        while time.time() < deadline:
            r, _, _ = select.select([self.fd], [], [], 0.3)
            if r:
                self.buf += os.read(self.fd, 4096)
            if needle in self.buf:
                return True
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
        assert wait_port(18080, 25), "SuperB web never came up"

        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        con = PipeReader(m2.stdout)
        assert con.expect(b"M2-MULTIMODE", timeout=25), "no M2 banner"
        con.drain(0.2)
        yield {"m2": m2, "con": con, "sb": sb, "broker": broker}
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


def _cmd(sims, line: bytes, wait=0.8) -> bytes:
    m2, con = sims["m2"], sims["con"]
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    time.sleep(wait)
    return con.drain(0.4)


def _evdump(sims) -> bytes:
    return _cmd(sims, b"sdlog evdump", wait=0.6)


def _mode(sims, name: bytes, marker: bytes):
    out = _cmd(sims, b"mode " + name, wait=1.2)
    assert marker in out or b"Switched to mode" in out \
        or b"Already in that mode" in out, \
        "mode %s never came up: %r" % (name, out[-300:])
    return out


def test_d7_mode_line(sims):
    """D7 (regression pin): a console mode switch lands a MODE line."""
    _mode(sims, b"uds", b"UDS mode")
    dump = _evdump(sims)
    assert b"MODE " in dump and b" -> " in dump, \
        "D7: no MODE line in evdump: %r" % dump[-400:]
    print("PASS: D7 MODE line in SD event queue")


def test_d2_uds_events(sims):
    """D2: UDS transaction + session + raw-0x34 refusal lines."""
    _mode(sims, b"uds", b"UDS mode")
    _cmd(sims, b"uds 10 03", wait=1.5)
    dump = _evdump(sims)
    assert b"[uds] TX" in dump, "D2: no [uds] TX line: %r" % dump[-400:]
    assert b"[uds] session -> 0x3" in dump, \
        "D2: no session-adopt line: %r" % dump[-400:]
    _cmd(sims, b"uds 34", wait=1.0)
    dump = _evdump(sims)
    assert b"refused raw svc 0x34" in dump, \
        "D2: no raw-svc refusal line: %r" % dump[-400:]
    print("PASS: D2 [uds] TX/outcome + raw 0x34 refusal lines")


def test_d1_isotp_fc_reason(sims):
    """D1: FC OVFLW surfaces its distinct [isotp] reason line."""
    _mode(sims, b"uds", b"UDS mode")
    _cmd(sims, b"cap grant 2", wait=0.5)  # ALLOW_DIAGNOSTIC_WRITE (0x2E)
    out = _cmd(sims, b"vehicle faultresp badfc 2", wait=0.6)
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    payload = b"uds 2E F1 90 " + b"77 " * 20
    _cmd(sims, payload.strip(), wait=1.0)   # arm-confirm warning
    _cmd(sims, payload.strip(), wait=3.0)   # identical repeat executes
    dump = _evdump(sims)
    assert b"[isotp] FC_TIMEOUT: FC OVFLW (FS=2)" in dump, \
        "D1: no OVFLW reason line: %r" % dump[-500:]
    print("PASS: D1 [isotp] FC OVFLW reason line")


def test_d3_prog_events(sims):
    """D3: PROG interlock refusal, arm, and abort lines."""
    _mode(sims, b"prog", b"PROG mode")
    _cmd(sims, b"prog bus 0", wait=0.5)  # addressing configured
    _cmd(sims, b"prog download 1000 100", wait=0.8)
    dump = _evdump(sims)
    assert b"[prog] refused: not armed" in dump, \
        "D3: no not-armed refusal: %r" % dump[-400:]
    _cmd(sims, b"prog arm", wait=0.5)
    _cmd(sims, b"prog abort", wait=0.5)
    dump = _evdump(sims)
    assert b"[prog] armed (120 s window)" in dump, \
        "D3: no armed line: %r" % dump[-400:]
    assert b"[prog] abort: user abort (user)" in dump, \
        "D3: no abort line: %r" % dump[-400:]
    print("PASS: D3 [prog] refused/armed/abort lines")


def test_d4_obd2_events(sims):
    """D4: poller start line with interval/PID context."""
    _mode(sims, b"obd2", b"OBD2")
    _cmd(sims, b"obd2 start", wait=0.8)
    dump = _evdump(sims)
    assert b"[obd2] poller started: interval " in dump, \
        "D4: no poller-started line: %r" % dump[-400:]
    _cmd(sims, b"obd2 stop", wait=0.5)
    dump = _evdump(sims)
    assert b"[obd2] poller stopped: console stop" in dump, \
        "D4: no poller-stopped line: %r" % dump[-400:]
    print("PASS: D4 [obd2] poller started/stopped lines")


def test_d5_mitm_events(sims):
    """D5: rule added, table full, and the exit stats summary."""
    _mode(sims, b"mitm", b"mitm")
    for i in range(8):
        out = _cmd(sims, ("mitm rule add %X FFF both pass" % (0x100 + i)).encode(),
                   wait=0.4)
    dump = _evdump(sims)
    assert b"[mitm] rule added [0]" in dump, \
        "D5: no rule-added line: %r" % dump[-400:]
    _cmd(sims, b"mitm rule add 7FF FFF both pass", wait=0.5)  # 9th rule
    dump = _evdump(sims)
    assert b"[mitm] rule table full (8)" in dump, \
        "D5: no table-full line: %r" % dump[-400:]
    _mode(sims, b"m2ret", b"M2RET")
    dump = _evdump(sims)
    assert b"[mitm] exit: fwd A->B=" in dump, \
        "D5: no exit summary line: %r" % dump[-400:]
    print("PASS: D5 [mitm] rule added/full + exit summary lines")


def _bt(cmd: bytes, timeout=15) -> bytes:
    """Send one ELM/ST command over the BT shim; read until '>' prompt."""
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


def test_d6_stn_events(sims):
    """D6: bogus ST command answers '?' and logs the unsupported line."""
    _mode(sims, b"stn", b"STN")
    assert wait_port(BT_PORT, 25), "SuperB BT shim :14024 never came up"
    time.sleep(1.0)  # let the bridge settle into STN mode
    resp = _bt(b"STZZ\r")
    assert b"?" in resp, "D6: STZZ did not answer '?': %r" % resp[-200:]
    dump = _evdump(sims)
    assert b"[stn] STZZ unsupported -> ?" in dump, \
        "D6: no unsupported line: %r" % dump[-400:]
    print("PASS: D6 [stn] unsupported line")
