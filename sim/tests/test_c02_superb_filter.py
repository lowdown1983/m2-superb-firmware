#!/usr/bin/env python3
"""C02 (vA27.0) SuperB-side tests: drop, never flush, never across owners.

Full stack (broker + sim_m2 + sim_superb). The BT shim on :14024
stands in for a Bluetooth app and the TCP bridge on :14023 stands in
for a TCP app; mode truth comes from GET /api/status (never the GUI
page), and mode switches for setup use the M2 console, not the pipe
under test.

What is proven:
- T2: disconnect variant — [F1], disconnect, reconnect, [7E + frame]
  does not dispatch (the old txFilterReset emit is gone).
- T3: 50 ms boundary — an F1/7E pair in one chunk is dropped; F1,
  100 ms quiet, then 7E does not dispatch; F1, 100 ms quiet, then a
  fresh F1/7E pair is dropped.
- T4: cross-owner — client A (BT) holds F1 and disconnects; client B
  (TCP) sends 7E and does not dispatch. This is a no-dispatch
  regression guard for the per-source filter state and the owner-exit
  resets, not on its own proof of them — that proof is the code
  inspection plus T2/T3/T6.
- T5: legitimate GVRET survives — the SavvyCAN connect sequence
  still gets its replies, and an ELM line containing a mid-line F1
  still answers.
- T6: documented loss, pinned — a trailing lone F1 after >50 ms
  quiet is dropped (no M2RET reply to a following command byte),
  while an adjacent F1 + command byte still answers.
- T7: web control path intact — /api/status, /cap_set and /mode_set
  all complete via mmcTransact with a held app F1 outstanding, and
  a BT injection attempt afterwards still does not dispatch.

Timing margins: quiet waits are 100–150 ms, 2–3x the 50 ms idle
threshold, and either outcome of a race (idle drop or pair drop)
yields no dispatch, so broker scheduling jitter cannot flip a
negative result. No test depends on a sub-50 ms gap.

Honest scope note (T5): a 0xF1 data byte inside a BUILD_CAN_FRAME
has no sim-observable reply (sim CAN does not loop transmitted
frames back to the app), so that sub-case is code review, not a
runtime proof: uartWriteFiltered still emits a held F1 on any
non-0x7E next byte in the same chunk, unchanged from vA26.0.

Requires: pio run -e sim_m2 -e sim_superb
"""

import json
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
CTL_PORT = 14003
TCP_PORT = 14023
BT_PORT = 14024
WEB = "http://127.0.0.1:18080"

CMD_SET_MODE = 0x01
MODE_ELM = 1
MODE_UDS = 3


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


def http_get(path, timeout=4):
    with urllib.request.urlopen(WEB + path, timeout=timeout) as r:
        return r.read().decode("utf-8", errors="replace")


def http_post(path, fields, timeout=6):
    data = urllib.parse.urlencode(fields).encode("utf-8")
    req = urllib.request.Request(WEB + path, data=data, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read().decode("utf-8", errors="replace")


def api_status():
    return json.loads(http_get("/api/status", timeout=3))


def api_mode():
    try:
        return api_status().get("mode")
    except Exception:
        return None


def wait_api_mode(name, timeout=10):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if api_mode() == name:
            return True
        time.sleep(0.3)
    return False


class PipeReader:
    def __init__(self, fobj):
        self.fd = fobj.fileno()
        self.buf = b""

    def expect(self, needle, timeout=20):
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


class BtSession:
    """One BT-shim connection (:14024) to the sim SuperB."""

    def __init__(self):
        self.s = socket.create_connection(("127.0.0.1", BT_PORT), timeout=10)

    def send(self, data):
        self.s.sendall(data)

    def collect(self, duration):
        out = b""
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

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


def mm_frame(cmd, payload=b""):
    frame = bytes([0xF1, 0x7E, 1 + len(payload), cmd]) + bytes(payload)
    x = 0
    for b in frame[3:]:
        x ^= b
    return frame + bytes([x])


def set_mode_frame(mode):
    return mm_frame(CMD_SET_MODE, bytes([mode]))


@pytest.fixture(scope="module")
def sims():
    for p in (M2_BIN, SB_BIN):
        assert os.path.isfile(p), "missing %s — build first" % p
    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        assert wait_port(14001) and wait_port(14002) and wait_port(CTL_PORT)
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
        assert wait_api_mode("elm327", timeout=25), \
            "M2 did not come up in elm327 (mode=%r)" % api_mode()
        yield {"broker": broker, "m2": m2, "sb": sb, "con": con}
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


def console_mode(sims, name):
    """Switch mode via the M2 console; verify via /api/status."""
    sims["m2"].stdin.write(("mode %s\n" % name).encode())
    sims["m2"].stdin.flush()
    time.sleep(0.5)
    sims["con"].drain(0.2)
    assert wait_api_mode(name, timeout=10), \
        "console mode %s did not land (mode=%r)" % (name, api_mode())


def assert_still_elm():
    assert wait_api_mode("elm327", timeout=5), \
        "mode moved away from elm327 (mode=%r)" % api_mode()


def test_t2_disconnect_variant(sims):
    """T2: [F1], disconnect, reconnect, [7E + frame] does not dispatch."""
    console_mode(sims, "elm327")
    s = BtSession()
    s.send(b"\xF1")
    s.close()
    time.sleep(0.5)  # SuperB loop notices the disconnect + drops the hold
    s2 = BtSession()
    try:
        s2.send(set_mode_frame(MODE_UDS)[1:])  # 7E... only
        time.sleep(0.5)
        assert_still_elm()
    finally:
        s2.close()
    print("PASS: T2 disconnect variant — no dispatch after reconnect")


def test_t3_boundary(sims):
    """T3: pair in one chunk dropped; F1 + 100 ms + 7E does not dispatch."""
    console_mode(sims, "elm327")
    # (a) F1/7E pair in a single chunk is dropped by the filter.
    s = BtSession()
    try:
        s.send(set_mode_frame(MODE_UDS))
        time.sleep(0.5)
        assert_still_elm()
    finally:
        s.close()
    # (b) F1, 100 ms quiet (idle drop), then 7E + frame: no dispatch.
    s = BtSession()
    try:
        s.send(b"\xF1")
        time.sleep(0.15)
        s.send(set_mode_frame(MODE_UDS)[1:])
        time.sleep(0.5)
        assert_still_elm()
    finally:
        s.close()
    # (c) F1, 100 ms quiet, then a fresh F1/7E pair: still dropped.
    s = BtSession()
    try:
        s.send(b"\xF1")
        time.sleep(0.15)
        s.send(set_mode_frame(MODE_UDS))
        time.sleep(0.5)
        assert_still_elm()
    finally:
        s.close()
    print("PASS: T3 boundary — pair dropped, idle-dropped F1 does not pair")


def test_t4_cross_owner(sims):
    """T4: BT owner holds F1 and disconnects; TCP owner sends 7E.

    The TCP ATI probe first proves the TCP path itself forwards to
    the M2 and back, so this test can never pass vacuously through a
    dead TCP bridge. Honest caveat: this test also passes on the
    unpatched tree (verified); one unconfirmed hypothesis is that
    the SuperB's 5 s link-reporter transact consumes the stale arm
    in the window (a systematic landing in a 0.5 s window is
    unlikely at that cadence, so this is not established) —
    so T4 is a no-dispatch regression guard, and the DIFFERENTIAL
    proof for the cross-owner window rests on T2/T3/T6 and T1.
    """
    console_mode(sims, "elm327")
    # Positive control for the TCP path itself: ATI over TCP must answer.
    probe = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=10)
    try:
        probe.sendall(b"ATI\r")
        deadline = time.time() + 3
        got = b""
        while time.time() < deadline and b">" not in got:
            r, _, _ = select.select([probe], [], [], 0.3)
            if r:
                chunk = probe.recv(4096)
                if not chunk:
                    break
                got += chunk
        assert b">" in got, "TCP path did not answer ATI: %r" % got
    finally:
        probe.close()
    time.sleep(0.5)  # TCP disconnect releases ownership
    a = BtSession()
    a.send(b"\xF1")
    a.close()
    time.sleep(0.5)  # BT disconnect releases ownership + drops the hold
    tcp = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=10)
    try:
        tcp.sendall(set_mode_frame(MODE_UDS)[1:])
        time.sleep(0.5)
        assert_still_elm()
    finally:
        tcp.close()
    print("PASS: T4 cross-owner — TCP 7E after BT disconnect does not dispatch")


def test_t5_savvycan_survives(sims):
    """T5: SavvyCAN connect sequence + mid-line F1 still work."""
    console_mode(sims, "elm327")
    console_mode(sims, "m2ret")
    s = BtSession()
    try:
        # SavvyCAN connect: E7 E7 F1 0C F1 06 F1 07 F1 01 F1 09.
        s.send(bytes([0xE7, 0xE7, 0xF1, 0x0C, 0xF1, 0x06,
                      0xF1, 0x07, 0xF1, 0x01, 0xF1, 0x09]))
        got = s.collect(2.0)
        assert b"\xf1\x0c\x03" in got, \
            "GET_NUMBUSES reply missing from SavvyCAN connect: %r" % got
        assert b"\xf1\x07\x01" in got, \
            "GET_DEV_INFO reply missing from SavvyCAN connect: %r" % got
        assert b"\xf1\x09\xde\xad" in got, \
            "KEEPALIVE reply missing from SavvyCAN connect: %r" % got
    finally:
        s.close()
    # ELM line with a mid-line F1 still answers (filter emits the held
    # F1 on the next non-0x7E byte; the M2 pump drops the stray F1).
    console_mode(sims, "elm327")
    s = BtSession()
    try:
        s.send(b"\r")  # flush any garbage line left by earlier injections
        s.collect(1.0)
        s.send(b"AT\xf1I\r")
        got = s.collect(3.0)
        assert b">" in got, "ELM did not answer ATI with mid-line F1: %r" % got
    finally:
        s.close()
    print("PASS: T5 SavvyCAN connect replies + ELM line with mid-line F1")


def test_t6_trailing_lone_f1_dropped(sims):
    """T6 (pinned behaviour): trailing lone F1 after quiet is dropped."""
    console_mode(sims, "elm327")
    console_mode(sims, "m2ret")
    s = BtSession()
    try:
        s.send(b"\xF1")
        time.sleep(0.15)  # past the 50 ms idle threshold: SuperB drops it
        s.send(bytes([12]))  # PROTO_GET_NUMBUSES, without its F1 prefix
        got = s.collect(1.0)
        assert b"\xf1\x0c\x03" not in got, \
            "trailing lone F1 survived the idle drop: %r" % got
        # Positive control: an adjacent F1 + command byte still answers.
        s.send(bytes([0xF1, 12]))
        got = s.collect(2.0)
        assert b"\xf1\x0c\x03" in got, \
            "adjacent M2RET prefix stopped answering: %r" % got
    finally:
        s.close()
    print("PASS: T6 trailing lone F1 dropped (pinned), adjacent prefix intact")


def test_t7_web_control_intact(sims):
    """T7: web transacts complete with a held app F1 outstanding."""
    console_mode(sims, "elm327")
    s = BtSession()
    try:
        s.send(b"\xF1")  # held by the BT filter source
        # GET_STATUS transact (mmcTransact) with the hold outstanding.
        j = api_status()
        assert j.get("m2_ok") is True, "/api/status failed: %r" % j
        assert j.get("mode") == "elm327", "mode moved unexpectedly: %r" % j
        # CAP_GRANT transact via the web page.
        page = http_post("/cap_set", {"level": "2"})
        assert "Returned grant" in page, \
            "/cap_set did not complete a grant transact: %s" % page[-400:]
        # SET_MODE transact via the web page.
        page = http_post("/mode_set", {"mode": "3", "confirm": "1"})
        assert "Switched to" in page, \
            "/mode_set did not complete: %s" % page[-400:]
        assert wait_api_mode("uds", timeout=10), \
            "web SET_MODE to uds did not land (mode=%r)" % api_mode()
        # The held F1 is gone (dropped by the transact); a BT injection
        # attempt afterwards still does not dispatch.
        s.send(set_mode_frame(MODE_ELM)[1:])
        time.sleep(0.5)
        assert wait_api_mode("uds", timeout=5), \
            "BT injection after web transact switched mode (mode=%r)" % api_mode()
    finally:
        s.close()
    # Restore elm327 for any later test run sharing this module.
    page = http_post("/mode_set", {"mode": "1", "confirm": "1"})
    assert wait_api_mode("elm327", timeout=10), \
        "restore to elm327 failed (mode=%r)" % api_mode()
    print("PASS: T7 web GET_STATUS/CAP_GRANT/SET_MODE intact + BT injection blocked")
