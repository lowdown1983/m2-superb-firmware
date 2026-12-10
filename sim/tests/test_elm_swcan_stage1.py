#!/usr/bin/env python3
"""vA23.0 Stage 1: SWCAN (protocol D) in ELM/STN diagnostics, monitor-only.

Stage 1 contract (see CHANGELOG vA23.0, plus the F1-F8 review fixes):
  - E1: ATSP D / ATTP D / ATDP / ATDPN report protocol D,
    "GMLAN SWCAN 11/33.33k" (renamed by F5: ISO 15765-4 is
    legislated HS-CAN OBD, not GM single-wire). D is user-defined,
    not genuine ELM, and is NOT in AUTO_ORDER: ATSP0 answers A0
    (auto, none) and never probes SWCAN — T1 now actually runs
    autoDetect() (an OBD request while on ATSP0) and then checks
    `swcan status` acquired=0, instead of only asserting A0.
  - F1: ATWS/ATD release the bus before resetting (like ATZ), and
    busRelease() releases SWCAN whenever the driver reports it
    acquired — T8/T9 run the exact orphan reproducer.
  - F7: the SWCAN monitor bypasses the shared busfilter table
    (CAN-monitor parity); T3/T4/T6 inject AFTER acquire (ATTP D),
    and T3 also proves a pre-acquire injection is cleared by
    acquire (hardware Init() resets the MCP2515 RX buffers; the
    shim now clears its queue on acquire too).
  - E2: lazy acquire — mode entry touches no bus; the first OBD /
    monitor command acquires SWCAN at 33333 in listen-only.
    busRelease (ATPC / protocol change) sleeps the TH8056 again.
  - E3: ATMA / STM / STMA drain swcan::getFrame() (monitor-only,
    listen-only). ATCRA and ST pass/block filters apply; busstat is
    fed by getFrame() itself, not double-counted here (observable
    only as: frames print once).
  - Stage 1 refusal: an OBD hex request on D answers NO DATA and
    transmits NOTHING on SWCAN (no ISO-TP-over-SWCAN yet); STPX on
    D answers '?' via its existing isCan check (unchanged).
  - E0: acquire failure answers NO DATA promptly and leaves the
    mode alive (ATI still works, ATDPN still D) — never a hang.

Sim-only hooks (compiled out on hardware): the M2 console
`swcan inject <idHex> <dataHex>` queues a frame in the shim RX
queue, and `swcan failnext` arms a one-shot acquire refusal, so
the monitor-drain and acquire-failure paths are testable even
though the shim's setupSW() never fails on its own.

What sim does NOT prove (INFERRED, field-test-only):
  - The E0 deadlock fix itself: the host sim has no SAM
    delay()/SysTick semantics, so sim passes cannot prove the
    noInterrupts()-around-delay() hang is gone on silicon. A
    car/bench SWCAN acquire (Gateway still parked; ELM ATSP D +
    ATMA on the Bolt, pin 1) is still owed.
  - Real SWCAN body traffic: the shim queue is loopback/test
    injection only, not a TH8056/MCP2515 or a vehicle bus.

Requires: pio run -e sim_m2 -e sim_superb
"""
import os
import select
import socket
import subprocess
import sys
import time
import urllib.parse
import urllib.request

import pytest

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
M2_BIN = os.path.join(PROJ, ".pio/build/sim_m2/program")
SB_BIN = os.path.join(PROJ, ".pio/build/sim_superb/program")
BROKER = os.path.join(PROJ, "sim", "broker.py")
BT_PORT = 14024
WEB = "http://127.0.0.1:18080"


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


class BtSession:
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

    def read_reply(self, timeout=15) -> bytes:
        deadline = time.time() + timeout
        while True:
            i = self.buf.find(b">")
            if i >= 0:
                out = self.buf[:i + 1]
                self.buf = self.buf[i + 1:]
                return out
            if time.time() >= deadline:
                raise AssertionError(
                    "no prompt within %ss; buffered=%r" % (timeout, self.buf[-300:]))
            self._pump(0.2)

    def exchange(self, data: bytes, timeout=15) -> bytes:
        self.send(data)
        return self.read_reply(timeout=timeout)

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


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
        yield {"m2": m2, "con": con}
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


def _console(sims, line: bytes, settle=0.6) -> bytes:
    m2, con = sims["m2"], sims["con"]
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    return con.drain(settle)


def _echo_off(sess):
    out = sess.exchange(b"ATE0\r")
    assert b"OK" in out, "ATE0 refused: %r" % out[-200:]


def test_t1_atsp_d_atdp_atdpn_and_auto_does_not_probe(sims):
    """E1/F8: ATSP D / ATDP / ATDPN report D; autoDetect never
    acquires SWCAN. Unlike the vA23.0 version of this test (which
    only asserted A0 after ATSP0), this actually runs autoDetect()
    via an OBD request while on ATSP0, then checks the SWCAN
    driver state directly: acquired=0 proves no SWCAN probe."""
    sess = BtSession()
    try:
        _echo_off(sess)
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused: %r" % out[-200:]
        out = sess.exchange(b"ATDP\r")
        assert b"GMLAN SWCAN 11/33.33k" in out, \
            "ATDP wrong for D: %r" % out[-300:]
        out = sess.exchange(b"ATDPN\r")
        assert b"D\r\r>" in out, "ATDPN wrong for D: %r" % out[-200:]
        out = sess.exchange(b"ATTP D\r")
        assert b"OK" in out, "ATTP D refused: %r" % out[-200:]
        # Auto must not probe SWCAN: ATSP0 releases, ATDPN is A0.
        out = sess.exchange(b"ATSP0\r")
        assert b"OK" in out, "ATSP0 refused: %r" % out[-200:]
        out = sess.exchange(b"ATDPN\r")
        assert b"A0\r\r>" in out, \
            "ATSP0 must report A0 (auto, none), not D: %r" % out[-200:]
        # Actually run autoDetect(): an OBD request while protoAuto
        # probes AUTO_ORDER (CAN/J1850, no SWCAN). The sim fixture
        # DOES have a vehicle model on CAN, so autoDetect locks
        # onto CAN 6 here (41 00 reply) rather than NO DATA — the
        # assertion that matters is the driver state below
        # (SWCAN never acquired), not which CAN outcome it got.
        out = sess.exchange(b"0100\r", timeout=20)
        assert b"NO DATA" in out or b"41 00" in out, \
            "autoDetect OBD probe unexpected: %r" % out[-300:]
        out = sess.exchange(b"ATDPN\r")
        assert b"D\r\r>" not in out, \
            "autoDetect must not resolve to D: %r" % out[-200:]
    finally:
        sess.close()
    out = _console(sims, b"swcan status")
    assert b"acquired=0" in out, \
        "autoDetect must never acquire SWCAN: %r" % out[-200:]
    print("PASS: T1 ATSP D / ATDP / ATDPN / autoDetect never acquires SWCAN")


def test_t2_obd_on_swcan_refused_no_data(sims):
    """Stage 1 refusal: OBD hex on D -> NO DATA, mode stays alive."""
    sess = BtSession()
    try:
        _echo_off(sess)
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused: %r" % out[-200:]
        start = time.time()
        out = sess.exchange(b"0100\r", timeout=10)
        elapsed = time.time() - start
        assert b"NO DATA" in out, "OBD on D must be NO DATA: %r" % out[-300:]
        assert b"?" not in out, "OBD on D must not answer '?': %r" % out[-300:]
        assert elapsed < 5.0, "OBD on D took %.1fs (hang?)" % elapsed
        out = sess.exchange(b"ATI\r")
        assert b"ELM327 v1.5" in out, "ATI after refusal failed: %r" % out[-200:]
    finally:
        sess.close()
    print("PASS: T2 OBD on SWCAN refused with NO DATA")


def test_t3_atma_drains_swcan_frame(sims):
    """E3/F8: ATMA on D prints a SWCAN frame injected AFTER acquire,
    then STOPPED — and a frame injected BEFORE acquire is gone
    (acquire clears the queue, like hardware Init() resetting the
    MCP2515 RX buffers). The vA23.0 version injected before acquire
    and so could not prove post-acquire drain at all."""
    out = _console(sims, b"swcan inject 1A1 11223344")
    assert b"OK inject" in out, "swcan inject failed: %r" % out[-200:]
    sess = BtSession()
    try:
        _echo_off(sess)
        out = sess.exchange(b"ATH1\r")
        assert b"OK" in out, "ATH1 refused: %r" % out[-200:]
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused: %r" % out[-200:]
        # ATTP D acquires here; the pre-acquire injection above must
        # be cleared by that acquire, not drained by ATMA below.
        out = sess.exchange(b"ATTP D\r")
        assert b"OK" in out, "ATTP D refused: %r" % out[-200:]
        out = _console(sims, b"swcan inject 2B2 55667788")
        assert b"OK inject" in out, "swcan inject failed: %r" % out[-200:]
        sess.send(b"ATMA\r")
        sess._pump(1.0)
        sess.send(b"X")  # lone keypress breaks the monitor (no CR)
        out = sess.read_reply(timeout=8)
        assert b"STOPPED" in out, "ATMA break did not STOPPED: %r" % out[-300:]
        # Headers on: ID 0x2B2 prints as two hex bytes "02 B2".
        assert b"02 B2 55 66 77 88" in out, \
            "post-acquire SWCAN frame not printed by ATMA: %r" % out[-400:]
        assert b"01 A1" not in out, \
            "pre-acquire injection must be cleared by acquire: %r" % out[-400:]
        out = sess.exchange(b"ATI\r")
        assert b"ELM327 v1.5" in out, "ATI after ATMA failed: %r" % out[-200:]
    finally:
        sess.close()
    print("PASS: T3 ATMA drains post-acquire frame, pre-acquire cleared")


def test_t4_atcra_filters_swcan_monitor(sims):
    """E3: ATCRA applies in the SWCAN monitor branch. Frames are
    injected AFTER acquire (ATTP D), as in T3 — pre-acquire
    injections are cleared by acquire and prove nothing here."""
    sess = BtSession()
    try:
        _echo_off(sess)
        out = sess.exchange(b"ATH1\r")
        assert b"OK" in out, "ATH1 refused: %r" % out[-200:]
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused: %r" % out[-200:]
        out = sess.exchange(b"ATTP D\r")
        assert b"OK" in out, "ATTP D refused: %r" % out[-200:]
        out = _console(sims, b"swcan inject 1A1 AABBCCDD")
        assert b"OK inject" in out, "swcan inject 1A1 failed: %r" % out[-200:]
        out = _console(sims, b"swcan inject 2B2 01020304")
        assert b"OK inject" in out, "swcan inject 2B2 failed: %r" % out[-200:]
        out = sess.exchange(b"ATCRA 1A1\r")
        assert b"OK" in out, "ATCRA refused: %r" % out[-200:]
        sess.send(b"ATMA\r")
        sess._pump(1.0)
        sess.send(b"X")
        out = sess.read_reply(timeout=8)
        assert b"STOPPED" in out, "ATMA break did not STOPPED: %r" % out[-300:]
        assert b"01 A1 AA BB CC DD" in out, \
            "ATCRA-passing frame missing: %r" % out[-400:]
        assert b"02 B2" not in out, \
            "ATCRA-filtered frame leaked into monitor: %r" % out[-400:]
        # ATZ resets the filter so later tests start clean.
        out = sess.exchange(b"ATZ\r")
        assert b"ELM327 v1.5" in out, "ATZ after filter test failed: %r" % out[-200:]
    finally:
        sess.close()
    print("PASS: T4 ATCRA filters SWCAN monitor")


def test_t5_acquire_failure_is_no_data_not_hang(sims):
    """E0: one-shot acquire refusal -> NO DATA, mode alive, D kept."""
    out = _console(sims, b"swcan failnext")
    assert b"OK failnext" in out, "swcan failnext failed: %r" % out[-200:]
    sess = BtSession()
    try:
        _echo_off(sess)
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused: %r" % out[-200:]
        start = time.time()
        out = sess.exchange(b"0100\r", timeout=10)
        elapsed = time.time() - start
        assert b"NO DATA" in out, \
            "acquire failure must be NO DATA: %r" % out[-300:]
        assert elapsed < 5.0, "acquire failure took %.1fs (hang?)" % elapsed
        out = sess.exchange(b"ATI\r")
        assert b"ELM327 v1.5" in out, \
            "mode dead after acquire failure: %r" % out[-200:]
        out = sess.exchange(b"ATDPN\r")
        assert b"D\r\r>" in out, \
            "protoNum must stay D after acquire failure: %r" % out[-200:]
    finally:
        sess.close()
    out = _console(sims, b"swcan status")
    assert b"acquired=0" in out, \
        "SWCAN must not be acquired after failure: %r" % out[-200:]
    print("PASS: T5 acquire failure -> NO DATA, no hang")


def test_t6_stn_stm_and_stpx_on_swcan(sims):
    """STN shares the ELM core: STM drains SWCAN, STPX on D is '?'."""
    _console(sims, b"mode stn", settle=1.0)
    sess = BtSession()
    try:
        out = sess.exchange(b"ATI\r", timeout=15)
        assert b"ELM327" in out, "bridge prime after mode stn failed: %r" % out[-200:]
        out = sess.exchange(b"STI\r")
        assert b"STN" in out, "STN dialect not live: %r" % out[-200:]
        _echo_off(sess)
        out = sess.exchange(b"ATH1\r")
        assert b"OK" in out, "ATH1 refused: %r" % out[-200:]
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused in STN: %r" % out[-200:]
        out = sess.exchange(b"ATTP D\r")
        assert b"OK" in out, "ATTP D refused in STN: %r" % out[-200:]
        out = _console(sims, b"swcan inject 3E9 01020304")
        assert b"OK inject" in out, "swcan inject 3E9 failed: %r" % out[-200:]
        # STM 1: counted monitor — one frame, then back to prompt.
        out = sess.exchange(b"STM 1\r", timeout=10)
        assert b"03 E9 01 02 03 04" in out, \
            "STM did not print injected SWCAN frame: %r" % out[-400:]
        # STPX on D must NOT transmit: existing isCan check answers '?'.
        out = sess.exchange(b"STPX H:7E0, D:0100\r", timeout=10)
        assert b"?" in out, "STPX on SWCAN must answer '?': %r" % out[-300:]
    finally:
        sess.close()
        _console(sims, b"mode elm327", settle=1.0)
    print("PASS: T6 STN STM drains SWCAN, STPX on D refused")


def _web_get(path, timeout=10):
    with urllib.request.urlopen(WEB + path, timeout=timeout) as r:
        assert r.status == 200, "GET %s -> %s" % (path, r.status)
        return r.read().decode()


def _web_post(path, fields, timeout=15):
    data = urllib.parse.urlencode(fields).encode()
    req = urllib.request.Request(WEB + path, data=data, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        assert r.status == 200, "POST %s -> %s" % (path, r.status)
        return r.read().decode()


def test_t7_cfg_blob_roundtrip_via_web(sims):
    """E2: /elm_set accepts proto 13 (D) and ATDPN then reports D.

    This caught a real gap: the SuperB web layer rejected 13
    ("Bad value") and had no D dropdown option, so a GUI submit
    after ATSP D would silently revert the protocol. The M2 blob
    (cfgGet/cfgSet) already round-tripped D; the web layer now
    does too.
    """
    form = {
        "proto": "13", "echo": "1", "st": "32", "adapt": "1",
        "txid": "00000000", "rxfilt": "00000000", "rxmask": "00000000",
        "hdr1850": "686AF1", "hdrkline": "686AF1",
        "isoaddr": "33", "isobaud": "10400",
    }
    out = _web_post("/elm_set", form)
    assert "ELM settings applied" in out, \
        "/elm_set must accept proto 13: %r" % out[-400:]
    page = _web_get("/elm")
    assert "GMLAN SWCAN 11/33.33k (monitor-only)" in page, \
        "/elm page must show the D option: %r" % page[-400:]
    sess = BtSession()
    try:
        out = sess.exchange(b"ATDPN\r", timeout=10)
        assert b"D\r\r>" in out, \
            "ATDPN after web set must be D: %r" % out[-200:]
        # F8: the 0x7FF TX-ID cap for D, previously untested (the
        # vA23.0 test used txid=0, which passes any cap). ATSH on D
        # takes the 11-bit path: 0x800 must be refused, 0x7FF and
        # 0x123 accepted. (Stage 1 transmits nothing, so this only
        # proves the stored cap, not a transmitted ID.)
        out = sess.exchange(b"ATSH 800\r", timeout=10)
        assert b"?" in out, \
            "ATSH 800 on D must be refused (cap 0x7FF): %r" % out[-200:]
        out = sess.exchange(b"ATSH 7FF\r", timeout=10)
        assert b"OK" in out, "ATSH 7FF on D refused: %r" % out[-200:]
        out = sess.exchange(b"ATSH 123\r", timeout=10)
        assert b"OK" in out, "ATSH 123 on D refused: %r" % out[-200:]
    finally:
        sess.close()
    # Leave the fixture on auto for any later test in this module.
    form["proto"] = "0"
    out = _web_post("/elm_set", form)
    assert "ELM settings applied" in out, "reset to auto failed: %r" % out[-400:]
    print("PASS: T7 cfg blob round-trips D via web")


def _atma_after_ws_or_defaults(sims, cmd: bytes):
    """Shared F1 reproducer body for ATWS (T8) and ATD (T9).

    Exact vA23.0 failure: ATSP D -> ATMA (acquires) -> break ->
    <cmd> -> ATSP D -> monitor must work again. Before the F1 fix,
    <cmd>'s begin() cleared swcanActive without releasing, and the
    flag-gated busRelease() then skipped the orphaned SWCAN, so
    the second acquire refused and the monitor answered NO DATA
    forever (ATZ could not recover it either). Each run starts
    with ATZ so filters/headers from earlier tests cannot leak in.
    """
    sess = BtSession()
    try:
        out = sess.exchange(b"ATZ\r")
        assert b"ELM327 v1.5" in out, "ATZ failed: %r" % out[-200:]
        _echo_off(sess)
        out = sess.exchange(b"ATH1\r")
        assert b"OK" in out, "ATH1 refused: %r" % out[-200:]
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused: %r" % out[-200:]
        out = sess.exchange(b"ATTP D\r")
        assert b"OK" in out, "ATTP D refused: %r" % out[-200:]
        out = _console(sims, b"swcan inject 1A1 11223344")
        assert b"OK inject" in out, "swcan inject failed: %r" % out[-200:]
        sess.send(b"ATMA\r")
        sess._pump(1.0)
        sess.send(b"X")
        out = sess.read_reply(timeout=8)
        assert b"STOPPED" in out and b"01 A1 11 22 33 44" in out, \
            "first ATMA must print the frame: %r" % out[-400:]
        # The orphan step: warm start / set defaults.
        out = sess.exchange(cmd)
        assert b"OK" in out, "%s refused: %r" % (cmd, out[-200:])
        # begin() resets echo/headers/proto to auto; re-arm them.
        _echo_off(sess)
        out = sess.exchange(b"ATH1\r")
        assert b"OK" in out, "ATH1 refused: %r" % out[-200:]
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused after %s: %r" % (cmd, out[-200:])
        # ATTP D acquires here — and is itself an orphan check:
        # with the bug, busActivate would refuse (SWCAN already
        # acquired by the orphaned session) and answer NO DATA.
        # The injection must come AFTER this acquire: acquire
        # clears the queue (F8), so a pre-acquire injection would
        # correctly vanish and prove nothing.
        out = sess.exchange(b"ATTP D\r")
        assert b"OK" in out, "ATTP D refused after %s (orphan?): %r" % (cmd, out[-200:])
        out = _console(sims, b"swcan inject 2B2 55667788")
        assert b"OK inject" in out, "swcan inject failed: %r" % out[-200:]
        sess.send(b"ATMA\r")
        sess._pump(1.0)
        sess.send(b"X")
        out = sess.read_reply(timeout=8)
        assert b"STOPPED" in out, \
            "second ATMA did not STOPPED after %s: %r" % (cmd, out[-300:])
        assert b"02 B2 55 66 77 88" in out, \
            "second ATMA must print post-%s frame (orphan bug): %r" % (cmd, out[-400:])
        out = sess.exchange(b"ATI\r")
        assert b"ELM327 v1.5" in out, "ATI after %s failed: %r" % (cmd, out[-200:])
    finally:
        sess.close()


def test_t8_atws_does_not_orphan_swcan(sims):
    """F1: ATWS after a SWCAN monitor session must not orphan SWCAN."""
    _atma_after_ws_or_defaults(sims, b"ATWS\r")
    print("PASS: T8 ATWS does not orphan SWCAN")


def test_t9_atd_does_not_orphan_swcan(sims):
    """F1: ATD after a SWCAN monitor session must not orphan SWCAN."""
    _atma_after_ws_or_defaults(sims, b"ATD\r")
    print("PASS: T9 ATD does not orphan SWCAN")


def test_t10_gateway_m2ret_swcan_guard_regression(sims):
    """F8: Gateway and M2RET still acquire/release SWCAN through the
    shared driver after the guard change. This is a lifecycle
    regression guard only — it cannot prove the E0/F3 guard timing
    (sim has no SAM delay/SysTick, no PIO/INT line, and poll() is a
    no-op in sim), and it does not assert any forwarding: Gateway
    stays parked, this only proves its entry/exit still owns and
    releases the SWCAN block, as does M2RET entry/exit."""
    out = _console(sims, b"mode gateway", settle=1.0)
    out = _console(sims, b"swcan status")
    assert b"acquired=1" in out, \
        "Gateway entry must acquire SWCAN: %r" % out[-200:]
    out = _console(sims, b"mode elm327", settle=1.0)
    out = _console(sims, b"swcan status")
    assert b"acquired=0" in out, \
        "leaving Gateway must release SWCAN: %r" % out[-200:]
    out = _console(sims, b"mode m2ret", settle=1.0)
    out = _console(sims, b"swcan status")
    assert b"acquired=1" in out, \
        "M2RET entry must acquire SWCAN: %r" % out[-200:]
    out = _console(sims, b"mode elm327", settle=1.0)
    out = _console(sims, b"swcan status")
    assert b"acquired=0" in out, \
        "leaving M2RET must release SWCAN: %r" % out[-200:]
    print("PASS: T10 Gateway/M2RET SWCAN acquire/release regression")


def test_t11_atma_exits_no_data_on_mid_session_release(sims):
    """R3: a mid-session bus release (recover-failure stand-in) must
    end an unlimited ATMA with NO DATA, not a silent spin. The
    relnext trigger is SIM-only, but the release it fires is the
    real release() path and the exit it exercises (acquired()
    check after poll() -> NO DATA) is the real hardware path.
    Arming happens before ATMA: in ELM mode nothing calls
    swcan::poll() outside the monitor branch, so the one-shot
    survives until ATMA's first loop turn. This does NOT prove
    the hardware recover() path itself (sim poll() is a no-op
    and there is no bus-off in sim) — only that the monitor
    observes a released bus instead of spinning."""
    out = _console(sims, b"swcan relnext")
    assert b"OK relnext" in out, "swcan relnext failed: %r" % out[-200:]
    sess = BtSession()
    try:
        _echo_off(sess)
        out = sess.exchange(b"ATSP D\r")
        assert b"OK" in out, "ATSP D refused: %r" % out[-200:]
        out = sess.exchange(b"ATTP D\r")
        assert b"OK" in out, "ATTP D refused: %r" % out[-200:]
        # Unlimited ATMA, no break key sent: it must exit on its
        # own with NO DATA once poll() releases the bus.
        sess.send(b"ATMA\r")
        out = sess.read_reply(timeout=10)
        assert b"NO DATA" in out, \
            "ATMA after mid-session release must be NO DATA: %r" % out[-400:]
        assert b"STOPPED" not in out, \
            "release exit must be NO DATA, not STOPPED: %r" % out[-400:]
        out = sess.exchange(b"ATI\r")
        assert b"ELM327 v1.5" in out, "ATI after release exit failed: %r" % out[-200:]
    finally:
        sess.close()
    out = _console(sims, b"swcan status")
    assert b"acquired=0" in out, \
        "SWCAN must stay released after the monitor exit: %r" % out[-200:]
    print("PASS: T11 ATMA exits NO DATA on mid-session release")
