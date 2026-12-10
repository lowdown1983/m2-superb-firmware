#!/usr/bin/env python3
"""B2: oracle cross-check — our ISO-TP/UDS formats vs udsoncan + can-isotp.

Pure-Python, no sim binaries: udsoncan (UDS codec) and can-isotp's
TransportLayer (ISO-TP, the same stack udsoncan's PythonIsoTpConnection
wraps) are driven over in-memory queues, and their frames are compared
against the fixed vectors our sim ECU produces (pinned in
test_vehicle_mf.py / test_vehicle_uds.py).

Skipped unless udsoncan + can-isotp + python-can are installed
(`pip install udsoncan python-can can-isotp`; CI installs them).

What is compared:
  - VIN response (62 F1 90 + 17 ASCII) encodes to the exact FF/CF byte
    sequence our sim emits.
  - Feeding our sim's VIN FF/CF frames into the oracle reassembles the
    same payload.
  - BS=1: receiver FCs 30 01 00, one CF per FC (same as our sim).
  - 32-bit FF escape format for a > 4095-byte payload.
  - FC policy difference (documented, not a failure): isotp defaults to
    BS=8 (30 08 00); our sim sends BS=0 (30 00 00). Both are valid.
  - Wrong-SN CF: isotp surfaces WrongSequenceNumberError; our sim aborts
    silently. Both are conforming; the difference is documented.
  - UDS codec: 22 F1 90 request encodes; VIN / NRC / 0x50+P2 responses
    parse.
"""
import queue
import time

import pytest

udsoncan = pytest.importorskip("udsoncan")
isotp = pytest.importorskip("isotp")
pytest.importorskip("can")

from isotp import Address, AddressingMode, TransportLayer  # noqa: E402
from udsoncan import Request, Response  # noqa: E402
from udsoncan.services import ReadDataByIdentifier  # noqa: E402

VIN_PAYLOAD = bytes.fromhex("62f190") + b"1G1YY25R6X5100001"
VIN_FRAMES = ["101462f190314731", "2159593235523658", "2235313030303031"]


def _pair(params_a=None, params_b=None):
    """Two TransportLayers wired back-to-back over in-memory queues.

    Returns (layer_a, layer_b, frames_a_to_b, frames_b_to_a).
    Layer A is the tester (txid 7E0 / rxid 7E8), B is the ECU side.
    """
    q_ab, q_ba = queue.Queue(), queue.Queue()
    frames_ab, frames_ba = [], []

    def rxfn_b(timeout):
        try:
            return q_ab.get(timeout=timeout)
        except queue.Empty:
            return None

    def txfn_a(msg):
        frames_ab.append(bytes(msg.data))
        q_ab.put(msg)

    def rxfn_a(timeout):
        try:
            return q_ba.get(timeout=timeout)
        except queue.Empty:
            return None

    def txfn_b(msg):
        frames_ba.append(bytes(msg.data))
        q_ba.put(msg)

    addr_a = Address(AddressingMode.Normal_11bits, txid=0x7E0, rxid=0x7E8)
    addr_b = Address(AddressingMode.Normal_11bits, txid=0x7E8, rxid=0x7E0)
    a = TransportLayer(rxfn_a, txfn_a, addr_a, params=params_a)
    b = TransportLayer(rxfn_b, txfn_b, addr_b, params=params_b)
    a.start()
    b.start()
    return a, b, frames_ab, frames_ba


def _stop(*layers):
    for layer in layers:
        try:
            layer.stop()
        except Exception:
            pass


def test_oracle_vin_encode_matches_sim():
    """can-isotp encodes the VIN payload to our sim's exact FF/CF bytes."""
    a, b, fab, _ = _pair()
    try:
        a.send(VIN_PAYLOAD)
        time.sleep(0.5)
        assert [f.hex() for f in fab] == VIN_FRAMES, \
            "oracle encode differs from sim vectors: %r" % [f.hex() for f in fab]
        assert b.recv() == VIN_PAYLOAD
    finally:
        _stop(a, b)


def test_oracle_vin_decode_from_sim_frames():
    """Our sim's VIN frames reassemble to the VIN payload in the oracle."""
    q = queue.Queue()
    received = []

    def rxfn(timeout):
        try:
            return q.get(timeout=timeout)
        except queue.Empty:
            return None

    def txfn(msg):
        received.append(bytes(msg.data))

    # Tester-side layer: receives ECU responses on 7E8.
    addr = Address(AddressingMode.Normal_11bits, txid=0x7E0, rxid=0x7E8)
    layer = TransportLayer(rxfn, txfn, addr)
    layer.start()
    try:
        from isotp import CanMessage
        for hexdata in VIN_FRAMES:
            q.put(CanMessage(arbitration_id=0x7E8, data=bytes.fromhex(hexdata)))
            time.sleep(0.05)
        deadline = time.time() + 2.0
        out = None
        while time.time() < deadline:
            out = layer.recv()
            if out is not None:
                break
            time.sleep(0.05)
        assert out == VIN_PAYLOAD, "oracle decode of sim frames: %r" % (out,)
    finally:
        layer.stop()


def test_oracle_bs1_flow():
    """Receiver blocksize=1 → FC 30 01 00 per CF, same as our sim's BS=1."""
    a, b, fab, fba = _pair(params_a={"blocksize": 1})
    try:
        b.send(VIN_PAYLOAD)
        time.sleep(0.5)
        assert [f.hex() for f in fab] == ["300100", "300100"], \
            "expected two BS=1 FCs, got %r" % [f.hex() for f in fab]
        assert [f.hex() for f in fba] == VIN_FRAMES
        assert a.recv() == VIN_PAYLOAD
    finally:
        _stop(a, b)


def test_oracle_fc_default_blocksize_documented():
    """isotp's default FC is BS=8 (30 08 00); our sim sends BS=0.

    Both are valid ISO-TP. This pins the policy difference so a future
    reader doesn't 'fix' one side to match the other.
    """
    a, b, _, fba = _pair()
    try:
        a.send(VIN_PAYLOAD)
        time.sleep(0.5)
        assert fba and fba[0] == bytes.fromhex("300800"), \
            "isotp default FC must be 30 08 00, got %r" % [f.hex() for f in fba]
        assert b.recv() == VIN_PAYLOAD
    finally:
        _stop(a, b)


def test_oracle_escape_format():
    """Payload > 4095 B → FF escape: 10 00 + 32-bit length (our sim's RX
    escape path accepts this format for lengths <= 256)."""
    a, b, fab, _ = _pair(params_b={"max_frame_size": 8192})
    try:
        big = bytes(range(256)) * 17  # 4352 bytes
        a.send(big)
        time.sleep(0.8)
        assert fab, "no frames emitted for escape payload"
        assert fab[0][:6] == bytes.fromhex("100000001100"), \
            "escape FF must be 10 00 + 32-bit len 0x1100, got %r" % fab[0][:6].hex()
        assert b.recv() == big
    finally:
        _stop(a, b)


def test_oracle_wrong_sn_surfaces_error():
    """Wrong-SN CF → isotp reports WrongSequenceNumberError (our sim aborts
    silently; both conform, difference documented)."""
    errors = []

    def err_handler(exc):
        errors.append(exc)

    q = queue.Queue()

    def rxfn(timeout):
        try:
            return q.get(timeout=timeout)
        except queue.Empty:
            return None

    # ECU-side layer: receives tester requests on 7E0.
    addr = Address(AddressingMode.Normal_11bits, txid=0x7E8, rxid=0x7E0)
    layer = TransportLayer(rxfn, lambda msg: None, addr,
                           error_handler=err_handler)
    layer.start()
    try:
        from isotp import CanMessage
        q.put(CanMessage(arbitration_id=0x7E0,
                         data=bytes.fromhex("100A22F190000000")))
        time.sleep(0.2)
        q.put(CanMessage(arbitration_id=0x7E0,
                         data=bytes.fromhex("2200000000")))  # SN=2, want 1
        time.sleep(0.5)
        assert any("WrongSequenceNumber" in type(e).__name__ for e in errors), \
            "expected WrongSequenceNumberError, got %r" % errors
    finally:
        layer.stop()


def test_oracle_uds_codec():
    """udsoncan codec: 22 F1 90 encodes; VIN / NRC / 0x50+P2 parse.

    P2* scaling pinned: P2 is 1 ms units, P2* is 10 ms units per
    ISO 14229-1. Our sim's fixture (50 03 00 32 01 F4) decodes to
    P2 = 50 ms, P2* = 5000 ms. (B2 caught the B1 fixture 0x1388, which
    decoded to 50 s.)
    """
    from udsoncan.services import DiagnosticSessionControl

    req = Request(service=ReadDataByIdentifier, data=b"\xf1\x90")
    assert req.get_payload().hex() == "22f190"

    resp = Response.from_payload(VIN_PAYLOAD)
    assert resp.valid and resp.positive
    assert resp.data.hex() == "f190" + VIN_PAYLOAD[3:].hex()

    nrc = Response.from_payload(bytes.fromhex("7f2735"))
    assert nrc.valid and not nrc.positive and nrc.code == 0x35

    p2 = Response.from_payload(bytes.fromhex("5003003201F4"))
    assert p2.valid and p2.data.hex() == "03003201f4"
    parsed = DiagnosticSessionControl.interpret_response(p2)
    assert parsed.service_data.p2_server_max == 0.05, parsed.service_data
    assert parsed.service_data.p2_star_server_max == 5.0, parsed.service_data
