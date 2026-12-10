#!/usr/bin/env python3
"""C02 (vA27.0) M2-side tests: the 10 ms sawF1 expiry.

Full stack is NOT used here: this test itself stands in for SuperB on
the broker's side-B port :14002 and drives raw Bee bytes at the M2,
so the M2 divert/expiry logic is proven without the SuperB filter in
the loop (the filter half is covered by test_c02_superb_filter.py).

What is proven:
- (a) A stale 0xF1 prefix no longer dispatches an mm frame: [0xF1],
  100 ms quiet, [0x7E + valid SET_MODE frame] leaves the mode
  unchanged, in every one of the 10 modes (T1).
- (b) An adjacent 0xF1 0x7E frame still dispatches (the legitimate
  path is intact), as a positive control inside every T1 case.
- (c) M2RET's GET_COMMAND prefix expires the same way (T1 note E5):
  a lone 0xF1, 100 ms quiet, then a command byte is ignored, while
  an adjacent F1 + command byte still answers.
- (d) ELM still answers a line after a stale 0xF1 (no corruption).

Timing margins (no flaky thresholds): the negative cases use 100 ms,
10x the 10 ms timeout; the positive cases send both prefix bytes in
a single write, as SuperB's own mm frames do. No test depends on a
5 ms or 20 ms gap, so broker scheduling jitter cannot flip a result.

A mode that cannot be entered in sim is SKIPPED for that parameter
and reported as a GAP in the test output and in the delivery report
— never passed by omission. Modes are ordered riskiest-last
(GATEWAY last) so a wedged mode cannot poison the earlier cases.

Requires: pio run -e sim_m2 (binary under .pio/build/).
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
BROKER = os.path.join(PROJ, "sim", "broker.py")

CMD_SET_MODE = 0x01
CMD_GET_STATUS = 0x02
ST_OK = 0

# Mode indices (mode_manager.h) in test order — riskiest last.
MODES = [
    (1, "elm327"),
    (2, "stn"),
    (3, "uds"),
    (4, "mitm"),
    (5, "obd2"),
    (8, "slcan"),
    (0, "m2ret"),
    (6, "prog"),
    (9, "harness"),
    (7, "gateway"),
]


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

    def expect(self, needle, timeout=15):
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


def mm_frame(cmd, payload=b""):
    frame = bytes([0xF1, 0x7E, 1 + len(payload), cmd]) + bytes(payload)
    x = 0
    for b in frame[3:]:
        x ^= b
    return frame + bytes([x])


class MmLink:
    """Raw mm client standing in for SuperB on broker side B."""

    def __init__(self):
        self.s = socket.create_connection(("127.0.0.1", 14002), timeout=10)
        self.buf = b""

    def _read_exact(self, n, timeout=10):
        deadline = time.time() + timeout
        while len(self.buf) < n:
            left = deadline - time.time()
            if left <= 0:
                raise AssertionError(
                    "timeout reading mm frame (got %r)" % self.buf)
            self.s.settimeout(left)
            chunk = self.s.recv(4096)
            if not chunk:
                raise AssertionError("mm link closed (got %r)" % self.buf)
            self.buf += chunk
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def transact(self, cmd, payload=b"", timeout=10):
        self.s.sendall(mm_frame(cmd, payload))
        hdr = self._read_exact(3, timeout)
        assert hdr[0] == 0xF1 and hdr[1] == 0x7E, \
            "bad mm frame header %r" % hdr
        ln = hdr[2]
        body = self._read_exact(ln + 1, timeout)
        pay, xorb = body[:ln], body[ln]
        x = 0
        for b in pay:
            x ^= b
        assert x == xorb, "mm frame XOR mismatch %r" % body
        return pay

    def send_raw(self, data):
        self.s.sendall(data)

    def collect(self, duration):
        """Bytes arriving within `duration` seconds (buffer first)."""
        out = self.buf
        self.buf = b""
        deadline = time.time() + duration
        while time.time() < deadline:
            left = deadline - time.time()
            r, _, _ = select.select([self.s], [], [], left)
            if not r:
                break
            try:
                chunk = self.s.recv(4096)
            except socket.timeout:
                break
            if not chunk:
                break
            out += chunk
        return out

    def elm_line(self, line, timeout=15):
        """Send one ELM/STN line; read to the '>' prompt."""
        self.s.sendall(line + b"\r")
        deadline = time.time() + timeout
        while time.time() < deadline:
            i = self.buf.find(b">")
            if i >= 0:
                out, self.buf = self.buf[:i + 1], self.buf[i + 1:]
                return out
            left = deadline - time.time()
            if left <= 0:
                break
            self.s.settimeout(left)
            try:
                chunk = self.s.recv(4096)
            except socket.timeout:
                break
            if not chunk:
                break
            self.buf += chunk
        raise AssertionError("timeout waiting for ELM prompt (tail %r)"
                             % self.buf[-300:])

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


@pytest.fixture(scope="module")
def env():
    assert os.path.isfile(M2_BIN), "missing binary %s — run pio build first" % M2_BIN
    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        assert wait_port(14001) and wait_port(14002), "broker ports never came up"
        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        con = PipeReader(m2.stdout)
        con.expect(b"M2-MULTIMODE", timeout=20)
        con.drain(0.2)
        link = MmLink()
        yield {"m2": m2, "con": con, "mm": link}
    finally:
        try:
            link.close()
        except Exception:
            pass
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


def mm_mode(mm, timeout=5):
    pay = mm.transact(CMD_GET_STATUS, timeout=timeout)
    assert len(pay) >= 16 and pay[1] == ST_OK, "GET_STATUS failed: %r" % pay
    return pay[2]


def mm_set_mode(mm, mode, timeout=10):
    pay = mm.transact(CMD_SET_MODE, bytes([mode]))
    assert len(pay) >= 2 and pay[1] == ST_OK, \
        "SET_MODE %d not accepted: %r" % (mode, pay)
    deadline = time.time() + timeout
    while time.time() < deadline:
        if mm_mode(mm) == mode:
            return
        time.sleep(0.2)
    raise AssertionError("mode never landed on %d" % mode)


def test_t1c_elm_survives_stale_f1(env):
    """ELM still answers a line after a stale F1 (no corruption).

    Runs BEFORE the T1 gauntlet on purpose: after ten dispatched
    injections on an unpatched tree the fixture state is polluted
    (modes left at injection targets), and this survival check must
    not depend on that state. It passes on old code too, as a
    survival check should — the fix tests are T1/T1b.
    """
    mm = env["mm"]
    mm.collect(0.3)  # drop any stale bytes from fixture startup
    mm_set_mode(mm, 1)
    mm.send_raw(b"\xF1")
    time.sleep(0.1)
    out = mm.elm_line(b"ATI")
    assert b">" in out, "ELM did not answer ATI after stale F1: %r" % out
    print("PASS: T1c ELM answers ATI after stale F1")


def test_t1b_m2ret_get_command_expiry(env):
    """E5: M2RET GET_COMMAND prefix expires after 10 ms, as do the diverts."""
    mm = env["mm"]
    mm_set_mode(mm, 0)
    assert mm_mode(mm) == 0
    # Negative: lone F1, 100 ms quiet, then a command byte is ignored.
    mm.send_raw(b"\xF1")
    time.sleep(0.1)
    mm.send_raw(bytes([12]))  # PROTO_GET_NUMBUSES
    got = mm.collect(1.0)
    assert b"\xf1\x0c\x03" not in got, \
        "stale M2RET prefix answered GET_NUMBUSES: %r" % got
    # Positive: an adjacent F1 + command byte still answers.
    mm.send_raw(bytes([0xF1, 12]))
    got = mm.collect(2.0)
    assert b"\xf1\x0c\x03" in got, \
        "adjacent M2RET prefix stopped answering: %r" % got
    print("PASS: T1b M2RET GET_COMMAND expiry + adjacent prefix intact")


@pytest.mark.parametrize("mode, name", MODES)
def test_t1_stale_f1_no_dispatch(env, mode, name):
    """T1: [F1], 100 ms, [7E + SET_MODE] must NOT switch, in each mode."""
    mm = env["mm"]
    try:
        mm_set_mode(mm, mode)
    except AssertionError as e:
        print("GAP: mode %s (%d) could not be entered in sim: %s"
              % (name, mode, e))
        pytest.skip("GAP: mode %s not enterable in sim (not a pass)" % name)
    assert mm_mode(mm) == mode, "mode %s did not land" % name
    target = 3 if mode != 3 else 1  # a mode different from the one under test
    mm.send_raw(b"\xF1")
    time.sleep(0.1)
    mm.send_raw(mm_frame(CMD_SET_MODE, bytes([target]))[1:])  # 7E... only
    # Swallow any dispatch reply before polling: on an unpatched tree the
    # stale frame DOES dispatch, and its unread reply would desync every
    # later transact in this fixture (the cascade that once turned the
    # remaining parameters into skips instead of failures).
    mm.collect(0.5)
    deadline = time.time() + 3
    landed = None
    while time.time() < deadline:
        landed = mm_mode(mm)
        if landed == mode:
            break
        time.sleep(0.2)
    assert landed == mode, \
        "STALE F1 DISPATCHED in mode %s: mode moved %d -> %d" % (name, mode, landed)
    # Positive control: an adjacent F1 7E frame still dispatches.
    mm_set_mode(mm, target)
    assert mm_mode(mm) == target, \
        "legitimate adjacent mm frame stopped working after stale-F1 test in %s" % name
    print("PASS: T1 mode %s — stale F1 ignored, adjacent frame dispatched" % name)
