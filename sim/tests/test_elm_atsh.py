#!/usr/bin/env python3
"""ATSH J1850/K-line headers on the /elm page (vA7.0) contract tests.

Exercises the full SuperB -> mm CMD_ELM_CFG -> M2 path in sim:
  - GET /elm shows the power-on defaults (686AF1 / 686AF1).
  - POST /elm_set with new headers applies them (page says applied,
    GET shows the new values — i.e. the 30-byte get / 29-byte set
    blob round-trips through the real control channel).
  - POST with a malformed header is rejected ("Bad value") and
    nothing changes (GET still shows the previous values).

Does NOT cover hardware-only semantics, verified by code inspection:
  - K-line header reset to the per-protocol default on successful
    K-line busActivate (9141 -> 686AF1, KWP -> C133F1) — needs a
    K-line bus activation (an OBD command on a K-line protocol),
    not exercised here; the /elm page warns about it.
  - J1850 header persistence across activations — same (ATZ reset
    IS covered by the oracle test below).

The cross-path oracle (console ATSH via BT -> web GET) pins the
mapping: a header set through the AT-command path must appear in
the matching web field, so a consistent J1850<->K-line swap in the
blob code cannot cancel out undetected.

Boots broker + sim_m2 + sim_superb. Requires: pio run -e sim_m2 -e sim_superb.
Stdlib only (urllib).
"""
import os
import re
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

import pytest

BT_PORT = 14024

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
M2_BIN = os.path.join(PROJ, ".pio/build/sim_m2/program")
SB_BIN = os.path.join(PROJ, ".pio/build/sim_superb/program")
BROKER = os.path.join(PROJ, "sim", "broker.py")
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


def web_get(path, timeout=10):
    with urllib.request.urlopen(WEB + path, timeout=timeout) as r:
        assert r.status == 200, "GET %s -> %s" % (path, r.status)
        return r.read().decode()


def web_post(path, fields, timeout=15):
    data = urllib.parse.urlencode(fields).encode()
    req = urllib.request.Request(WEB + path, data=data, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        assert r.status == 200, "POST %s -> %s" % (path, r.status)
        return r.read().decode()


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
        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        # Boot default mode is elm327; make it explicit via the web.
        web_post("/mode_set", {"mode": "1", "confirm": "1"})
        yield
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


def _headers_from_elm_page():
    html = web_get("/elm")
    m1850 = re.search(r"name='hdr1850'[^>]*value='([0-9A-Fa-f]+)'", html)
    mKline = re.search(r"name='hdrkline'[^>]*value='([0-9A-Fa-f]+)'", html)
    assert m1850 and mKline, "/elm missing header fields: %r" % html[-500:]
    return m1850.group(1).upper(), mKline.group(1).upper()


def _bt_session(cmd: bytes, timeout=12):
    """Send one ELM command over the BT shim; return response bytes."""
    s = socket.create_connection(("127.0.0.1", BT_PORT), timeout=10)
    try:
        s.settimeout(0.5)
        s.sendall(cmd)
        deadline = time.time() + timeout
        buf = b""
        while time.time() < deadline:
            try:
                chunk = s.recv(1024)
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


def _full_form(hdr1850, hdrkline):
    # Complete form as the browser sends it (all fields present).
    # Checkboxes absent = off; echo on to keep flags realistic.
    return {
        "proto": "0", "echo": "1", "st": "32", "adapt": "1",
        "txid": "00000000", "rxfilt": "00000000", "rxmask": "00000000",
        "hdr1850": hdr1850, "hdrkline": hdrkline,
        "isoaddr": "33", "isobaud": "10400",
    }


def test_defaults_are_686af1(sims):
    """Power-on defaults: both headers 686AF1."""
    h1850, hKline = _headers_from_elm_page()
    assert h1850 == "686AF1", "J1850 default: %s" % h1850
    assert hKline == "686AF1", "K-line default: %s" % hKline


def test_set_headers_roundtrip(sims):
    """POST new headers -> applied -> GET shows them (blob round-trip)."""
    out = web_post("/elm_set", _full_form("112233", "AABBCC"))
    assert "ELM settings applied" in out, "set should apply: %r" % out[-400:]
    h1850, hKline = _headers_from_elm_page()
    assert h1850 == "112233", "J1850 after set: %s" % h1850
    assert hKline == "AABBCC", "K-line after set: %s" % hKline


def test_malformed_header_rejected_and_nothing_changes(sims):
    """Malformed header -> 'Bad value', previous values untouched."""
    # Establish known-good values first (test order is file order).
    web_post("/elm_set", _full_form("112233", "AABBCC"))

    def _assert_bad(form, why):
        out = web_post("/elm_set", form)
        assert "Bad value" in out, "%s should be rejected: %r" % (why, out[-400:])
        h1850, hKline = _headers_from_elm_page()
        assert h1850 == "112233", "J1850 changed on %s: %s" % (why, h1850)
        assert hKline == "AABBCC", "K-line changed on %s: %s" % (why, hKline)

    _assert_bad(_full_form("ZZZZZZ", "AABBCC"), "non-hex J1850")
    _assert_bad(_full_form("1122", "AABBCC"), "short J1850")
    _assert_bad(_full_form("112233", "ZZZZZZ"), "non-hex K-line")
    _assert_bad(_full_form("112233", "AABB"), "short K-line")
    _assert_bad(_full_form("0x112233", "AABBCC"), "0x-prefixed J1850")
    _assert_bad(_full_form("112233", "AA BBCC"), "embedded-space K-line")
    # Missing field -> Bad value, nothing changed.
    form = _full_form("112233", "AABBCC")
    del form["hdrkline"]
    _assert_bad(form, "missing K-line field")
    form = _full_form("112233", "AABBCC")
    del form["hdr1850"]
    _assert_bad(form, "missing J1850 field")
    # Surrounding whitespace is trimmed (same as the other hex fields).
    out = web_post("/elm_set", _full_form(" 112233 ", "AABBCC"))
    assert "ELM settings applied" in out, "trimmed input should apply: %r" % out[-400:]
    # Lowercase hex is accepted and displayed uppercase.
    out = web_post("/elm_set", _full_form("aabbcc", "ddeeff"))
    assert "ELM settings applied" in out, "lowercase should apply: %r" % out[-400:]
    h1850, hKline = _headers_from_elm_page()
    assert h1850 == "AABBCC", "lowercase J1850 not normalized: %s" % h1850
    assert hKline == "DDEEFF", "lowercase K-line not normalized: %s" % hKline


def test_cross_path_oracle_console_atsh_to_web(sims):
    """ATSH via the BT/AT path must land in the matching web field.

    This pins the mapping itself: a J1850<->K-line swap in BOTH
    cfgGet and cfgSet would cancel out in a blob-only round-trip,
    but it cannot survive this cross-path check, because ATSH
    routes by protocol (mode_elm.cpp ATSH handler) while the web
    reads the blob fields.
    """
    # ATZ resets both headers + protocol to power-on defaults.
    buf = _bt_session(b"ATZ\r")
    assert b"ELM327" in buf, "ATZ should identify: %r" % buf[-200:]
    h1850, hKline = _headers_from_elm_page()
    assert (h1850, hKline) == ("686AF1", "686AF1"), \
        "ATZ should reset both headers, got %s/%s" % (h1850, hKline)
    # J1850 protocol selected -> ATSH writes hdr1850 only.
    buf = _bt_session(b"ATSP2\r")
    assert b"OK" in buf, "ATSP2 failed: %r" % buf[-200:]
    buf = _bt_session(b"ATSH 445566\r")
    assert b"OK" in buf, "ATSH J1850 failed: %r" % buf[-200:]
    h1850, hKline = _headers_from_elm_page()
    assert h1850 == "445566", "ATSH under J1850 must land in J1850 field: %s" % h1850
    assert hKline == "686AF1", "ATSH under J1850 must not touch K-line: %s" % hKline
    # K-line protocol selected -> ATSH writes hdrKline only.
    # (ATSH itself does not activate the bus, so the header survives.)
    buf = _bt_session(b"ATSP3\r")
    assert b"OK" in buf, "ATSP3 failed: %r" % buf[-200:]
    buf = _bt_session(b"ATSH 778899\r")
    assert b"OK" in buf, "ATSH K-line failed: %r" % buf[-200:]
    h1850, hKline = _headers_from_elm_page()
    assert h1850 == "445566", "ATSH under K-line must not touch J1850: %s" % h1850
    assert hKline == "778899", "ATSH under K-line must land in K-line field: %s" % hKline
    # Restore web defaults (proto auto + 686AF1/686AF1) for a clean end state.
    out = web_post("/elm_set", _full_form("686AF1", "686AF1"))
    assert "ELM settings applied" in out, "restore should apply: %r" % out[-400:]
