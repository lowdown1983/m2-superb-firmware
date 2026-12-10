#!/usr/bin/env python3
"""D9: SuperB<->M2 link logging (vA18.0).

Full stack (broker + sim_m2 + sim_superb), modeled on test_bee_fault.py
+ test_diag_events.py. Proves:
  (a) console `linklog`: default level 2, `level 3` applies, bad arg
      leaves the level unchanged;
  (b) GET /api/status (drives CMD_GET_STATUS over the mm channel)
      produces a `[link] mm GET_STATUS -> OK` line in the SD event
      queue (via the sim-only `sdlog evdump` hook) at L2;
  (c) broker corruption on the SuperB->M2 direction is counted
      (badXor > 0 on the console) and lands an anomaly line in evdump;
      the link recovers after `none`;
  (d) at L1 a further /api/status produces NO new dispatch line, but
      the framesOk counter still increments;
  (e) POST /log_set with linklevel=3 moves the M2 level to 3 (and
      /log shows 3 selected); linklevel=9 leaves the M2 untouched;
  (f) BT shim connect/disconnect on :14024 is forwarded by the SuperB
      watcher as CMD_LINK_EVENT (linkEvents counter grows);
  (g) direct-mm CFG/PERSIST writes carrying a bad level byte (9) are
      rejected by the M2 itself (BAD_ARG dispatch lines) with NOTHING
      applied — the GUI path cannot produce this frame (it validates
      first), so the frame is fed through the real parser via the
      sim-only `mminject` console hook; a valid injected write applies.

Review-verified instead of sim-tested (D2 precedent — too slow for the
gate): the 150 s quiet transition + recovery line and the 10-minute
summary cadence (the `linklog summary` console hook that emits the
same line on demand IS exercised in test_a). GET_VOLTAGE line gating
(L2 silent / L3 logged) shares the noteReply code path with
GET_STATUS; the voltage poll cadence (~30 s) makes an in-gate
assertion timing-fragile, so it is covered by the L1/L2 dispatch-line
absence checks here + review.

Requires: pio run -e sim_m2 -e sim_superb
"""
import json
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

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
M2_BIN = os.path.join(PROJ, ".pio/build/sim_m2/program")
SB_BIN = os.path.join(PROJ, ".pio/build/sim_superb/program")
BROKER = os.path.join(PROJ, "sim", "broker.py")
CTL_PORT = 14003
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


def fault_cmd(line: str, timeout=5) -> str:
    s = socket.create_connection(("127.0.0.1", CTL_PORT), timeout=timeout)
    try:
        s.sendall((line.strip() + "\n").encode("utf-8"))
        s.settimeout(timeout)
        buf = b""
        while b"\n" not in buf:
            chunk = s.recv(256)
            if not chunk:
                break
            buf += chunk
        return buf.decode("utf-8", errors="replace").strip()
    finally:
        s.close()


def http_get(path, timeout=4):
    with urllib.request.urlopen(WEB + path, timeout=timeout) as r:
        return r.read().decode("utf-8", errors="replace")


def http_post(path, fields, timeout=6):
    data = urllib.parse.urlencode(fields).encode("utf-8")
    req = urllib.request.Request(WEB + path, data=data, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read().decode("utf-8", errors="replace")


def api_status_tolerant():
    """GET /api/status; returns parsed JSON or None (link may be down)."""
    try:
        return json.loads(http_get("/api/status", timeout=3))
    except Exception:
        return None


def wait_m2_ok(want: bool, timeout=25):
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        j = api_status_tolerant()
        last = j
        if j is not None and bool(j.get("m2_ok")) is want:
            return j
        time.sleep(0.4)
    raise AssertionError("m2_ok never became %s (last=%r)" % (want, last))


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

        wait_m2_ok(True, timeout=25)
        yield {"broker": broker, "m2": m2, "sb": sb, "con": con}
    finally:
        try:
            fault_cmd("none")
        except OSError:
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


def _cmd(sims, line: bytes, wait=0.8) -> bytes:
    m2, con = sims["m2"], sims["con"]
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    time.sleep(wait)
    return con.drain(0.4)


def _evdump(sims) -> bytes:
    return _cmd(sims, b"sdlog evdump", wait=0.6)


def _linklog(sims) -> dict:
    """Parse the `linklog` console status into a dict of ints."""
    out = _cmd(sims, b"linklog", wait=0.6)
    d = {}
    m = re.search(rb"linklog level: (\d+)", out)
    if m:
        d["level"] = int(m.group(1))
    for k in (b"framesOk", b"statusPolls", b"voltPolls", b"badXor",
              b"badLen", b"unknownCmd", b"linkEvents"):
        m = re.search(k + rb"=(\d+)", out)
        if m:
            d[k.decode()] = int(m.group(1))
    assert "level" in d, "no linklog status parsed from %r" % out[-300:]
    return d


def test_a_console_levels(sims):
    """(a) default 2; set 3 applies; bad arg keeps the level; summary hook."""
    d = _linklog(sims)
    assert d["level"] == 2, "default level is not 2: %r" % d

    out = _cmd(sims, b"linklog level 3", wait=0.8)
    assert b"linklog level set to 3" in out, "set 3 failed: %r" % out[-300:]
    assert _linklog(sims)["level"] == 3

    out = _cmd(sims, b"linklog level 9", wait=0.6)
    assert b"usage: linklog level" in out, "bad arg not rejected: %r" % out[-200:]
    assert _linklog(sims)["level"] == 3, "bad arg changed the level"

    # The on-demand summary hook emits the L1 summary line via dbg::.
    _cmd(sims, b"linklog level 2", wait=0.8)  # restore default for later tests
    assert _linklog(sims)["level"] == 2
    _cmd(sims, b"linklog summary", wait=0.6)
    dump = _evdump(sims)
    assert b"[link] summary lvl=2 frames=" in dump, \
        "no summary line in evdump: %r" % dump[-400:]
    print("PASS: (a) console level default/set/bad-arg + summary hook")


def test_b_api_status_line_l2(sims):
    """(b) /api/status at L2 lands a GET_STATUS dispatch line in evdump."""
    assert _linklog(sims)["level"] == 2
    j = wait_m2_ok(True, timeout=15)
    assert j["m2_ok"] is True
    dump = _evdump(sims)
    assert b"[link] mm GET_STATUS -> OK" in dump, \
        "no GET_STATUS line in evdump: %r" % dump[-400:]
    assert b"[link] link up: first mm frame" in dump, \
        "no first-frame line in evdump: %r" % dump[-400:]
    print("PASS: (b) GET_STATUS dispatch line + first-frame line at L2")


def test_c_corrupt_counted(sims):
    """(c) broker corruption B (SuperB->M2) is counted + logged; recovers."""
    fault_cmd("none")
    wait_m2_ok(True, timeout=15)
    before = _linklog(sims)

    # Every SuperB->M2 chunk gets a bit flipped: the M2 must reject
    # frames (bad XOR, occasionally bad LEN) instead of acting on them.
    r = fault_cmd("corrupt B 100")
    assert "corrupt" in r and "B=100%" in r, r
    for _ in range(8):
        api_status_tolerant()
        time.sleep(0.2)
    fault_cmd("none")

    after = _linklog(sims)
    assert after["badXor"] > before["badXor"], \
        "badXor did not increase under corruption: %r -> %r" % (before, after)
    dump = _evdump(sims)
    assert b"[link] anomaly:" in dump, \
        "no anomaly line in evdump: %r" % dump[-400:]

    wait_m2_ok(True, timeout=25)
    print("PASS: (c) corruption counted (badXor %d -> %d) + anomaly line + recovery"
          % (before["badXor"], after["badXor"]))


def test_d_l1_no_dispatch_lines(sims):
    """(d) at L1, polls still count but produce no dispatch lines."""
    _cmd(sims, b"linklog level 1", wait=0.8)
    assert _linklog(sims)["level"] == 1
    dump0 = _evdump(sims)
    n0 = dump0.count(b"[link] mm GET_STATUS")
    f0 = _linklog(sims)["framesOk"]

    j = wait_m2_ok(True, timeout=15)
    assert j["m2_ok"] is True

    f1 = _linklog(sims)["framesOk"]
    assert f1 > f0, "framesOk did not increment at L1: %d -> %d" % (f0, f1)
    dump1 = _evdump(sims)
    n1 = dump1.count(b"[link] mm GET_STATUS")
    assert n1 <= n0, "dispatch line appeared at L1: %d -> %d" % (n0, n1)

    _cmd(sims, b"linklog level 2", wait=0.8)  # restore for later tests
    assert _linklog(sims)["level"] == 2
    print("PASS: (d) L1 counts frames without dispatch lines")


def test_e_log_page_level(sims):
    """(e) /log_set linklevel drives the M2 level; 9 is rejected."""
    page = http_get("/log")
    assert "name='linklevel'" in page, "/log has no level select"
    assert "value='2' selected" in page, "/log does not preselect 2: %s" % page[-400:]

    http_post("/log_set", {"save": "1", "linklevel": "3"})
    deadline = time.time() + 10
    lvl = None
    while time.time() < deadline:
        lvl = _linklog(sims)["level"]
        if lvl == 3:
            break
        time.sleep(0.5)
    assert lvl == 3, "M2 level did not become 3 after /log_set: %r" % lvl

    page = http_get("/log")
    assert "value='3' selected" in page, "/log does not show 3 selected"

    # Out-of-range: SuperB keeps the legacy 1-byte payload; M2 untouched.
    http_post("/log_set", {"save": "1", "linklevel": "9"})
    time.sleep(1.0)
    assert _linklog(sims)["level"] == 3, "linklevel=9 changed the M2 level"

    http_post("/log_set", {"save": "1", "linklevel": "2"})  # restore
    deadline = time.time() + 10
    while time.time() < deadline:
        if _linklog(sims)["level"] == 2:
            break
        time.sleep(0.5)
    assert _linklog(sims)["level"] == 2
    print("PASS: (e) /log level select round-trips; 9 rejected")


def test_f_bt_link_event(sims):
    """(f) BT shim connect/disconnect grows the linkEvents counter."""
    assert wait_port(BT_PORT, 15), "BT shim :14024 never came up"
    base = _linklog(sims)["linkEvents"]

    s = socket.create_connection(("127.0.0.1", BT_PORT), timeout=10)
    try:
        deadline = time.time() + 25  # watcher gate is 5 s; be generous
        n = base
        while time.time() < deadline:
            n = _linklog(sims)["linkEvents"]
            if n > base:
                break
            time.sleep(1.0)
        assert n > base, "linkEvents did not grow on BT connect: %d" % base
        base = n
    finally:
        s.close()

    deadline = time.time() + 25
    n = base
    while time.time() < deadline:
        n = _linklog(sims)["linkEvents"]
        if n > base:
            break
        time.sleep(1.0)
    assert n > base, "linkEvents did not grow on BT disconnect: %d" % base
    print("PASS: (f) BT connect/disconnect forwarded as link events")


def _mm_hex(payload: bytes) -> str:
    """LEN PAYLOAD XOR as hex (the bytes after the F1 7E prefix)."""
    x = 0
    for b in payload:
        x ^= b
    return (bytes([len(payload)]) + payload + bytes([x])).hex()


def test_g_mm_bad_level_rejected(sims):
    """(g) bad level byte over mm -> ST_BAD_ARG, nothing applied."""
    assert _linklog(sims)["level"] == 2
    page = http_get("/log")
    assert "name='ignorecd' value='1' checked" not in page, \
        "ignoreCd unexpectedly on at test start"

    n_bad0 = _evdump(sims).count(b"-> BAD_ARG")

    # CFG write [ignoreCd=1, level=9]: the bad level must veto the
    # WHOLE write — ignoreCd must not flip either (validate-before-
    # apply). PERSIST write with the same payload: same contract.
    _cmd(sims, ("mminject " + _mm_hex(bytes([0x3B, 1, 9]))).encode())
    _cmd(sims, ("mminject " + _mm_hex(bytes([0x3C, 1, 9]))).encode())

    dump = _evdump(sims)
    assert b"[link] mm SDLOG_CFG -> BAD_ARG" in dump, \
        "no CFG BAD_ARG line in evdump: %r" % dump[-400:]
    assert b"[link] mm SDLOG_PERSIST -> BAD_ARG" in dump, \
        "no PERSIST BAD_ARG line in evdump: %r" % dump[-400:]
    assert dump.count(b"-> BAD_ARG") >= n_bad0 + 2
    assert _linklog(sims)["level"] == 2, "bad level changed the live level"
    page = http_get("/log")
    assert "name='ignorecd' value='1' checked" not in page, \
        "bad-level write flipped ignoreCd (validate-before-apply broken)"

    # Positive control: a valid injected CFG write applies live.
    _cmd(sims, ("mminject " + _mm_hex(bytes([0x3B, 0, 3]))).encode())
    assert _linklog(sims)["level"] == 3, "valid injected CFG did not apply"
    _cmd(sims, ("mminject " + _mm_hex(bytes([0x3B, 0, 2]))).encode())
    assert _linklog(sims)["level"] == 2

    wait_m2_ok(True, timeout=15)  # unsolicited replies did not wedge the SuperB
    print("PASS: (g) bad level -> BAD_ARG x2, nothing applied; valid frame applies")
