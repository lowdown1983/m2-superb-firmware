#!/usr/bin/env python3
"""vA21.0 ISO-TP timing profiles (corrected edit list E1/E2/E3/E5/E6).

What this file proves, and what it honestly cannot prove in sim:

- PROVED: the N_As / N_Bs split exists and is wired. With nAs=0 the
  first-Flow-Control wait never runs, so a TX multi-frame request
  fails even though the sim ECU would answer instantly; with nBs=0
  and nAs=1000 the same request succeeds, proving nBs does NOT
  govern the first FC wait. (nAs=0 is a test boundary only, never a
  recommended value — it means "never wait for FC".)
- PROVED: the WAIT cap is configurable with default 3. With
  wftmax=5, a waitfc 3 fault succeeds; with the default 3 it fails.
- PROVED: ELM actually USES its explicit profile, not just that it
  does not mutate the default. With the global default set to
  nAs=0, a long ELM TX multi-frame still succeeds — it would
  fail with NO DATA if ELM fell back to the global default.
- PROVED: ELM does not mutate the global default. After an ELM
  session, `isotp show` still reports the 15765-2 defaults.
- NOT PROVED for OBD2 profile-use: the OBD2 poller sends
  single-frame requests only, so its TX timers never engage in
  sim and profile-use cannot be distinguished there. OBD2
  profile-use is a code-inspection claim only (all seven sites
  pass &kObdTp); the no-leak property (global default unchanged
  after OBD paths) follows from the same explicit-pass design.
- NOT PROVED in sim: true millisecond timing (e.g. FC at 20 ms vs
  30 ms under the 25 ms N_As bound). The sim ECU answers FC
  instantly and has no FC-delay fault, so a 20/30 ms discrimination
  test cannot be built without new sim machinery. That gap is
  documented here rather than faked with a timing race.
- NOT PROVED in sim: the per-block N_Bs wait. The sim ECU always
  answers TX FC with BS=0 (send-all), so the per-block FC wait
  never runs in sim. The split is verified by code inspection
  (txPayload's per-block loop uses v.nBsMs, the first-FC loop
  uses v.nAsMs) and by the nBs=0 / nAs=1000 test above.

Console knobs used: `isotp set nas|nbs|ncr|wftmax` and `isotp show`
(new in vA21.0; the old fields and the `p2` console token are
unchanged — the p2InfoMs rename is internal only, see E5).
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

# 12-byte UDS request: 22 F1 90 + padding. UDS console caps a raw
# service at 12 bytes, and 12 > 7, so this is a TX multi-frame
# (FF + FC + CFs) on the firmware side. The sim ECU ignores the
# padding (it only requires reqLen >= 3 for 0x22) and answers the
# 20-byte VIN multi-frame for DID F190.
LONG_VIN = b"uds 22 F1 90 00 00 00 00 00 00 00 00 00"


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
        assert wait_port(BT_PORT, 25), "SuperB BT shim never came up"

        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        yield {"m2": m2, "sb": sb, "broker": broker}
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


@pytest.fixture(scope="module")
def uds_console(sims):
    m2 = sims["m2"]
    con = PipeReader(m2.stdout)
    deadline = time.time() + 20
    while time.time() < deadline:
        r, _, _ = select.select([con.fd], [], [], 0.3)
        if r:
            con.buf += os.read(con.fd, 4096)
        if b"M2-MULTIMODE" in con.buf:
            break
    assert b"M2-MULTIMODE" in con.buf, "no banner"
    con.buf = b""
    m2.stdin.write(b"mode uds\n")
    m2.stdin.flush()
    deadline = time.time() + 10
    while time.time() < deadline:
        r, _, _ = select.select([con.fd], [], [], 0.3)
        if r:
            con.buf += os.read(con.fd, 4096)
        if b"UDS mode" in con.buf:
            break
    assert b"UDS mode" in con.buf, "uds mode never came up"
    con.drain(0.2)
    return m2, con


def _cmd(m2, con, line: bytes, wait=0.6):
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    time.sleep(wait)
    return con.drain(0.4)


def _show(m2, con):
    return _cmd(m2, con, b"isotp show")


def _restore_defaults(m2, con):
    _cmd(m2, con, b"isotp set nas 1000")
    _cmd(m2, con, b"isotp set nbs 1000")
    _cmd(m2, con, b"isotp set ncr 1000")
    _cmd(m2, con, b"isotp set wftmax 3")
    _cmd(m2, con, b"vehicle faultresp off")


def test_v21_defaults(uds_console):
    """Boot defaults: nAs/nBs/nCr 1000, WAIT cap 3, p2/p2* unchanged."""
    m2, con = uds_console
    out = _show(m2, con)
    assert b"nAs=1000" in out, "nAs default not 1000: %r" % out[-300:]
    assert b"nBs=1000" in out, "nBs default not 1000: %r" % out[-300:]
    assert b"nCr=1000" in out, "nCr default not 1000: %r" % out[-300:]
    assert b"nWftMax=3" in out, "WAIT cap default not 3: %r" % out[-300:]
    assert b"p2=50" in out, "p2 (informational) changed: %r" % out[-300:]
    assert b"p2*=5000" in out, "p2* changed: %r" % out[-300:]
    print("PASS: vA21 defaults nAs/nBs/nCr 1000, wftmax 3, p2/p2* unchanged")


def test_v21_set_roundtrip(uds_console):
    """New console fields round-trip and restore cleanly."""
    m2, con = uds_console
    try:
        _cmd(m2, con, b"isotp set nas 25")
        _cmd(m2, con, b"isotp set nbs 75")
        _cmd(m2, con, b"isotp set ncr 150")
        _cmd(m2, con, b"isotp set wftmax 5")
        out = _show(m2, con)
        assert b"nAs=25" in out, "nas set failed: %r" % out[-300:]
        assert b"nBs=75" in out, "nbs set failed: %r" % out[-300:]
        assert b"nCr=150" in out, "ncr set failed: %r" % out[-300:]
        assert b"nWftMax=5" in out, "wftmax set failed: %r" % out[-300:]
    finally:
        _restore_defaults(m2, con)
    out = _show(m2, con)
    assert b"nAs=1000" in out and b"nBs=1000" in out \
        and b"nCr=1000" in out and b"nWftMax=3" in out, \
        "restore failed: %r" % out[-300:]
    print("PASS: vA21 nas/nbs/ncr/wftmax round-trip + restore")


def test_v21_nas_split(uds_console):
    """nAs governs the FIRST FC wait; nBs does not.

    Baseline: the 12-byte VIN request succeeds (TX multi-frame).
    nBs=0, nAs=1000: still succeeds — nBs cannot be the first-FC
    window, or this would fail like the next case.
    nAs=0, nBs=1000: fails with NO DATA — the first-FC window
    never runs, so the TX multi-frame cannot proceed even though
    the sim ECU would answer FC instantly.
    """
    m2, con = uds_console
    out = _cmd(m2, con, LONG_VIN, wait=1.5)
    assert b"62 F1 90" in out, "baseline long VIN failed: %r" % out[-400:]
    try:
        _cmd(m2, con, b"isotp set nbs 0")
        out = _cmd(m2, con, LONG_VIN, wait=1.5)
        assert b"62 F1 90" in out, \
            "nBs=0 broke the first FC wait (split violated): %r" % out[-400:]
        _cmd(m2, con, b"isotp set nbs 1000")
        _cmd(m2, con, b"isotp set nas 0")
        out = _cmd(m2, con, LONG_VIN, wait=1.5)
        assert b"62 F1 90" not in out, \
            "nAs=0 still completed a TX multi-frame: %r" % out[-400:]
        assert b"NO DATA" in out, \
            "expected NO DATA with nAs=0: %r" % out[-400:]
    finally:
        _restore_defaults(m2, con)
    out = _cmd(m2, con, LONG_VIN, wait=1.5)
    assert b"62 F1 90" in out, "VIN failed after nas restore: %r" % out[-400:]
    print("PASS: vA21 nAs/nBs split (nAs=0 fails, nBs=0 passes first FC)")


def test_v21_wftmax_override(uds_console):
    """WAIT cap follows the configured value, default still 3.

    waitfc 3 makes the sim ECU emit 3 WAIT FCs then CTS on the
    next TX multi-frame. With wftmax=5 that succeeds; with the
    default 3 it must fail (fails on the 3rd consecutive WAIT).
    """
    m2, con = uds_console
    try:
        _cmd(m2, con, b"isotp set wftmax 5")
        _cmd(m2, con, b"vehicle faultresp waitfc 3")
        out = _cmd(m2, con, LONG_VIN, wait=1.5)
        assert b"62 F1 90" in out, \
            "wftmax=5 + waitfc 3 should succeed: %r" % out[-400:]
        _cmd(m2, con, b"isotp set wftmax 3")
        _cmd(m2, con, b"vehicle faultresp waitfc 3")
        out = _cmd(m2, con, LONG_VIN, wait=1.5)
        assert b"62 F1 90" not in out, \
            "default wftmax=3 + waitfc 3 should fail: %r" % out[-400:]
        assert b"NO DATA" in out, \
            "expected NO DATA at default WAIT cap: %r" % out[-400:]
        # MINOR-1: wftmax=0 means zero tolerance, not unlimited.
        _cmd(m2, con, b"isotp set wftmax 0")
        _cmd(m2, con, b"vehicle faultresp waitfc 1")
        out = _cmd(m2, con, LONG_VIN, wait=1.5)
        assert b"62 F1 90" not in out, \
            "wftmax=0 + waitfc 1 should fail: %r" % out[-400:]
        assert b"NO DATA" in out, \
            "expected NO DATA at wftmax=0: %r" % out[-400:]
    finally:
        _restore_defaults(m2, con)
    print("PASS: vA21 wftmax override (5 passes waitfc 3, 3 fails, 0 fails first WAIT)")


def _bt(cmd: bytes, timeout=15):
    s = socket.create_connection(("127.0.0.1", BT_PORT), timeout=10)
    try:
        s.settimeout(0.5)
        s.sendall(cmd)
        deadline = time.time() + timeout
        buf = b""
        while time.time() < deadline:
            try:
                chunk = s.recv(4096)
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


def test_v21_elm_profile_actually_used(uds_console):
    """ELM must USE its explicit profile, not fall back to global (MAJOR-3).

    The global default is set to nAs=0, which kills any TX
    multi-frame that uses it (see test_v21_nas_split). A long ELM
    request — 12 bytes, so a TX multi-frame on the firmware side,
    answered by the sim ECU's VIN multi-frame — must still
    succeed, proving ELM obdCan used its own 15765-4 profile.
    A plain `0100` would not prove this: single-frame requests
    never touch the FC timers.
    """
    m2, con = uds_console
    _cmd(m2, con, b"isotp set nas 0")
    _cmd(m2, con, b"mode elm327", wait=1.0)
    try:
        out = _bt(b"ATSP6\r")
        assert b"OK" in out or b">" in out, "ATSP6 failed: %r" % out[-200:]
        out = _bt(b"22F190000000000000000000\r")
        assert b"NO DATA" not in out, \
            "ELM long request failed under global nas=0 (profile not used): %r" % out[-300:]
        assert b"62 F1 90" in out, \
            "expected VIN from ELM long request: %r" % out[-300:]
    finally:
        _cmd(m2, con, b"mode uds", wait=1.0)
        con.drain(0.2)
        _restore_defaults(m2, con)
    print("PASS: vA21 ELM uses its explicit OBD profile (succeeds under global nas=0)")


def test_v21_obd_profile_no_leak(uds_console):
    """ELM session must not mutate the global ISO-TP default (E3).

    ELM obdCan passes the 15765-4 profile explicitly. After an
    ELM 0100, switching back to UDS and running `isotp show`
    must still report the 15765-2 defaults. If ELM had mutated
    the global default instead, show would read 25/75/150.
    This test runs last: it switches modes away and back.
    """
    m2, con = uds_console
    _cmd(m2, con, b"mode elm327", wait=1.0)
    try:
        out = _bt(b"ATSP6\r")
        assert b"OK" in out or b">" in out, "ATSP6 failed: %r" % out[-200:]
        out = _bt(b"0100\r")
        assert b"NO DATA" not in out, "ELM 0100 failed: %r" % out[-300:]
        assert b"41 00" in out, "expected 41 00: %r" % out[-300:]
    finally:
        _cmd(m2, con, b"mode uds", wait=1.0)
        con.drain(0.2)
    out = _show(m2, con)
    assert b"nAs=1000" in out, "global nAs leaked from ELM: %r" % out[-300:]
    assert b"nBs=1000" in out, "global nBs leaked from ELM: %r" % out[-300:]
    assert b"nCr=1000" in out, "global nCr leaked from ELM: %r" % out[-300:]
    print("PASS: vA21 ELM OBD profile does not leak into global default")
