#!/usr/bin/env python3
"""vA17.0: RX-ID gate in isotp::waitFrame() — contract tests.

Before vA17.0 every promiscuous ISO-TP endpoint (rxAnyId == 0) fed ALL
CAN traffic into reassembly: vehicle broadcasts churned the 4 slots and
inflated [busstat] RX overflow (~9-22/s in Bolt field logs LOG00002/3/7),
and a broadcast First Frame could make us transmit an OVFLW Flow Control
on 0x7DF. The gate drops non-response IDs BEFORE ISO-TP parsing:

- 11-bit standard set: 0x7E8..0x7EF (genuine ELM327 default filter)
- 29-bit: 0x18DAxxF1 / 0x18DAF1xx (tester pair, F1 = tester address)
- ATCRA/ATCF/ATCM set -> that filter REPLACES the standard set
- drops counted via busstat `dropped` (no wire-format change)
- discovery's functional endpoint is exempt (rxGateOff) — NOT testable
  here: the sim ECU fleet answers only on standard-set IDs, so no
  non-standard responder exists to prove the exemption with. The
  exemption is pinned by code review, not by this file.

Hostile traffic is delivered by the sim ECU itself (`vehicle gatejunk
sf|ff`, one-shot): it injects broadcast-shaped frames on non-response
IDs immediately before its genuine response, inside the same receive
window. Console injection between requests cannot do this —
isotp::requestMulti drains the bus before transmitting, by design.

Tests (ordered; one module-scoped sim pair, one BT ELM session):
  1. genuine 11-bit response (0x7E8) still answers 010C
  2. fake Single Frame on a broadcast ID (0x0C9, marker payload BEEF)
     is dropped at the gate — never displayed as a response
  3. six broadcast First Frames from distinct IDs: busstat dropped >= 6,
     rxOverflow == 0, and txFrames == 1 (the request only — no OVFLW FC
     was transmitted for traffic that was never ours). This is the
     LOG00002-style replay, reduced to counters.
  4. multi-frame RECEIVE still reassembles: 22F190 -> VIN via FF/FC/CF
     on 0x7E8 (this exercises the receive loop, where the M2 generates
     FC — not the transmit FC-wait; see test 8 for that path)
  5. 29-bit response (0x18DAF110, ATSP7) passes the gate
  6. ATCRA 0C9 replaces the set: the fake 0x0C9 frame now passes and the
     genuine 0x7E8 response is gated out; ATCM 0 restores the standard set
  7. ATMA monitor still sees raw broadcasts (monitor path is NOT gated)
  8. STPX multi-frame TRANSMIT end-to-end (the transmit FC-wait path).
     STPX itself is gate-exempt (review F1: user-addressed, physical-
     style; STCFCPA pairs govern its FC IDs). The non-standard-pair
     scenario is NOT constructible here — the sim ECU fleet has no
     non-standard responder — so the exemption is pinned by review and
     this test guards the FC-wait path against regression.
  9. UDS regressions: physical (exact rxAnyId) uds 10 03 -> 50 03, and
     functional (gated, rxAnyId == 0) uds 10 03 -> 50 03

Also review-pinned, not sim-tested (no fixture can produce them):
the 0x18DAxxF1 request-direction pattern (mask arithmetic verified in
review) and OBD2-poller gating (the poller's own suite,
test_obd2_poller.py, covers its receive path in the full gate).

Requires: pio run -e sim_m2 -e sim_superb
"""
import os
import re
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

VIN17 = "1G1YY25R6X5100001"  # sim vehicle_ecu fixture VIN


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
    """One persistent BT-shim connection with prompt-delimited reads."""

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
        ctx = {"m2": m2, "con": con, "bt": BtSession()}
        # Lock the CAN protocol (auto-detect against the sim ECU).
        out = ctx["bt"].exchange(b"0100\r", timeout=25)
        assert b"41 00" in out, "protocol lock failed: %r" % out[-300:]
        yield ctx
        ctx["bt"].close()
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


def _console(sims, line: bytes, needle: bytes = None, settle=0.4) -> bytes:
    m2, con = sims["m2"], sims["con"]
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    if needle is not None:
        assert con.expect(needle, timeout=10), \
            "console %r never answered %r" % (line, needle)
        return con.drain(0.15)
    return con.drain(settle)


def _squish(reply: bytes) -> bytes:
    """ELM replies without spaces/CR/LF — for payload marker checks."""
    return reply.replace(b" ", b"").replace(b"\r", b"").replace(b"\n", b"")


def _busstat_can0(sims) -> dict:
    out = _console(sims, b"busstat", settle=0.6)
    m = re.search(
        rb"CAN0:\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)",
        out)
    assert m, "no CAN0 busstat line: %r" % out[-400:]
    keys = ("tx", "rx", "txbytes", "rxbytes", "ovf", "txfail", "boff", "dropped")
    return {k: int(v) for k, v in zip(keys, m.groups())}


def test_genuine_11bit_response_accepted(sims):
    out = sims["bt"].exchange(b"010C\r")
    assert b"41 0C" in out, "genuine 0x7E8 response gated out: %r" % out[-300:]
    print("PASS: genuine 11-bit response passes the gate")


def test_fake_sf_on_broadcast_id_dropped(sims):
    # The sim ECU precedes its genuine 010C response with a forged SF on
    # 0x0C9 (a Bolt broadcast ID) carrying marker bytes BE EF.
    before = _busstat_can0(sims)
    _console(sims, b"vehicle gatejunk sf", needle=b"OK gatejunk sf")
    out = sims["bt"].exchange(b"010C\r")
    sq = _squish(out)
    assert b"410C" in sq, "no 010C response at all: %r" % out[-300:]
    assert b"BEEF" not in sq, \
        "forged broadcast SF was parsed as a response: %r" % out[-300:]
    after = _busstat_can0(sims)
    assert after["dropped"] > before["dropped"], \
        "gate drop was not counted (dropped %d -> %d)" % (
            before["dropped"], after["dropped"])
    print("PASS: forged SF on broadcast ID dropped at the gate")


def test_broadcast_ff_storm_no_overflow_no_fc(sims):
    _console(sims, b"busstat reset", needle=b"Bus stats reset")
    # Six First Frames (len 20) from six distinct non-response IDs —
    # more senders than the 4 reassembly slots — precede the genuine
    # 0100 response inside its receive window.
    _console(sims, b"vehicle gatejunk ff", needle=b"OK gatejunk ff")
    out = sims["bt"].exchange(b"0100\r")
    assert b"41 00" in out, "genuine response lost in FF storm: %r" % out[-300:]
    st = _busstat_can0(sims)
    assert st["dropped"] >= 6, \
        "gate drops not counted (dropped=%d): %r" % (st["dropped"], st)
    assert st["ovf"] == 0, \
        "broadcast FFs still exhausted reassembly slots (ovf=%d)" % st["ovf"]
    assert st["tx"] == 1, \
        "tx=%d, expected 1 (the request) — an OVFLW FC was transmitted " \
        "for broadcast traffic" % st["tx"]
    print("PASS: FF storm gated — dropped=%d ovf=0 tx=1" % st["dropped"])


def test_multiframe_vin_still_reassembles(sims):
    out = sims["bt"].exchange(b"22F190\r", timeout=20)
    sq = _squish(out)
    vin_hex = VIN17.encode().hex().upper().encode()
    assert vin_hex in sq, \
        "multi-frame VIN did not reassemble through the gate: %r" % out[-400:]
    print("PASS: multi-frame VIN reassembled through the gate (receive loop)")


def test_29bit_response_accepted(sims):
    out = sims["bt"].exchange(b"ATSP7\r")
    assert b"OK" in out, "ATSP7 refused: %r" % out[-200:]
    out = sims["bt"].exchange(b"010C\r")
    assert b"41 0C" in out, \
        "29-bit response 0x18DAF110 gated out: %r" % out[-300:]
    out = sims["bt"].exchange(b"ATSP6\r")
    assert b"OK" in out, "ATSP6 restore refused: %r" % out[-200:]
    print("PASS: 29-bit response passes the gate; protocol restored")


def test_atcra_override_replaces_standard_set(sims):
    bt = sims["bt"]
    out = bt.exchange(b"ATCRA0C9\r")
    assert b"OK" in out, "ATCRA refused: %r" % out[-200:]
    _console(sims, b"vehicle gatejunk sf", needle=b"OK gatejunk sf")
    out = bt.exchange(b"010C\r")
    sq = _squish(out)
    # With ATCRA=0x0C9 the gate uses idMatch INSTEAD of the standard set:
    # the forged 0x0C9 frame is now the only "response", the genuine
    # 0x7E8 answer is gated out.
    assert b"410CBEEF" in sq, \
        "ATCRA-passing frame did not come through: %r" % out[-300:]
    assert sq.count(b"410C") == 1, \
        "genuine 0x7E8 response leaked through an ATCRA override: %r" % out[-300:]
    out = bt.exchange(b"ATCM0\r")
    assert b"OK" in out, "ATCM0 refused: %r" % out[-200:]
    out = bt.exchange(b"010C\r")
    sq = _squish(out)
    assert b"410C" in sq and b"BEEF" not in sq, \
        "standard set not restored after ATCM0: %r" % out[-300:]
    print("PASS: ATCRA replaces the standard set; ATCM0 restores it")


def test_atma_still_sees_broadcasts(sims):
    bt = sims["bt"]
    _console(sims, b"vehicle broadcast on", needle=b"OK broadcast on")
    try:
        _console(sims, b"vehicle broadcast tick", needle=b"OK tick")
        bt.send(b"ATMA\r")
        bt._pump(1.2)
        buf = bt.buf
        bt.buf = b""
        # 0x0C9's payload (C0 0B B8 ...) must be visible raw — the
        # monitor path reads the bus directly and is NOT gated.
        assert b"C0 0B B8" in buf, \
            "ATMA did not show the 0x0C9 broadcast: %r" % buf[-300:]
        bt.send(b"X")  # break the monitor (byte is drained, vA16.0)
        bt.read_reply(timeout=10)
    finally:
        _console(sims, b"vehicle broadcast off", needle=b"OK broadcast off")
    print("PASS: ATMA still sees raw broadcasts (monitor ungated)")


def test_stpx_multiframe_transmit_fc_wait(sims):
    """STPX MF transmit: 18-byte payload -> FF, ECU FC, CFs, response.

    Guards the transmit FC-wait call sites in isotp::txPayload (the
    receive tests never drive them). Tier B (vA26.0) ended the old
    "STPX is gate-exempt" rule for 0x11/0x2E, so the original 0x2E
    payload is now refused with '?'; the payload here is 0x31 with
    the same multi-frame shape instead, which still passes the gate
    — the service byte is incidental to the FC-wait coverage, and
    the sim ECU answers any 0x31 with a raw frame line.
    """
    bt = sims["bt"]
    _console(sims, b"mode stn", settle=0.8)
    out = bt.exchange(b"STI\r")
    assert b"STN" in out, "STN dialect not live: %r" % out[-200:]
    payload = "31" + VIN17.encode().hex().upper()
    cmd = ("STPX H:7E0, D:%s, R:1, T:2000\r" % payload).encode()
    out = bt.exchange(cmd, timeout=20)
    assert b"FC RX TIMEOUT" not in out, \
        "STPX MF transmit stalled at the FC wait: %r" % out[-300:]
    assert b"NO DATA" not in out, \
        "STPX MF transmit got no response: %r" % out[-300:]
    # The sim ECU answers the 0x31 with an NRC or a positive frame —
    # either is a raw frame line of space-separated hex bytes.
    frames = [l for l in out.split(b"\r")
              if re.fullmatch(rb"[0-9A-Fa-f]{2}( [0-9A-Fa-f]{2})+", l.strip())]
    assert frames, "no response frame printed by STPX: %r" % out[-300:]
    _console(sims, b"mode elm327", settle=0.8)
    print("PASS: STPX multi-frame transmit completed (FC wait healthy)")


def test_uds_physical_exact_match_regression(sims):
    _console(sims, b"mode uds", needle=b"UDS mode")
    out = _console(sims, b"uds 10 03", settle=1.2)
    assert b"50 03" in out, \
        "UDS physical (exact rxAnyId) broken by the gate: %r" % out[-300:]
    # Functional addressing runs the SAME service on the gated
    # promiscuous endpoint (rxAnyId == 0, tx 0x7DF): the 0x7E8 response
    # is inside the standard set and must still arrive.
    _console(sims, b"uds func", needle=b"Functional addressing")
    out = _console(sims, b"uds 10 03", settle=1.2)
    assert b"50 03" in out, \
        "UDS functional (gated) broken by the gate: %r" % out[-300:]
    _console(sims, b"uds phys", settle=0.5)
    _console(sims, b"mode elm327", settle=0.8)
    print("PASS: UDS physical exact-match + functional gated paths unaffected")
