#!/usr/bin/env python3
"""Tier A groups G1-G4 (vA28.0) sim tests.

Covers the items whose pass/fail verification is console-observable in
sim. Each test names the item it pins. Items with no sim-observable
surface are NOT faked here; the reason is recorded in the test module
docstring of the implementation report instead:
  - M01: stripped in full 2026-10-31 on Marcus's call; not
    implemented in this change set (revisit later as its own
    decision).
  - M07: the deleted header reset ran only AFTER a successful K-line
    init, and sim has no K-line responder, so init never succeeds and
    the old/new behavior cannot be distinguished in sim.
  - M08: needs J1850/K-line bus traffic; sim has no such responder.
  - M10: needs a GUI callback mid-monitor releasing the bus; the
    staging is timing-fragile and the monitor-exit matrix is already
    covered by test_monitor_exit.py.
  - M12/N26: bench/loopback-only per the draft (pin-timing path).
  - M20: needs a full console download -> done -> verify flow against
    an ECU with 0x23 read-back; no such sim vehicle exists.
  - N19 (log-pump half): SD-drop freedom is not observable over BT;
    STPX functional behavior is covered by test_stn_filters.py.
  - N21/N22/N16: comment/docs-only, no behavior change.
  - N31 (5+ responders): the sim vehicle is a single ECU (0x7E8).
  - N32, M11b, M01a, N30-mm-path, N31c: left out by decision, not
    implemented (see the implementation report).

Boots broker + sim_m2 + sim_superb. Requires: pio run -e sim_m2 -e sim_superb.
Stdlib only (urllib).
"""
import os
import re
import select
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

import pytest

BT_PORT = 14024
WEB = "http://127.0.0.1:18080"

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

    def expect(self, needle: bytes, timeout=20):
        deadline = time.time() + timeout
        while time.time() < deadline:
            i = self.buf.find(needle)
            if i >= 0:
                out = self.buf[:i + len(needle)]
                self.buf = self.buf[i + len(needle):]
                return out
            r, _, _ = select.select([self.fd], [], [], 0.25)
            if r:
                chunk = os.read(self.fd, 4096)
                if not chunk:
                    break
                self.buf += chunk
        raise AssertionError("timeout waiting for %r (tail %r)"
                             % (needle, self.buf[-400:]))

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
def env():
    for p in (M2_BIN, SB_BIN):
        assert os.path.isfile(p), "missing %s — pio run first" % p
    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        assert wait_port(14001) and wait_port(14002)
        sb = subprocess.Popen(
            [SB_BIN], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(sb)
        assert wait_port(18080, 25)
        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        con = PipeReader(m2.stdout)
        con.expect(b"M2-MULTIMODE", timeout=25)
        con.drain()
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


def _con(env, line: bytes, needle: bytes = None, timeout=15):
    """Send a console line; return the FULL output (non-consuming wait).

    Unlike PipeReader.expect (which discards everything up to the
    needle), this keeps the whole transcript — the M14 test needs the
    TX line that precedes the RX line it waits for.
    """
    m2, con = env["m2"], env["con"]
    con.buf = b""
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    if needle is not None:
        deadline = time.time() + timeout
        while time.time() < deadline:
            if needle in con.buf:
                break
            r, _, _ = select.select([con.fd], [], [], 0.2)
            if r:
                chunk = os.read(con.fd, 4096)
                if chunk:
                    con.buf += chunk
        return con.drain(0.3)
    return con.drain(0.5)


def _bt(cmd: bytes, timeout=15):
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


def _elm_mode(env):
    _con(env, b"mode m2ret", b"m2ret")
    _con(env, b"mode elm327", b"elm327")
    _bt(b"ATZ\r")


def web_get(path, timeout=10):
    with urllib.request.urlopen(WEB + path, timeout=timeout) as r:
        assert r.status == 200, "GET %s -> %s" % (path, r.status)
        return r.read().decode()


def web_post(path, fields, timeout=15):
    data = urllib.parse.urlencode(fields).encode()
    req = urllib.request.Request(WEB + path, data=data, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        assert r.status == 200, "POST %s -> %s" % (path, r.status)
        return r.read().decode()


def _elm_form(**over):
    form = {
        "proto": "0", "echo": "1", "st": "32", "adapt": "1",
        "txid": "00000000", "rxfilt": "00000000", "rxmask": "00000000",
        "hdr1850": "686AF1", "hdrkline": "686AF1",
        "isoaddr": "33", "isobaud": "10400",
    }
    form.update(over)
    return form


def _st_value_from_elm_page():
    html = web_get("/elm")
    m = re.search(r"<input[^>]*name='st'[^>]*>", html)
    assert m, "/elm missing st field: %r" % html[-500:]
    v = re.search(r"value='(\d+)'", m.group(0))
    assert v, "st field has no value: %r" % m.group(0)
    return v.group(1)


# ---------------- G1: ELM/STN core ----------------

def test_m05_invalid_protocol_digits_rejected(env):
    """M05: punctuation between '9' and 'A' must not select a protocol."""
    _elm_mode(env)
    assert b"?" in _bt(b"ATSP;\r"), "ATSP; must answer ?"
    assert b"?" in _bt(b"ATSPG\r"), "ATSP G must answer ?"
    assert b"?" in _bt(b"ATTP;\r"), "ATTP; must answer ? (no K-line init)"
    out = _bt(b"ATSP0\r")
    assert b"OK" in out, "genuine ATSP0 unchanged: %r" % out
    out = _bt(b"ATSPD\r")
    assert b"OK" in out, "genuine ATSP D unchanged: %r" % out
    _bt(b"ATSP0\r")


def test_m06_atsh_short_and_bare_rejected(env):
    """M06: short/bare ATSH on a J1850 protocol answers ?, header kept."""
    _elm_mode(env)
    assert b"OK" in _bt(b"ATSP2\r")
    out = _bt(b"ATSH12\r")
    assert b"?" in out and b"OK" not in out, "ATSH 12 must be ?: %r" % out
    out = _bt(b"ATSH\r")
    assert b"?" in out and b"OK" not in out, "bare ATSH must be ?: %r" % out
    out = _bt(b"ATSH686AF1\r")
    assert b"OK" in out, "valid 6-hex ATSH still OK: %r" % out
    _bt(b"ATSP0\r")


def _stn_mode(env):
    # ST commands route to stCommand() only with stnMode set (mode stn);
    # in ELM mode STCFCPA would be misparsed as ATST.
    _con(env, b"mode stn", b"STN")
    out = _bt(b"ATZ\r")
    assert b"ELM327" in out, "bridge prime after mode stn failed: %r" % out[-200:]


def test_n20_fc_pairs_full_and_dup(env):
    """N20: 4-pair FC table reports OUT OF MEMORY; dup is OK, no slot."""
    _stn_mode(env)
    assert b"OK" in _bt(b"STCFCPC\r")
    for tx, rx in ((0x7E0, 0x7E8), (0x7E1, 0x7E9),
                   (0x7E2, 0x7EA), (0x7E3, 0x7EB)):
        out = _bt(b"STCFCPA%X,%X\r" % (tx, rx))
        assert b"OK" in out, "pair %X,%X must be OK: %r" % (tx, rx, out)
    out = _bt(b"STCFCPA7E4,7EC\r")
    assert b"OUT OF MEMORY" in out, "5th pair must be OUT OF MEMORY: %r" % out
    out = _bt(b"STCFCPA7E0,7E8\r")
    assert b"OK" in out and b"OUT OF MEMORY" not in out, \
        "duplicate pair must be OK without a slot: %r" % out
    # Duplicate did not consume a slot: table still full for a new pair.
    out = _bt(b"STCFCPA7E5,7ED\r")
    assert b"OUT OF MEMORY" in out, "table still full after dup: %r" % out
    assert b"OK" in _bt(b"STCFCPC\r")


def test_n23_j1850_13byte_guarded(env):
    """N23: 13-byte J1850 request answers ? with no bus TX; 12-byte does not."""
    _elm_mode(env)
    assert b"OK" in _bt(b"ATSP2\r")
    req13 = b" ".join([b"01"] + [b"00"] * 12) + b"\r"
    out = _bt(req13, timeout=10)
    assert b"?" in out, "13-byte J1850 request must be ?: %r" % out
    req12 = b" ".join([b"01"] + [b"00"] * 11) + b"\r"
    out = _bt(req12, timeout=15)
    assert b"NO DATA" in out, "12-byte request unchanged (NO DATA): %r" % out
    _bt(b"ATSP0\r")


def test_m09_overflow_single_question(env):
    """M09: a 250-char line yields exactly one ? and no phantom parse."""
    _elm_mode(env)
    out = _bt(b"0" * 250 + b"\r", timeout=15)
    assert out.count(b"?") == 1, \
        "overflow must reply ? exactly once, got %d in %r" % (out.count(b"?"), out[-200:])
    # Parser state clean afterwards: a normal command still works.
    out = _bt(b"ATZ\r")
    assert b"ELM327" in out or b"OK" in out or b">" in out, \
        "ATZ after overflow must respond: %r" % out


# ---------------- G1: mm path (M11) ----------------

def test_m11_mm_st_zero_rejected(env):
    """M11a: mm ELM cfg with ATST 0 is ST_BAD_ARG; prior value intact."""
    _elm_mode(env)
    assert _st_value_from_elm_page() == "32"
    out = web_post("/elm_set", _elm_form(st="0"))
    assert "rejected a value" in out, "st=0 must be rejected by M2: %r" % out
    assert _st_value_from_elm_page() == "32", "prior st value must survive"
    out = web_post("/elm_set", _elm_form(st="32"))
    assert "ELM settings applied" in out, "st=32 still applies: %r" % out


# ---------------- G3: UDS ----------------

def _uds_mode(env):
    _con(env, b"mode uds", b"UDS mode")


def test_n30_sec_level_reports_level_not_subfunction(env):
    """N30: after a level-1 unlock, `uds sec` reports 0x1, not 0x2."""
    _uds_mode(env)
    out = _con(env, b"uds 27 01", b"RX ")
    m = re.search(rb"67 01((?: [0-9A-F]{2}){4})", out)
    assert m, "seed response 67 01 + 4 bytes expected: %r" % out[-300:]
    seed = int(m.group(1).replace(b" ", b""), 16)
    # TEST-ONLY fixture formula, same as test_vehicle_uds.py B1.
    key = seed ^ 0xA5A5A5A5
    keyhex = b" ".join(b"%02X" % ((key >> s) & 0xFF)
                        for s in (24, 16, 8, 0))
    out = _con(env, b"uds 27 02 " + keyhex, b"RX ")
    assert b"67 02" in out, "correct key must give 67 02: %r" % out[-300:]
    assert b"security level now 0x1" in out, \
        "unlock must report level 1 (not subfunction 2): %r" % out[-300:]
    out = _con(env, b"uds sec")
    assert b"Security level: 0x1" in out, "uds sec must show 0x1: %r" % out


def test_m14_sendkey_redacted_on_console(env):
    """M14: console TX line for 0x27 sendKey shows no key bytes."""
    _uds_mode(env)
    out = _con(env, b"uds 27 02 AA BB CC DD", b"RX ")
    tx_lines = [ln for ln in out.split(b"\n") if ln.startswith(b"TX ")]
    assert tx_lines, "expected a TX line: %r" % out[-300:]
    assert any(b"[key redacted]" in ln for ln in tx_lines), \
        "sendKey TX line must carry the redaction marker: %r" % tx_lines
    assert not any(b"AA" in ln for ln in tx_lines), \
        "key bytes must not appear on any TX line: %r" % tx_lines
    # Seed requests (odd subfunction) still print in full.
    out = _con(env, b"uds 27 01", b"RX ")
    tx_lines = [ln for ln in out.split(b"\n") if ln.startswith(b"TX ")]
    assert any(re.search(rb"TX [0-9A-F]+: 27 01$", ln.strip())
               for ln in tx_lines), \
        "27 01 TX line must print in full: %r" % tx_lines


def test_n34_ul_length_check(env):
    """N34: the ul length check does not misfire at console scale.

    Console-cap finding: the USB console line buffer is 64 bytes
    (ModeManager::pollSerialConsole), so a 42-token `uds ul` line can
    never reach the ul parser through this console — excess chars are
    dropped before handleConsoleLine. The over-long branch itself is
    therefore defensive code, verified by inspection (it mirrors the
    `prog key` loop structure exactly); what IS observable here is
    the boundary the console can reach: a console-filling ul (18
    tokens, 60 chars) must parse cleanly past the length check and
    reach udsUpload (capgate refusal, no grant) instead of being
    falsely refused as too long.
    """
    _uds_mode(env)
    full = b" ".join([b"AA"] * 18)
    assert len(b"uds ul " + full) < 63, "must fit the 64-byte console line"
    out = _con(env, b"uds ul " + full)
    assert b"too long" not in out, \
        "console-filling ul must not be refused as too long: %r" % out[-300:]
    assert b"REFUSED" in out and b"ALLOW_FLASH_PROGRAMMING" in out, \
        "must reach udsUpload past parsing: %r" % out[-300:]


# ---------------- G4: OBD2 ----------------

def _obd2_mode(env):
    _con(env, b"mode obd2", b"OBD2")


def test_m32_pids_validation(env):
    """M32: only L==2/L==4 PID entries accepted; bad ones change nothing."""
    _obd2_mode(env)
    out = _con(env, b"obd2 pids 0C,010D")
    assert b"2 (svc,PID) pair(s) set" in out, "valid list must set: %r" % out
    out = _con(env, b"obd2 pids 0100C")
    assert b"Bad PID hex" in out, "L==5 entry must be rejected: %r" % out
    out = _con(env, b"obd2 status")
    assert b"010C,010D" in out, "previous list must survive: %r" % out
    out = _con(env, b"obd2 pids C")
    assert b"Bad PID hex" in out, "1-char entry must be rejected: %r" % out
    out = _con(env, b"obd2 pids ZZ0C")
    assert b"Bad" in out, "bad service hex must be rejected: %r" % out
    out = _con(env, b"obd2 status")
    assert b"010C,010D" in out, "list must still survive: %r" % out
    out = _con(env, b"obd2 pids 0C")
    assert b"1 (svc,PID) pair(s) set" in out, "bare L==2 still OK: %r" % out


def test_m31_scheduler_full_poller_not_started(env):
    """M31: full scheduler table -> explicit error, poller stays stopped."""
    _elm_mode(env)
    out = _con(env, b"txsched clear", b"Scheduler cleared.")
    for i in range(8):
        out = _con(env, b"txsched add 0 7DF 60000 0100 -1 60000")
        assert b"Slot %d" % i in out, "slot %d must add: %r" % (i, out)
    out = _con(env, b"txsched add 0 7DF 60000 0100 -1 60000")
    assert b"Scheduler full" in out, "9th add must report full: %r" % out
    # Mode switch suspends slots but must not free them.
    _obd2_mode(env)
    out = _con(env, b"obd2 start")
    assert b"poll: scheduler full, poller not started" in out, \
        "start must fail explicitly: %r" % out
    out = _con(env, b"obd2 status")
    assert b"Poller: stopped" in out, "status must show stopped: %r" % out
    out = _con(env, b"txsched clear", b"Scheduler cleared.")
