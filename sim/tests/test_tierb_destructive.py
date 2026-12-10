#!/usr/bin/env python3
"""Tier B M2-side destructive-path tests (B2, B3, B5).

One module fixture (broker + sim_m2 only; no SuperB process — the test
itself stands in for SuperB on the broker's side-B port :14002):

- Direct-mm tests: CMD_GET_STATUS trailing blob (B2), UDS mm
  arm-confirm staging (B3), PROG mm configured interlock (B3).
  Mode switches via mm are deferred to the next loop boundary, so
  every SET_MODE is followed by polling GET_STATUS until the mode
  lands (or a timeout) — never by a blind assumption.
- ELM/STN tests (B5): ELM app traffic reaches the M2 over the Bee
  link, NOT over the M2 SerialUSB console (the console only takes
  manager commands like `mode`/`cap grant`). The test therefore sends
  ELM/STPX lines over the same side-B socket SuperB's BT bridge
  would use — raw bytes, \r-terminated — and reads the '>' prompt
  replies. mm and ELM traffic share one socket buffer in MmLink, so
  the two readers can never steal each other's bytes.

Honest gaps (stated, not papered over):
- GET_STATUS pending byte: this test pins the FORMAT (verLen-prefixed
  blob + trailing pending byte, first 16 bytes unchanged). It asserts
  pending == 0xFF only in a state where no switch is pending, so the
  pending-VALUE behaviour (a queued switch reporting its target) is
  NOT proven here — the mode_manager getPending wiring IS present
  (mmGetPendingCb, Tier B B2/B4), but no test queries mid-deferral
  yet. That mid-deferral query test is still owed before anyone
  relies on the footer "pending" line.
- PROG feedChunk arm-expiry re-check: not sim-tested. The arm window
  is 120 s of wall-clock time and there is no test hook to advance
  it; waiting it out would stall the gate. The re-check is code
  review + the configured-interlock test below, not a runtime proof.
- The M2 console (SerialUSB) is used for ELM tests, so those tests
  share M2 state with the mm tests; every test sets its own mode
  explicitly and never relies on a previous test's grant or arm.

Requires: pio run -e sim_m2 (binaries under .pio/build/).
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

# mm opcodes (mm_channel.h) and modes (mode_manager.h).
CMD_SET_MODE = 0x01
CMD_GET_STATUS = 0x02
CMD_UDS_TX = 0x06
CMD_PROG_CFG = 0x11
CMD_PROG_TX = 0x12
CMD_PROG_ARM = 0x17
CMD_CAP_GRANT = 0x28
ST_OK = 0
ST_ERR = 1
ST_STAGED = 4
MODE_ELM = 1
MODE_STN = 2
MODE_UDS = 3
MODE_PROG = 6
GRANT_DIAG_WRITE = 2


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
        frame = bytes([0xF1, 0x7E, 1 + len(payload), cmd]) + bytes(payload)
        x = 0
        for b in frame[3:]:
            x ^= b
        self.s.sendall(frame + bytes([x]))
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

    def elm_line(self, line, timeout=15):
        """Send one ELM/STN line over the Bee link; read to the '>' prompt."""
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

    def drain(self, timeout=0.5):
        self.s.settimeout(timeout)
        try:
            while True:
                chunk = self.s.recv(4096)
                if not chunk:
                    break
                self.buf += chunk
        except socket.timeout:
            pass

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


def mm_set_mode(mm, mode, timeout=10):
    pay = mm.transact(CMD_SET_MODE, bytes([mode]))
    assert len(pay) >= 2 and pay[1] == ST_OK, \
        "SET_MODE %d not accepted: %r" % (mode, pay)
    deadline = time.time() + timeout
    while time.time() < deadline:
        pay = mm.transact(CMD_GET_STATUS)
        assert len(pay) >= 16 and pay[1] == ST_OK, "GET_STATUS failed: %r" % pay
        if pay[2] == mode:
            return pay
        time.sleep(0.2)
    raise AssertionError("mode never landed on %d (last status %r)" % (mode, pay))


def mm_grant(mm, level):
    pay = mm.transact(CMD_CAP_GRANT, bytes([level]))
    assert len(pay) >= 3 and pay[1] == ST_OK, "CAP_GRANT failed: %r" % pay
    assert pay[2] == level, "grant not applied: %r" % pay


def uds_tx(mm, svc_bytes):
    return mm.transact(CMD_UDS_TX, bytes([len(svc_bytes)]) + bytes(svc_bytes))


# ---- B2: GET_STATUS trailing blob ----

def test_b2_get_status_blob(env):
    pay = mm_set_mode(env["mm"], MODE_ELM)
    assert pay[0] == (CMD_GET_STATUS | 0x80) and pay[1] == ST_OK
    assert len(pay) >= 18, "GET_STATUS reply too short for blob: %r" % pay
    ver_len = pay[16]
    assert 1 <= ver_len <= 30, "verLen out of frame-cap range: %d" % ver_len
    assert len(pay) == 18 + ver_len, \
        "reply length %d != 18 + verLen %d" % (len(pay), ver_len)
    ver = pay[17:17 + ver_len]
    assert all(32 <= b < 127 for b in ver), "verStr not ASCII: %r" % ver
    assert b"-" in ver, "verStr lacks VERSION-SHA separator: %r" % ver
    # Pending byte exists at the contracted position; in this state no
    # switch is pending, so 0xFF is expected — but see the module
    # docstring: this does NOT prove the pending-value path (unwired).
    assert pay[17 + ver_len] == 0xFF, "pending byte wrong: %r" % pay


# ---- B3: UDS mm arm-confirm ----

def test_b3_mm_2e_stages_then_executes(env):
    mm = env["mm"]
    mm_set_mode(mm, MODE_UDS)
    mm_grant(mm, GRANT_DIAG_WRITE)
    svc = bytes([0x2E, 0xF1, 0x90])
    first = uds_tx(mm, svc)
    assert len(first) >= 2 and first[1] == ST_STAGED, \
        "first 0x2E must stage (ST_STAGED), got %r" % first
    assert len(first) < 3 or first[2] == 0, \
        "staged reply must carry no response: %r" % first
    second = uds_tx(mm, svc)
    assert len(second) >= 4 and second[1] == ST_OK, \
        "identical repeat must execute, got %r" % second
    assert second[2] >= 1 and second[3] >= 3, \
        "executed reply must carry a response: %r" % second
    # Sim ECU has no 0x2E case: default NRC 0x11 proves the frame went out.
    assert second[4:7] == bytes([0x7F, 0x2E, 0x11]), \
        "unexpected executed response: %r" % second


def test_b3_mm_2e_different_payload_restages(env):
    mm = env["mm"]
    mm_set_mode(mm, MODE_UDS)
    mm_grant(mm, GRANT_DIAG_WRITE)
    staged = uds_tx(mm, bytes([0x2E, 0xF1, 0x90]))
    assert staged[1] == ST_STAGED, "stage step failed: %r" % staged
    other = uds_tx(mm, bytes([0x2E, 0xF1, 0x91]))
    assert other[1] == ST_STAGED, \
        "different payload must re-stage, not execute: %r" % other
    again = uds_tx(mm, bytes([0x2E, 0xF1, 0x91]))
    assert again[1] == ST_OK and again[2] >= 1, \
        "repeat of the new payload must execute: %r" % again


def test_b3_mm_2e_restages_after_window(env):
    mm = env["mm"]
    mm_set_mode(mm, MODE_UDS)
    mm_grant(mm, GRANT_DIAG_WRITE)
    staged = uds_tx(mm, bytes([0x2E, 0xF1, 0x90]))
    assert staged[1] == ST_STAGED, "stage step failed: %r" % staged
    time.sleep(11)  # ARM_MS is 10 s; the arm must have expired
    late = uds_tx(mm, bytes([0x2E, 0xF1, 0x90]))
    assert late[1] == ST_STAGED, \
        "identical repeat after the window must re-stage: %r" % late
    again = uds_tx(mm, bytes([0x2E, 0xF1, 0x90]))
    assert again[1] == ST_OK, "fresh repeat must execute: %r" % again


def test_b3_mm_stage_cleared_by_mode_switch(env):
    mm = env["mm"]
    mm_set_mode(mm, MODE_UDS)
    mm_grant(mm, GRANT_DIAG_WRITE)
    staged = uds_tx(mm, bytes([0x2E, 0xF1, 0x90]))
    assert staged[1] == ST_STAGED, "stage step failed: %r" % staged
    mm_set_mode(mm, MODE_ELM)   # mode switch clears the mm arm slot
    mm_set_mode(mm, MODE_UDS)   # (and resets the grant)
    mm_grant(mm, GRANT_DIAG_WRITE)
    again = uds_tx(mm, bytes([0x2E, 0xF1, 0x90]))
    assert again[1] == ST_STAGED, \
        "staged command must NOT survive a mode switch: %r" % again


# ---- B3: PROG mm configured interlock ----

def test_b3_prog_tx_without_configured_refuses(env):
    mm = env["mm"]
    mm_set_mode(mm, MODE_PROG)
    # Arm with power attestation but NO addressing config: the 0x31
    # must be refused on the configured interlock alone.
    pay = mm.transact(CMD_PROG_ARM, bytes([1]))
    assert len(pay) >= 3 and pay[1] == ST_OK and pay[2] == 1, \
        "PROG arm failed: %r" % pay
    refused = mm.transact(CMD_PROG_TX, bytes([4, 0x31, 0x01, 0x12, 0x34]))
    assert len(refused) >= 2 and refused[1] == ST_ERR, \
        "unconfigured PROG_TX must refuse, got %r" % refused
    # Now configure explicitly, re-arm, and the same service executes
    # (sim ECU answers the non-F0 routine with NRC 0x11 — a real TX).
    # 14-byte payload (dispatch requires rxLen == 15 including the cmd
    # byte): bus + baud + txId + rxId + trailing zero, as SuperB sends.
    cfg = bytes([0]) + (500000).to_bytes(4, "little") \
        + (0x7E0).to_bytes(4, "little") + (0x7E8).to_bytes(4, "little") \
        + bytes([0])
    pay = mm.transact(CMD_PROG_CFG, cfg)
    assert len(pay) >= 2 and pay[1] == ST_OK, "PROG_CFG failed: %r" % pay
    pay = mm.transact(CMD_PROG_ARM, bytes([1]))
    assert len(pay) >= 3 and pay[1] == ST_OK and pay[2] == 1, \
        "PROG re-arm failed: %r" % pay
    done = mm.transact(CMD_PROG_TX, bytes([4, 0x31, 0x01, 0x12, 0x34]))
    assert len(done) >= 4 and done[1] == ST_OK and done[2] >= 1, \
        "configured PROG_TX must execute: %r" % done
    assert done[4:7] == bytes([0x7F, 0x31, 0x11]), \
        "unexpected PROG_TX response: %r" % done


# ---- B5: ELM/STN transport gate (Bee link, as SuperB would send it) ----

def test_b5_elm_hex_gate(env):
    mm = env["mm"]
    mm_set_mode(mm, MODE_ELM)
    # Prime the protocol with a genuine OBD read (also the regression
    # control: Torque-style 01 0C must still pass on this transport).
    out = mm.elm_line(b"010C")
    assert b"41 0C" in out, "OBD 01 0C regression: no RPM response: %r" % out[-300:]
    for line in (b"1101", b"2EF190"):
        out = mm.elm_line(line)
        assert b"?" in out, "raw %r must be refused with '?': %r" % (line, out[-300:])
        assert b"41" not in out, "refused %r still produced data: %r" % (line, out[-300:])
    out = mm.elm_line(b"34000000")
    assert b"?" in out, "raw 0x34 must be refused with '?': %r" % out[-300:]
    # And the regression control again, after the refusals.
    out = mm.elm_line(b"010C")
    assert b"41 0C" in out, \
        "OBD 01 0C must still pass after gate refusals: %r" % out[-300:]


def test_b5_stpx_gate_and_data_path(env):
    mm = env["mm"]
    mm_set_mode(mm, MODE_STN)
    out = mm.elm_line(b"010C")
    assert b"41 0C" in out, "STN-mode OBD prime failed: %r" % out[-300:]
    out = mm.elm_line(b"STPX H:7E0,D:1101")
    assert b"?" in out, "STPX 0x11 must be refused with '?': %r" % out[-300:]
    out = mm.elm_line(b"STPX H:7E0,D:2EF190")
    assert b"?" in out, "STPX 0x2E must be refused with '?': %r" % out[-300:]
    # STPX DATA> path: l: primes DATA>, the next line is the payload.
    out = mm.elm_line(b"STPX H:7E0,L:2")
    assert b"DATA>" in out, "STPX l: must print DATA>: %r" % out[-300:]
    out = mm.elm_line(b"1101")
    assert b"?" in out, "STPX DATA> 0x11 must be refused with '?': %r" % out[-300:]
    # Read path via STPX still works (STPX 01 0C is not a refused service).
    out = mm.elm_line(b"STPX H:7DF,D:010C")
    assert b"41 0C" in out, "STPX read path must not be gated: %r" % out[-300:]
