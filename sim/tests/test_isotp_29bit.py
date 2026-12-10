#!/usr/bin/env python3
"""P2 ISO-TP 29-bit client-path coverage (vA13.0).

Drives the 29-bit ISO-TP *client* path (ELM obdCan -> isotp::requestMulti
with Endpoint.extended=true) against the sim ECU's 29-bit responders
(ECU0 18DA10F1->18DAF110, ECU1 18DA11F1->18DAF111):

- P2-1a: ATSP7 (29/500) functional 0x18DB33F1 + 010C -> SF on 18DAF110.
- P2-1b: ATH1 header echo proves the 29-bit response ID (18 DA F1 10).
- P2-1c: ATSH 18DA11F1 physical + 010C -> SF on 18DAF111 (ECU1).
- P2-1d: 29-bit multi-frame client RX: 22F190 via ELM on ATSP7 ->
  20-byte VIN reassembled through requestMulti (FF + FC + CFs on 29-bit IDs).

Already covered elsewhere (not repeated here): 29-bit raw frame TX/RX and
FC continuation via console `can tx` (test_vehicle_mf.py,
test_vehicle_multi.py).

Known limitation (P2-0(a), Marcus 2026-10-19): the UDS console endpoint()
is 11-bit only by documented design, so 29-bit through the UDS console
path is out of scope. The ELM obdRequest path above is the 29-bit ISO-TP
client exercised here.

P2-2/P2-3 (extended/mixed addressing vectors, 29-bit error vectors) need a
sim-ECU responder that speaks address-extension bytes / misbehaves on
29-bit — sim expansion (Grok's lane), requested in the sim thread.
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

    def expect(self, needle: bytes, timeout=15):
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
                             % (needle, self.buf[-200:]))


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
        assert wait_port(18080, 25), "SuperB web :18080 never came up"
        assert wait_port(BT_PORT, 25), "SuperB BT shim :14024 never came up"

        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        con = PipeReader(m2.stdout)
        con.expect(b"M2-MULTIMODE", timeout=20)
        m2.stdin.write(b"mode elm327\n")
        m2.stdin.flush()
        time.sleep(1.0)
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


def _elm(cmd: bytes):
    out = _bt(cmd if cmd.endswith(b"\r") else cmd + b"\r")
    assert b"OK" in out or b">" in out, "%r failed: %r" % (cmd, out[-200:])
    return out


def test_p2_29bit_functional_sf(sims):
    """P2-1a: ATSP7 functional 0x18DB33F1 + 010C -> SF on 18DAF110.

    Exercises obdCan -> requestMulti with Endpoint.extended=true, the
    29-bit ISO-TP client path no test drove before (existing 29-bit tests
    use raw `can tx` frames only).
    """
    _elm(b"ATSP7")
    out = _elm(b"010C")
    assert b"NO DATA" not in out, "no 29-bit response: %r" % out[-300:]
    assert b"41 0C" in out, "expected 41 0C, got %r" % out[-300:]
    print("PASS: P2-1a 29-bit functional SF via client path")


def test_p2_29bit_header_echo(sims):
    """P2-1b: ATH1 header echo proves the response rode a 29-bit ID.

    With headers on, obdCan prints a 4-byte header for extended frames;
    18 DA F1 10 proves ECU0 answered on its 29-bit response ID (an 11-bit
    path could never produce this).
    """
    _elm(b"ATH1")
    out = _elm(b"010C")
    assert b"18 DA F1 10" in out, \
        "expected 29-bit header 18 DA F1 10, got %r" % out[-300:]
    _elm(b"ATH0")
    print("PASS: P2-1b 29-bit header echo 18 DA F1 10")


def test_p2_29bit_physical_atsh(sims):
    """P2-1c: ATSH 18DA11F1 physical + 010C -> SF on 18DAF111 (ECU1).

    Exercises the Phase 9 ATSH CAN header override on a 29-bit ID through
    the client path.
    """
    _elm(b"ATH1")
    _elm(b"ATSH 18DA11F1")
    out = _elm(b"010C")
    assert b"NO DATA" not in out, "no ECU1 29-bit response: %r" % out[-300:]
    assert b"18 DA F1 11" in out, \
        "expected ECU1 header 18 DA F1 11, got %r" % out[-300:]
    _elm(b"ATH0")
    _elm(b"ATSP7")  # reset the ATSH override (cleared on protocol change)
    print("PASS: P2-1c 29-bit physical via ATSH -> 18 DA F1 11")


def test_p2_29bit_multiframe_vin(sims):
    """P2-1d: 29-bit multi-frame client RX — 22F190 via ELM on ATSP7.

    obdRequest parses arbitrary hex, so a UDS DID read rides the 29-bit
    client path: the sim ECU answers with FF + CFs on 18DAF110 and the M2
    must FC and reassemble the 20-byte VIN through requestMulti.
    """
    _elm(b"ATSP7")
    out = _elm(b"22F190")
    assert b"NO DATA" not in out, "29-bit multi-frame stalled: %r" % out[-400:]
    assert b"62 F1 90" in out, "no VIN header 62 F1 90: %r" % out[-400:]
    # VIN tail "5100001" rides in the last CF — only arrives if the M2 sent
    # Flow Control and reassembled on the 29-bit path.
    assert b"35 31 30 30 30 30 31" in out, \
        "VIN tail missing — 29-bit multi-frame reassembly broken: %r" \
        % out[-400:]
    print("PASS: P2-1d 29-bit multi-frame VIN reassembled via client path")
