#!/usr/bin/env python3
"""vA16.0 (ATMR fix): monitor-exit drain — no phantom commands, no lag.

E1: breaking a monitor (ATMA/ATMR/ATMT, STN STM/STMA/...) with a typed
command used to eat the first byte as the break and parse the REST of
the line as a phantom command, shifting every later reply by one
exchange (B2 oracle cascade, 2026-10-18). The firmware now drains the
interrupting line on exit (drained bytes discarded) and resets the
line state. E2: bare ATMR/ATMT (no hh byte) answers '?'.

Pairing ledger: every completed exchange in this module records one
command and counts the '>' prompts actually seen; the final test
asserts they match exactly — N commands, N replies, no shift.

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

LEDGER = {"exchanges": 0, "prompts": 0}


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
        assert wait_port(BT_PORT, 25), "SuperB BT shim :14024 never came up"

        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        con = PipeReader(m2.stdout)
        assert con.expect(b"M2-MULTIMODE", timeout=25), "no M2 banner"
        con.drain(0.2)
        ctx = {"m2": m2, "con": con, "sb": sb, "broker": broker}
        # Lock the CAN protocol (auto-detect against the sim ECU) so the
        # monitor commands have a protocol to monitor.
        sess = BtSession()
        out = exchange(sess, b"0100\r", timeout=25)
        assert b"41 00" in out, "protocol lock failed: %r" % out[-300:]
        sess.close()
        yield ctx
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


class BtSession:
    """One persistent BT-shim connection with prompt-delimited reads."""

    def __init__(self):
        self.s = socket.create_connection(("127.0.0.1", BT_PORT), timeout=10)
        self.s.settimeout(0.2)
        self.buf = b""

    def send(self, data: bytes):
        self.s.sendall(data)

    def _pump(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            try:
                chunk = self.s.recv(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if not chunk:
                break
            self.buf += chunk

    def read_reply(self, timeout=10) -> bytes:
        """Read through the next '>' prompt; return it and count it."""
        deadline = time.time() + timeout
        while True:
            i = self.buf.find(b">")
            if i >= 0:
                out = self.buf[:i + 1]
                self.buf = self.buf[i + 1:]
                LEDGER["prompts"] += out.count(b">")
                return out
            if time.time() >= deadline:
                raise AssertionError(
                    "no prompt within %ss; buffered=%r" % (timeout, self.buf[-300:]))
            self._pump(0.2)

    def expect_quiet(self, seconds=0.7):
        """Nothing more may arrive — a phantom reply would land here."""
        self._pump(seconds)
        assert self.buf == b"", \
            "unexpected extra output (phantom command?): %r" % self.buf[-300:]

    def expect_monitoring(self, seconds=1.0):
        """Monitor is running: bytes may flow (echo/frames), no prompt."""
        self._pump(seconds)
        assert b">" not in self.buf, \
            "prompt arrived while monitor should be running: %r" % self.buf[-300:]
        self.buf = b""  # discard echo/frame noise

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


def exchange(sess, data: bytes, timeout=10) -> bytes:
    """One command -> exactly one prompt-delimited reply (ledger-counted)."""
    LEDGER["exchanges"] += 1
    sess.send(data)
    return sess.read_reply(timeout=timeout)


def _console(sims, line: bytes, settle=0.6) -> bytes:
    m2, con = sims["m2"], sims["con"]
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    return con.drain(settle)


def _mode(sims, name: bytes):
    out = _console(sims, b"mode " + name, settle=1.0)
    assert b"Switched to mode" in out or b"Already in that mode" in out \
        or name.upper() in out.upper(), \
        "mode %s never came up: %r" % (name, out[-300:])


def _break_and_verify(sess, breaker: bytes):
    """Break a running monitor; the ONLY reply is STOPPED + one prompt."""
    LEDGER["exchanges"] += 1  # the break completes the monitor exchange
    sess.send(breaker)
    out = sess.read_reply(timeout=8)
    assert b"STOPPED" in out, "break did not answer STOPPED: %r" % out[-300:]
    assert b"?" not in out, "phantom '?' in break reply: %r" % out[-300:]
    sess.expect_quiet(0.7)  # no phantom command reply may follow
    return out


def _ati_clean(sess):
    out = exchange(sess, b"ATI\r")
    assert b"ELM327 v1.5" in out, "ATI not clean after break: %r" % out[-300:]
    assert b"?" not in out, "stray '?' in ATI reply: %r" % out[-300:]
    sess.expect_quiet(0.5)
    return out


def test_t1_atma_break_full_command(sims):
    """T1: ATMA broken by ATI<CR> -> just STOPPED; next ATI is clean."""
    sess = BtSession()
    try:
        sess.send(b"ATMA\r")
        sess.expect_monitoring(1.0)
        _break_and_verify(sess, b"ATI\r")
        _ati_clean(sess)
    finally:
        sess.close()
    print("PASS: T1 ATMA break drains the interrupting line")


def test_t2_atma_break_single_byte_no_cr(sims):
    """T2: a lone keypress (no CR) breaks ATMA — STOPPED, no hang."""
    sess = BtSession()
    try:
        sess.send(b"ATMA\r")
        sess.expect_monitoring(1.0)
        start = time.time()
        _break_and_verify(sess, b"X")
        elapsed = time.time() - start
        assert elapsed < 3.0, "single-byte break took %.1fs (hang?)" % elapsed
        _ati_clean(sess)
    finally:
        sess.close()
    print("PASS: T2 single-byte break, no CR, no hang")


def test_t3_atmr_break_and_bare_forms(sims):
    """T3 + E2: ATMR hh breaks clean; bare ATMR/ATMT answer '?'."""
    sess = BtSession()
    try:
        out = exchange(sess, b"ATMR\r")
        assert b"?" in out, "bare ATMR must answer '?': %r" % out[-200:]
        out = exchange(sess, b"ATMT\r")
        assert b"?" in out, "bare ATMT must answer '?': %r" % out[-200:]
        sess.send(b"ATMR6A\r")
        sess.expect_monitoring(1.0)
        _break_and_verify(sess, b"ATI\r")
        _ati_clean(sess)
    finally:
        sess.close()
    print("PASS: T3 ATMR break clean; bare ATMR/ATMT -> '?'")


def test_t4a_atrd_bounded(sims):
    """T4 (ELM half): ATRD with no traffic answers NO DATA, one prompt."""
    sess = BtSession()
    try:
        start = time.time()
        out = exchange(sess, b"ATRD\r", timeout=12)
        elapsed = time.time() - start
        assert b"NO DATA" in out, "ATRD did not answer NO DATA: %r" % out[-300:]
        assert elapsed >= 1.5, "ATRD bounded wait not honored: %.1fs" % elapsed
        sess.expect_quiet(0.5)
    finally:
        sess.close()
    print("PASS: T4a ATRD bounded path untouched")


def test_t4b_stm_counted_autoexit(sims):
    """T4 (STN half): STM with a count auto-exits on the counted frames."""
    _mode(sims, b"stn")
    time.sleep(1.0)  # bridge settle (cf. test_diag_events D6)
    sess = BtSession()
    try:
        out = exchange(sess, b"0100\r", timeout=25)
        assert b"41 00" in out, "STN-mode protocol lock failed: %r" % out[-300:]
        _console(sims, b"vehicle broadcast on")
        _console(sims, b"vehicle broadcast tick")
        LEDGER["exchanges"] += 1  # counted monitor completes its exchange
        sess.send(b"STM3\r")
        out = sess.read_reply(timeout=10)
        assert b"STOPPED" not in out, \
            "counted STM must auto-exit, not STOPPED: %r" % out[-300:]
        sess.expect_quiet(0.5)
    finally:
        _console(sims, b"vehicle broadcast off")
        sess.close()
        _mode(sims, b"elm327")
    print("PASS: T4b STM counted auto-exit untouched")


def test_t5_stn_monitor_break(sims):
    """T5 (Grok): STN STMA broken by ATI<CR> -> one STOPPED, ATI clean."""
    _mode(sims, b"stn")
    time.sleep(1.0)
    sess = BtSession()
    try:
        out = exchange(sess, b"0100\r", timeout=25)
        assert b"41 00" in out, "STN-mode protocol lock failed: %r" % out[-300:]
        sess.send(b"STMA\r")
        sess.expect_monitoring(1.0)
        _break_and_verify(sess, b"ATI\r")
        _ati_clean(sess)
    finally:
        sess.close()
        _mode(sims, b"elm327")
    print("PASS: T5 STN monitor break drains like the AT path")


def test_t6_partial_drain_under_load(sims):
    """T6 (Grok): break bytes arriving with gaps, bus traffic running.

    The 50 ms drain grace must absorb a remainder that trickles in
    ('A', gap, 'T', gap, 'I', no CR) — and still terminate: STOPPED
    arrives, nothing hangs, no phantom follows.
    """
    _console(sims, b"vehicle broadcast on")
    _console(sims, b"vehicle broadcast tick")
    sess = BtSession()
    try:
        sess.send(b"ATMA\r")
        sess.expect_monitoring(1.2)  # frames streaming past
        LEDGER["exchanges"] += 1
        sess.send(b"A")
        time.sleep(0.02)
        sess.send(b"T")
        time.sleep(0.02)
        sess.send(b"I")  # no CR at all
        start = time.time()
        out = sess.read_reply(timeout=5)
        elapsed = time.time() - start
        assert b"STOPPED" in out, "gapped break did not stop: %r" % out[-300:]
        assert elapsed < 3.0, "drain grace hung: %.1fs" % elapsed
        sess.expect_quiet(0.7)
        _ati_clean(sess)
    finally:
        _console(sims, b"vehicle broadcast off")
        sess.close()
    print("PASS: T6 partial drain under load terminates cleanly")


def test_t7_pairing_ledger(sims):
    """Pairing: total prompts seen == total exchanges completed."""
    assert LEDGER["exchanges"] >= 15, "ledger too small to mean anything: %r" % LEDGER
    assert LEDGER["prompts"] == LEDGER["exchanges"], \
        "reply shift detected: %r" % LEDGER
    print("PASS: T7 pairing ledger balanced: %r" % LEDGER)
