"""Arm-confirm for UDS 0x14 (ClearDiagnosticInformation) — Item 1 of the
deferred-hardening edit lists (decisions D1/D2 already made by Marcus).

Console path: 0x14 joins 0x11/0x2E in sendRaw()'s arm-confirm branch, so
the first invocation arms (warning, no bus traffic) and only the
identical repeat within 10 s executes. The bare-`14` form is expanded to
`14 FF FF FF` before the gates, so bare and explicit spellings arm and
match identically. ELM OBD service 04 is OUT of scope (D1) and the web
second factor is the SuperB checkbox mirror only (D2) — neither is
exercised here; the web checkbox change is verified by inspection, not
by these console tests.

Harness: reuses the shared fixtures from test_vehicle_uds (boots sim_m2
+ broker + vehicle ECU, switches to UDS mode). Tests share one module
console, so each test grants explicitly (cap grant is upward-only) and
uses arm state only within itself.

T1 execution proof: the sim vehicle ECU answers 0x14 with positive
`54` (case added to src/sim_shim/vehicle_ecu.cpp handleUds() with the
Item 1 change — ack only: the sim ECU holds no DTC list, so the
response pins arm/execute, not actual DTC clearing).
"""
import pytest

from sim.tests.test_vehicle_uds import sims, uds_console  # noqa: F401  (fixtures)


def _send(m2, con, line: bytes, needle: bytes, timeout=15) -> bytes:
    """Send one console line, wait for `needle`, drain the settle tail."""
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    out = con.expect(needle, timeout=timeout)
    out += con.drain(1.0)
    return out


def _grant(m2, con) -> None:
    """Escalate to ALLOW_DIAGNOSTIC_WRITE (idempotent, upward-only)."""
    _send(m2, con, b"cap grant 2", b"ALLOW_DIAGNOSTIC_WRITE")


def _arm(m2, con, line: bytes) -> bytes:
    """First invocation: must warn and put nothing on the bus."""
    out = _send(m2, con, line, b"WARNING")
    assert b"ClearDiagnosticInformation erases stored DTCs." in out, \
        "0x14 arm warning missing: %r" % out[-300:]
    assert b"Repeat the IDENTICAL command within 10 s" in out, \
        "arm repeat prompt missing: %r" % out[-300:]
    assert b"TX 7E0" not in out, "armed command transmitted: %r" % out[-300:]
    assert b"RX 7E8" not in out, "armed command got a response: %r" % out[-300:]
    return out


def _exec_14(m2, con, line: bytes, tx_bytes: bytes) -> bytes:
    """Identical repeat: must transmit; sim ECU answers positive 54."""
    out = _send(m2, con, line, b"RX 7E8")
    assert b"TX 7E0" in out and tx_bytes in out, \
        "0x14 did not transmit %r: %r" % (tx_bytes, out[-300:])
    assert b"54" in out and b"-> positive" in out, \
        "0x14 positive response missing: %r" % out[-300:]
    return out


def test_t1_14ffffff_arms_then_executes(uds_console):
    """T1: `14FFFFFF` (cap granted) warns with no frame on the first
    invocation, then the identical repeat within 10 s executes."""
    m2, con = uds_console
    _grant(m2, con)
    _arm(m2, con, b"uds 14 FF FF FF")
    _exec_14(m2, con, b"uds 14 FF FF FF", b"14 FF FF FF")


def test_t2_bare_and_explicit_14_are_identical(uds_console):
    """T2: bare `14` then `14FFFFFF` (and vice versa) within the window
    executes — the pre-gate expansion makes them the identical command."""
    m2, con = uds_console
    _grant(m2, con)
    _arm(m2, con, b"uds 14")
    _exec_14(m2, con, b"uds 14 FF FF FF", b"14 FF FF FF")
    # And the other direction: explicit arms, bare executes.
    _arm(m2, con, b"uds 14 FF FF FF")
    _exec_14(m2, con, b"uds 14", b"14 FF FF FF")


def test_t3_different_group_rearms_not_executes(uds_console):
    """T3: `14` then a different group within the window does NOT
    execute — it re-arms for the new command, which then executes on
    its own identical repeat. The different group is well-formed:
    a genuine 0x14 carries a 3-byte group (4 bytes total, same as the
    bare-`14` expansion `14 FF FF FF`), so `14 00 07 00`, not the
    short `14 00 07` (which a real ECU rightly answers NRC 0x13)."""
    m2, con = uds_console
    _grant(m2, con)
    _arm(m2, con, b"uds 14")
    # Different group: must warn again (re-arm), still no transmission.
    _arm(m2, con, b"uds 14 00 07 00")
    _exec_14(m2, con, b"uds 14 00 07 00", b"14 00 07 00")


def test_t4_11_and_2e_unchanged_and_no_cross_service_arm(uds_console):
    """T4 (regression): 0x11/0x2E arm-confirm behaviour is unchanged,
    and a pending 0x11 arm does not satisfy a 0x14 repeat (the service
    byte must match)."""
    m2, con = uds_console
    _grant(m2, con)
    # 0x11 still arms, then executes on repeat (sim ECU: NRC 0x22).
    out = _send(m2, con, b"uds 11 01", b"WARNING")
    assert b"TX 7E0" not in out, "0x11 first invocation transmitted: %r" % out[-300:]
    out = _send(m2, con, b"uds 11 01", b"RX 7E8")
    assert b"TX 7E0" in out and b"11 01" in out, \
        "0x11 repeat did not transmit: %r" % out[-300:]
    assert b"7F 11 22" in out, "0x11 repeat response missing: %r" % out[-300:]
    # 0x2E still arms, then executes on repeat (sim ECU: NRC 0x11).
    out = _send(m2, con, b"uds 2E F1 90", b"WARNING")
    assert b"TX 7E0" not in out, "0x2E first invocation transmitted: %r" % out[-300:]
    out = _send(m2, con, b"uds 2E F1 90", b"RX 7E8")
    assert b"TX 7E0" in out and b"2E F1 90" in out, \
        "0x2E repeat did not transmit: %r" % out[-300:]
    # Cross-service: arm 0x11, then 0x14 must NOT execute — it re-arms.
    _send(m2, con, b"uds 11 01", b"WARNING")
    _arm(m2, con, b"uds 14 FF FF FF")
    # ...and the 0x14 repeat now executes, proving the 0x11 arm did not
    # satisfy it (otherwise the previous 0x14 would already have gone).
    _exec_14(m2, con, b"uds 14 FF FF FF", b"14 FF FF FF")


def test_t5_no_grant_refuses_before_any_arm_prompt(uds_console):
    """T5: with no cap grant, refusal happens BEFORE any arm prompt —
    the cap-gate precedes confirmGate in sendRaw(). The grant is reset
    by cycling out of and back into UDS mode (grant resets on mode
    entry), so this test is independent of file order."""
    m2, con = uds_console
    _send(m2, con, b"mode elm327", b"Switched to mode: elm327")
    _send(m2, con, b"mode uds", b"UDS mode")
    out = _send(m2, con, b"uds 14 FF FF FF", b"REFUSED")
    assert b"ALLOW_DIAGNOSTIC_WRITE" in out, \
        "refusal does not name the required grant: %r" % out[-300:]
    assert b"WARNING" not in out, \
        "arm prompt shown before cap refusal: %r" % out[-300:]
    assert b"TX 7E0" not in out, \
        "refused command transmitted: %r" % out[-300:]
