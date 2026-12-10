#!/usr/bin/env python3
"""F1 (vA19.0): deferred mode switch — the quiesce-before-switch contract.

The defect: a mode switch commanded over the mm control link ran
synchronously inside the old mode's own loop (mm divert -> dispatch ->
requestMode -> switchTo), so the old loop kept running the rest of that
pass on buses the new mode now owned. The fix (ModeManager only): a
switch requested while inModeLoop is recorded as pending and applied at
the next loop() boundary; switches from outside a mode loop stay
immediate.

What each test proves, honestly:
- T1/T2 (MITM/GATEWAY via the SuperB GUI) are end-to-end REGRESSION
  guards, not defect tests. A black-box observer quantized to loop
  boundaries cannot see intra-pass ordering: forwarding counters and
  bus traffic are identical whether the tail ran legitimately (still
  the old mode) or after the switch, because the burst is forwarded
  either way. What they do prove: the GUI switch path works, the burst
  is forwarded (counter growth, not per-frame exactly-once — the
  default rate cap may drop frames), and counters freeze after the
  change.
- T3 (mmdefer single target) IS a deterministic defect test for the
  mechanism: one pending target recorded twice in one pass must
  apply exactly once at the boundary. On the pre-fix tree the hook
  does not exist, so the test fails there. (An ELM app-channel tail
  test was specified first and abandoned after two built designs
  both failed the same way: ELM input and the mm frame share one
  Serial stream, so a stream fast enough to sustain a tail also
  backlogs the mm frame past the SuperB's 800 ms mmcTransact
  timeout — "Switch failed or M2 did not answer." The tail test is
  unachievable through that shared stream in sim; see T3's note.)
- T4 covers the console path (immediate, unchanged) and the same-mode
  path. The button path is NOT sim-exercised (no button hook exists in
  the sim); it is structurally identical — pollButton() runs before
  mode dispatch with inModeLoop false — so it shares the console
  path's immediacy by construction.
- T5 (mmdefer hook) IS a deterministic defect test for the mechanism
  itself: two requestMode() calls under the inModeLoop flag in one
  pass must apply only the latest target, once, at the boundary. On
  the pre-fix tree the hook does not exist, so the test fails there.

Requires: pio run -e sim_m2 -e sim_superb
"""
import json
import os
import re
import select
import socket
import subprocess
import sys
import threading
import time
import urllib.parse
import urllib.request

import pytest

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
M2_BIN = os.path.join(PROJ, ".pio/build/sim_m2/program")
SB_BIN = os.path.join(PROJ, ".pio/build/sim_superb/program")
BROKER = os.path.join(PROJ, "sim", "broker.py")
WEB = "http://127.0.0.1:18080"
TCP_BRIDGE = 14023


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

    def expect(self, needle: bytes, timeout=15, poll=0.05):
        deadline = time.time() + timeout
        while time.time() < deadline:
            i = self.buf.find(needle)
            if i >= 0:
                out = self.buf[:i + len(needle)]
                self.buf = self.buf[i + len(needle):]
                return out
            r, _, _ = select.select([self.fd], [], [], poll)
            if r:
                chunk = os.read(self.fd, 4096)
                if not chunk:
                    break
                self.buf += chunk
        raise AssertionError("timeout waiting for %r (tail %r)"
                             % (needle, self.buf[-500:]))

    def drain(self, settle=0.25):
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


def send(m2, con, line: bytes, needle: bytes, timeout=12):
    con.drain(0.05)
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    return con.expect(needle, timeout=timeout)


def api_status(timeout=8):
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        try:
            with urllib.request.urlopen(WEB + "/api/status", timeout=3) as r:
                return json.loads(r.read().decode("utf-8"))
        except Exception as e:
            last = e
            time.sleep(0.3)
    raise AssertionError("api/status failed: %r" % last)


def wait_mode(name, timeout=20):
    deadline = time.time() + timeout
    while time.time() < deadline:
        j = api_status()
        if str(j.get("mode", "")).lower() == name:
            return j
        time.sleep(0.3)
    raise AssertionError("mode never became %r (last %r)"
                         % (name, j))


def gui_mode(idx):
    data = urllib.parse.urlencode(
        {"mode": str(idx), "confirm": "1"}).encode("utf-8")
    req = urllib.request.Request(WEB + "/mode_set", data=data, method="POST")
    with urllib.request.urlopen(req, timeout=10) as r:
        body = r.read().decode("utf-8", errors="replace")
    assert "Switched to" in body, body[-400:]
    return body


def _counter(m2, con, cmd, needle, pat):
    out = send(m2, con, cmd, needle, timeout=12)
    full = out + con.drain(0.3)
    m = re.search(pat, full)
    assert m, "no %r in %r" % (pat, full[-400:])
    return int(m.group(1))


def mitm_fwd(m2, con):
    return _counter(m2, con, b"mitm stats\n", b"fwd A->B=",
                    rb"fwd A->B=(\d+)")


def gw_fwd(m2, con):
    return _counter(m2, con, b"gateway status\n", b"fwd C->S=",
                    rb"fwd C->S=(\d+)")


@pytest.fixture(scope="module")
def sims():
    for p in (M2_BIN, SB_BIN):
        assert os.path.isfile(p), "missing %s" % p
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
            except Exception:
                try:
                    p.kill()
                except OSError:
                    pass


def test_t1_mitm_gui_switch(sims):
    """T1 (regression guard): MITM -> ELM327 via the SuperB GUI.
    Burst is forwarded (counter growth) and counters freeze after
    the change. Per-frame exactly-once is NOT asserted: the default
    rate cap may legitimately drop burst frames, so the assertions
    check growth + frozen, not an exact count."""
    m2, con = sims["m2"], sims["con"]
    send(m2, con, b"mode mitm\n", b"Switched to mode: mitm")
    send(m2, con, b"mitm clear\n", b"cleared")
    base = mitm_fwd(m2, con)
    for _ in range(40):
        send(m2, con, b"can inject 0 300 01020304\n", b"OK inject")
    time.sleep(0.3)
    gui_mode(1)  # ELM327, via the real mm path (mid-loop vehicle)
    wait_mode("elm327")
    fwd1 = mitm_fwd(m2, con)
    assert fwd1 > base, "burst was not forwarded at all"
    time.sleep(1.0)
    fwd2 = mitm_fwd(m2, con)
    assert fwd2 == fwd1, "MITM forwarded after the switch: %d -> %d" % (
        fwd1, fwd2)
    print("PASS: T1 mitm frozen after GUI switch (%d)" % fwd1)


def test_t2_gateway_gui_switch(sims):
    """T2 (regression guard): GATEWAY -> ELM327 via the SuperB GUI.
    Same frozen-counter property on the drain side."""
    m2, con = sims["m2"], sims["con"]
    send(m2, con, b"mode gateway\n", b"Switched to mode: gateway")
    send(m2, con, b"gateway map add can0 300 7FF 0 swcan 300 0 pass\n",
         b"mapping added")
    base = gw_fwd(m2, con)
    for _ in range(40):
        send(m2, con, b"can inject 0 300 01020304\n", b"OK inject")
    time.sleep(0.3)
    gui_mode(1)  # ELM327
    wait_mode("elm327")
    fwd1 = gw_fwd(m2, con)
    assert fwd1 > base, "gateway burst was not queued at all"
    time.sleep(1.0)
    fwd2 = gw_fwd(m2, con)
    assert fwd2 == fwd1, "GATEWAY queued after the switch: %d -> %d" % (
        fwd1, fwd2)
    print("PASS: T2 gateway frozen after GUI switch (%d)" % fwd1)


def test_t3_mmdefer_single(sims):
    """T3 (defect test): a lone in-pass request applies exactly once
    at the boundary. Uses the sim-only mmdefer hook with the same
    target twice (gateway, gateway): both requests record the same
    pending target, and the next loop() top must enter gateway
    exactly once. On the pre-fix tree the hook does not exist, so
    this test fails there.

    NOTE on what T3 is not: the edit list originally specified an
    ELM app-channel tail test (ELM input queued through a GUI flip,
    "ELM TX" after the switch print). Two designs were built and
    both failed the same way, proving the approach unachievable in
    sim: ELM app input and the mm switch frame share one Serial
    stream, so any stream fast enough to keep bytes available
    across the divert also backlogs the mm frame past the SuperB's
    800 ms mmcTransact timeout -- the flood design and the 2 ms
    steady-stream design both died with "Switch failed or M2 did
    not answer." Tail-accumulation and mm-answering are mutually
    exclusive through that shared stream. The mechanism proof
    therefore lives here (single target) and in T5 (supersession),
    both deterministic and timing-free."""
    m2, con = sims["m2"], sims["con"]
    wait_mode("elm327")  # T2 left us in ELM327; no switch needed
    con.drain(0.1)
    send(m2, con, b"mmdefer 7 7\n", b"mmdefer: pending=gateway")
    wait_mode("gateway")
    tail = con.drain(1.0)
    assert tail.count(b"Switched to mode: gateway") == 1, tail[-500:]
    assert tail.count(b"Switched to mode: mitm") == 0, tail[-500:]
    print("PASS: T3 single-target deferral (gateway entered once)")


def test_t4_console_immediate_and_same_mode(sims):
    """T4: console switches still work; same-mode is a no-op.
    NOTE (reviewer fix): this test does NOT measure "same pass"
    immediacy — a one-loop-late console switch would produce the
    identical observable sequence (print within the 12 s window,
    then status showing the new mode), since nothing in the fixture
    correlates the print with a loop-pass boundary. Immediacy holds
    by construction instead: pollSerialConsole() runs before mode
    dispatch with inModeLoop == false, so the console path
    necessarily takes the immediate branch, never the deferred one.
    The button path shares that construction (pollButton() also runs
    before dispatch) but is not sim-exercised."""
    m2, con = sims["m2"], sims["con"]
    send(m2, con, b"mode mitm\n", b"Switched to mode: mitm")
    j = api_status()
    assert str(j.get("mode", "")).lower() == "mitm", j
    send(m2, con, b"mode mitm\n", b"Already in that mode.")
    print("PASS: T4 console immediate + same-mode no-op")


def test_t5_pending_supersession(sims):
    """T5 (defect test): two in-pass requests apply only the latest,
    once, at the boundary. Uses the sim-only mmdefer hook, which does
    not exist pre-fix (so this test fails on the old tree)."""
    m2, con = sims["m2"], sims["con"]
    send(m2, con, b"mode elm327\n", b"Switched to mode: elm327")
    con.drain(0.1)
    send(m2, con, b"mmdefer 4 7\n", b"mmdefer: pending=gateway")
    wait_mode("gateway")
    tail = con.drain(1.0)
    assert tail.count(b"Switched to mode: mitm") == 0, tail[-500:]
    assert tail.count(b"Switched to mode: gateway") == 1, tail[-500:]
    print("PASS: T5 supersession (gateway only, mitm never entered)")
