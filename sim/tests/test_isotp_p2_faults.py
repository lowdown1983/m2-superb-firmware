#!/usr/bin/env python3
"""P2-3 hostile multi-frame response faults + extended DLC/FS / waitfc suite.

Original: wrong SN / stall / short DLC.

Arms the sim ECU one-shot fault knob (`vehicle faultresp …`) and drives
the firmware ISO-TP client through the UDS console against the VIN
multi-frame response (22 F1 90 → 20-byte 62 F1 90 + VIN).

Expected firmware behaviour (verified against isotp.cpp):
  - wrong SN  → stream dropped, console NO DATA, VIN tail absent
  - stall     → N_Cr timeout, console NO DATA
  - short DLC → request resolves (data or NO DATA) within timeout; M2 still
                answers a follow-up command (no hang). Content is
                characterize-only — do not assert specific payload.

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

# ASCII tail of VIN "1G1YY25R6X5100001" → "...5100001"
VIN_TAIL = b"35 31 30 30 30 30 31"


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
    # Multi-frame WRITE requests (0x2E) need ALLOW_DIAGNOSTIC_WRITE;
    # escalate in the sim (grant 2, test-only) — cf. test_isotp_p1_78.
    m2.stdin.write(b"cap grant 2\n")
    m2.stdin.flush()
    con.drain(0.2)
    return m2, con


def _cmd(m2, con, line: bytes, wait=0.8):
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    time.sleep(wait)
    return con.drain(0.4)


def test_p2_fault_wrongsn(uds_console):
    """wrongsn: CF SN sequence 1,3 → firmware drops stream → NO DATA, no VIN."""
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp wrongsn")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    out = _cmd(m2, con, b"uds 22 F1 90", wait=4.0)
    assert b"NO DATA" in out, \
        "wrongsn: expected NO DATA, got: %r" % out[-400:]
    assert VIN_TAIL not in out, \
        "wrongsn: VIN tail present — stream was not dropped: %r" % out[-400:]
    # Confirm one-shot auto-disarm: next request is clean.
    out = _cmd(m2, con, b"uds 22 F1 90", wait=4.0)
    assert VIN_TAIL in out or b"62 F1 90" in out or b"62F190" in out, \
        "one-shot failed — second VIN still broken: %r" % out[-400:]
    print("PASS: P2-3 wrongsn → NO DATA, stream dropped, one-shot clean")


def test_p2_fault_stall(uds_console):
    """stall: FF then silence → N_Cr timeout → NO DATA."""
    m2, con = uds_console
    _cmd(m2, con, b"isotp set ncr 400")
    try:
        out = _cmd(m2, con, b"vehicle faultresp stall")
        assert b"OK" in out, "arm failed: %r" % out[-200:]
        out = _cmd(m2, con, b"uds 22 F1 90", wait=4.0)
        assert b"NO DATA" in out, \
            "stall: expected NO DATA after N_Cr, got: %r" % out[-400:]
        assert VIN_TAIL not in out, \
            "stall: VIN tail present — stream completed: %r" % out[-400:]
    finally:
        _cmd(m2, con, b"isotp set ncr 1000")
    print("PASS: P2-3 stall → NO DATA after N_Cr")


def test_p2_fault_shortcf(uds_console):
    """shortcf: CFs with DLC=4 — firmware must REJECT the truncated CFs.

    Phase2 hardening: the CF path validates f.length against the chunk
    it needs (7 bytes for a full CF); a DLC=4 CF invalidates the stream,
    so the VIN request resolves as NO DATA — never a payload reassembled
    from bytes beyond the declared DLC. A hang or unresponsive follow-up
    is also a hard failure.
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp shortcf 4")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    out = _cmd(m2, con, b"uds 22 F1 90", wait=4.0)
    assert len(out) > 0, "shortcf: empty output (possible hang)"
    print("P2-3 shortcf response: %r" % out[-300:])
    assert b"NO DATA" in out, \
        "shortcf: truncated CFs were not rejected: %r" % out[-300:]
    assert b"RX 7E8" not in out, \
        "shortcf: payload reassembled from beyond-DLC bytes: %r" % out[-300:]
    # Follow-up command must still work (M2 not wedged).
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "shortcf: follow-up TesterPresent failed (M2 wedged?): %r" % out2[-300:]
    print("PASS: P2-3 shortcf → resolved + follow-up OK (no hang)")


# ---------------------------------------------------------------------------
# Extended-faultresp DLC / FS suite (frame-level cases + waitfc)
# Each: arm → request resolves within timeout → follow-up still works →
# one-shot disarmed. Since the phase2 firmware hardening (DLC validation
# + reserved-FS rejection in isotp.cpp), the faulted cases assert the
# firmware REJECTS the malformed frame: NO DATA, no reassembled payload.
# ---------------------------------------------------------------------------

def test_p2_fault_shortsf(uds_console):
    """shortsf: SF response with declared DLC=2 — firmware must REJECT it.

    The TesterPresent positive response is a 3-byte SF (02 7E 00); with
    DLC=2 the declared payload byte is missing, so phase2 validation
    drops the frame and the request resolves as NO DATA.
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp shortsf 2")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    out = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert len(out) > 0, "shortsf: empty output (possible hang)"
    print("P2 shortsf response: %r" % out[-300:])
    assert b"NO DATA" in out, \
        "shortsf: truncated SF was not rejected: %r" % out[-300:]
    assert b"7E 00" not in out, \
        "shortsf: response read from beyond-DLC bytes: %r" % out[-300:]
    # one-shot: next TesterPresent is clean positive
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "shortsf: follow-up / one-shot failed: %r" % out2[-300:]
    print("PASS: P2 shortsf → resolved + follow-up OK")


def test_p2_fault_shortff(uds_console):
    """shortff: VIN FF with declared DLC=4 — firmware must REJECT it.

    The FF declares a 20-byte total; its initial payload needs 6 bytes
    (DLC 8). With DLC=4 the frame does not contain its declared initial
    payload, so phase2 validation drops it: no reassembly, NO DATA.
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp shortff 4")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    out = _cmd(m2, con, b"uds 22 F1 90", wait=4.0)
    assert len(out) > 0, "shortff: empty output (possible hang)"
    print("P2 shortff response: %r" % out[-300:])
    assert b"NO DATA" in out, \
        "shortff: truncated FF was not rejected: %r" % out[-300:]
    assert b"RX 7E8" not in out, \
        "shortff: payload reassembled from beyond-DLC bytes: %r" % out[-300:]
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "shortff: follow-up failed (M2 wedged?): %r" % out2[-300:]
    print("PASS: P2 shortff → resolved + follow-up OK")


def test_p2_fault_shortfc(uds_console):
    """shortfc 3: ECU FC with declared DLC=3 — boundary-valid, must COMPLETE.

    DLC=3 is exactly PCI+BS+STmin, the minimum a valid FC needs, so the
    phase2 length check (fc.length < ao+3) must ACCEPT it and the
    multi-frame transfer completes. Trigger: multi-frame request so
    startRxMulti emits an FC. Long WriteDataByIdentifier payload forces
    FF from the firmware TX path.
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp shortfc 3")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    # 0x2E F190 + 20 data bytes → multi-frame request (SF cap is 7)
    payload = b"uds 2E F1 90 " + b"11 " * 20
    _cmd(m2, con, payload.strip(), wait=1.0)  # arm-confirm warning
    out = _cmd(m2, con, payload.strip(), wait=4.0)  # identical repeat executes
    assert len(out) > 0, "shortfc: empty output (possible hang)"
    print("P2 shortfc characterize: %r" % out[-300:])
    assert b"NO DATA" not in out and b"RX 7E8" in out, \
        "shortfc: transfer did not complete: %r" % out[-300:]
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "shortfc: follow-up failed (M2 wedged?): %r" % out2[-300:]
    print("PASS: P2 shortfc → resolved + follow-up OK")


def test_p2_fault_badfc(uds_console):
    """badfc 2 (OVFLW): request-side MF → FC Overflow → timeout/NO DATA, no hang."""
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp badfc 2")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    payload = b"uds 2E F1 90 " + b"22 " * 20
    _cmd(m2, con, payload.strip(), wait=1.0)  # arm-confirm warning
    out = _cmd(m2, con, payload.strip(), wait=4.0)  # identical repeat executes
    assert len(out) > 0, "badfc: empty output (possible hang)"
    # OVFLW must surface as NO DATA (TX aborted), not a hang or a response.
    print("P2 badfc characterize: %r" % out[-300:])
    assert b"NO DATA" in out, \
        "badfc: expected NO DATA on FC Overflow: %r" % out[-300:]
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "badfc: follow-up failed (M2 wedged?): %r" % out2[-300:]
    print("PASS: P2 badfc → resolved + follow-up OK")


def test_p2_fault_shortfc_rejected(uds_console):
    """shortfc 2: ECU FC with declared DLC=2 — firmware must REJECT it.

    An FC needs PCI, BS and STmin (3 bytes); with DLC=2 the phase2
    length check drops the frame, N_Bs expires, and the transfer
    resolves as NO DATA — the firmware must not read BS/STmin from
    beyond the declared DLC.
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp shortfc 2")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    payload = b"uds 2E F1 90 " + b"55 " * 20
    _cmd(m2, con, payload.strip(), wait=1.0)  # arm-confirm warning
    out = _cmd(m2, con, payload.strip(), wait=4.0)  # identical repeat executes
    assert len(out) > 0, "shortfc2: empty output (possible hang)"
    print("P2 shortfc2 response: %r" % out[-300:])
    assert b"NO DATA" in out, \
        "shortfc2: truncated FC was not rejected: %r" % out[-300:]
    assert b"RX 7E8" not in out, \
        "shortfc2: transfer completed on a truncated FC: %r" % out[-300:]
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "shortfc2: follow-up failed (M2 wedged?): %r" % out2[-300:]
    print("PASS: P2 shortfc 2 → rejected (NO DATA) + follow-up OK")


def test_p2_fault_badfc_reserved(uds_console):
    """badfc 5 (reserved FS): firmware must treat reserved FS as invalid.

    ISO 15765-2 defines FS 0=CTS, 1=WAIT, 2=OVFLW; 3-15 are reserved.
    Pre-hardening firmware fell through to CTS on any other FS value,
    continuing a transfer on attacker/broken-ECU-controlled BS/STmin.
    Phase2: reserved FS -> FC_TIMEOUT -> NO DATA.
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp badfc 5")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    payload = b"uds 2E F1 90 " + b"66 " * 20
    _cmd(m2, con, payload.strip(), wait=1.0)  # arm-confirm warning
    out = _cmd(m2, con, payload.strip(), wait=4.0)  # identical repeat executes
    assert len(out) > 0, "badfc5: empty output (possible hang)"
    print("P2 badfc5 response: %r" % out[-300:])
    assert b"NO DATA" in out, \
        "badfc5: reserved FS was not rejected: %r" % out[-300:]
    assert b"RX 7E8" not in out, \
        "badfc5: transfer completed on a reserved FS: %r" % out[-300:]
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "badfc5: follow-up failed (M2 wedged?): %r" % out2[-300:]
    print("PASS: P2 badfc 5 (reserved FS) → rejected (NO DATA) + follow-up OK")


def test_p2_fault_waitfc_ok(uds_console):
    """waitfc 2: two WAIT then CTS → firmware restarts N_Bs → transfer proceeds.

    Multi-frame request; ECU emits WAIT,WAIT,CTS. Cap is 3 consecutive, so
    2 must succeed (or at least resolve without wedging the console).
    """
    m2, con = uds_console
    out = _cmd(m2, con, b"vehicle faultresp waitfc 2")
    assert b"OK" in out, "arm failed: %r" % out[-200:]
    payload = b"uds 2E F1 90 " + b"33 " * 20
    _cmd(m2, con, payload.strip(), wait=1.0)  # arm-confirm warning
    out = _cmd(m2, con, payload.strip(), wait=5.0)  # identical repeat executes
    assert len(out) > 0, "waitfc2: empty output (possible hang)"
    print("P2 waitfc2 characterize: %r" % out[-300:])
    assert b"NO DATA" not in out and b"RX 7E8" in out, \
        "waitfc2: transfer did not complete after 2 WAITs: %r" % out[-300:]
    out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
    assert b"7E 00" in out2 or b"7E00" in out2, \
        "waitfc2: follow-up failed: %r" % out2[-300:]
    print("PASS: P2 waitfc 2 → resolved + follow-up OK (N_Bs restarted)")


def test_p2_fault_waitfc_timeout(uds_console):
    """waitfc 3: three consecutive WAIT → firmware FC_TIMEOUT (A2-2 cap)."""
    m2, con = uds_console
    # Shorten N_Bs so the test doesn't sit on the default 1000 ms x retries
    _cmd(m2, con, b"isotp set nbs 300")
    try:
        out = _cmd(m2, con, b"vehicle faultresp waitfc 3")
        assert b"OK" in out, "arm failed: %r" % out[-200:]
        payload = b"uds 2E F1 90 " + b"44 " * 20
        _cmd(m2, con, payload.strip(), wait=1.0)  # arm-confirm warning
        out = _cmd(m2, con, payload.strip(), wait=5.0)  # identical repeat executes
        assert len(out) > 0, "waitfc3: empty output (possible hang)"
        # 3 consecutive WAITs hit the firmware cap -> FC_TIMEOUT -> NO DATA.
        print("P2 waitfc3 characterize: %r" % out[-300:])
        assert b"NO DATA" in out, \
            "waitfc3: expected NO DATA (FC_TIMEOUT): %r" % out[-300:]
        out2 = _cmd(m2, con, b"uds 3E 00", wait=2.0)
        assert b"7E 00" in out2 or b"7E00" in out2, \
            "waitfc3: follow-up failed: %r" % out2[-300:]
    finally:
        _cmd(m2, con, b"isotp set nbs 1000")
    print("PASS: P2 waitfc 3 → resolved (timeout path) + follow-up OK")
