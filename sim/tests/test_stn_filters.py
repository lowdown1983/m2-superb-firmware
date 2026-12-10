#!/usr/bin/env python3
"""vA22.0: STN filtering family — contract tests.

Implements the filtering edit list (~/workspace/your_files/
stn-filtering-edit-list.md, E1-E10) against the sim vehicle:

- E2 parser: odd-length padding, same-length-after-padding, hex-only,
  >5 bytes, missing comma -> '?', nothing stored on failure.
- E3 dispatch: all 8 spellings -> OK in STN mode, '?' in ELM mode;
  exact-first dispatch (STFACO / STFAX -> '?').
- E4 match: exact ID, don't-care mask bits, and data-byte reach.
- E5 OBD: block hides 0100 (NO DATA); a pass filter alone does NOT
  change 0100 (ISO-TP pass bypass). The odd-length block filter in T4
  also proves E2 padding (7E8 stored as 07 E8, not as 1 or 3 bytes).
- E6 monitor: pass-then-block, and FC classification (an FC match
  bypasses the pass list, it does not hide the frame).
- E7 STMA: suspends ST filters + ATCRA for the session, restores on
  both count-exit and user-break (tables are never mutated, so
  restore is automatic — these tests prove the observable effect).
- E8 auto: STFA installs defaults that do not block 0100; a custom
  filter survives ATSH (auto off); STFA restores the defaults.
- E9 reset: ATZ clears a blocking filter.
- D7 capacity: 8 per type, duplicate = OK without a slot,
  9th distinct = OUT OF MEMORY (not '?').

Monitor tests use the sim vehicle's deterministic broadcasts
(vehicle_ecu.cpp: 0x0C9 / 0x3E9 / 0x1A1 / 0x1F5, one tick = all four
in that order) with headers on (ATH1), so each frame line starts
with its 2-byte ID. Every monitor test ticks immediately before
the monitor command and drains the bus with an OBD request after
it, so a counted monitor that leaves queued frames behind cannot
contaminate the next test's first frame.

Non-CAN application (J1850/K-line, D9) is NOT sim-tested: the sim
harness has no J1850/K-line traffic to filter. It is pinned by
code review and remains field-test-only.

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
        out = ctx["bt"].exchange(b"0100\r", timeout=25)
        assert b"41 00" in out, "protocol lock failed: %r" % out[-300:]
        # Mode switches invalidate the old BT session (other STN tests
        # reconnect after _mode for the same reason): close it, open a
        # fresh one, prime the bridge with ATI, then check STI.
        _console(ctx, b"mode stn", settle=1.0)
        ctx["bt"].close()
        ctx["bt"] = BtSession()
        out = ctx["bt"].exchange(b"ATI\r", timeout=15)
        assert b"ELM327" in out, "bridge prime after mode stn failed: %r" % out[-200:]
        out = ctx["bt"].exchange(b"STI\r")
        assert b"STN" in out, "STN dialect not live: %r" % out[-200:]
        out = ctx["bt"].exchange(b"0100\r", timeout=25)
        assert b"41 00" in out, "STN-mode protocol lock failed: %r" % out[-300:]
        out = ctx["bt"].exchange(b"ATH1\r")
        assert b"OK" in out, "ATH1 refused: %r" % out[-200:]
        yield ctx
        try:
            _console(ctx, b"vehicle broadcast off", settle=0.3)
            _console(ctx, b"mode elm327", settle=0.8)
        finally:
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


def _st(sims, cmd: bytes, timeout=15) -> bytes:
    return sims["bt"].exchange(cmd, timeout=timeout)


def _ok(sims, cmd: bytes):
    out = _st(sims, cmd)
    assert b"OK" in out, "%r did not reply OK: %r" % (cmd, out[-200:])
    return out


def _q(sims, cmd: bytes):
    out = _st(sims, cmd)
    assert b"?" in out, "%r did not reply '?': %r" % (cmd, out[-200:])
    assert b"OK" not in out, "%r replied OK, expected '?': %r" % (cmd, out[-200:])
    return out


def _drain_obd(sims):
    """Drain queued broadcast frames via an OBD request (requestMulti
    drains the bus before TX). Valid in monitor tests: their filters
    are on broadcast IDs, never on the 0x7E8 OBD response, and the
    pass list is ignored for ISO-TP, so 0100 always answers here."""
    out = _st(sims, b"0100\r", timeout=25)
    assert b"41 00" in out, "drain OBD failed: %r" % out[-300:]


def _mon(sims, cmd: bytes) -> bytes:
    """Tick broadcasts, run a counted monitor command, drain the bus.
    The monitor auto-exits on its count; the drain removes any frames
    the count left queued, so the next test starts from an empty bus."""
    _console(sims, b"vehicle broadcast on", needle=b"OK broadcast on")
    _console(sims, b"vehicle broadcast tick", needle=b"OK tick")
    out = _st(sims, cmd, timeout=15)
    _console(sims, b"vehicle broadcast off", needle=b"OK broadcast off")
    _drain_obd(sims)
    return out


# Broadcast frame IDs as they appear with ATH1 (2 ID bytes + data).
# 0x0C9 is [0x00, 0xC9] big-endian — NOT "0C C9" (review M1).
ID_0C9 = b"00 C9"
ID_3E9 = b"03 E9"
ID_1A1 = b"01 A1"
ID_1F5 = b"01 F5"


def test_t1_parser_failures_store_nothing(sims):
    _ok(sims, b"STFAC\r")
    _q(sims, b"STFPA 7E8\r")            # missing comma
    _q(sims, b"STFPA ZZ,7FF\r")         # non-hex
    _q(sims, b"STFPA 112233445566,7FF\r")  # 6 bytes
    _q(sims, b"STFPA 7E8,7F\r")         # 2 bytes vs 1 byte after padding
    _q(sims, b"STFPA\r")                # no argument at all
    # A stored block filter on 7E8 would hide 0100 even though the
    # monitor check below only detects a stored pass filter (review m4).
    out = _st(sims, b"0100\r", timeout=25)
    assert b"41 00" in out, \
        "parser failure stored a block filter: %r" % out[-300:]
    # If any failure had stored a pass filter, STM1 would not show the
    # first queued broadcast (pass-all shows it). A stored bogus pass
    # filter would make this monitor hang on its count instead.
    out = _mon(sims, b"STM1\r")
    assert ID_0C9 in out, \
        "parser failure stored a filter (pass-all broken): %r" % out[-300:]
    print("PASS: T1 parser failures reply '?' and store nothing")


def test_t2_dispatch_all_eight(sims):
    _ok(sims, b"STFA\r")
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFBA 7E8,7FF\r")
    _ok(sims, b"STFBC\r")
    _ok(sims, b"STFPA 7E8,7FF\r")
    _ok(sims, b"STFPC\r")
    _ok(sims, b"STFFCA 7E8,7FF\r")
    _ok(sims, b"STFFCC\r")
    _q(sims, b"STFACO\r")   # exact-first dispatch: not STFAC
    _q(sims, b"STFAX\r")    # exact-first dispatch: not STFA
    # Spaces are stripped by handleLine(), so a space after the comma
    # must still parse (this is how FORScan-style init strings arrive).
    _ok(sims, b"STFPA 7E8, 7FF\r")
    _ok(sims, b"STFPC\r")
    _ok(sims, b"STFAC\r")
    print("PASS: T2 all 8 spellings OK in STN mode, exact dispatch holds")


def test_t3_match_exact_dontcare_data(sims):
    # Don't-care mask: 0C8/7F8 matches 0C8-0CF, so it matches 0C9.
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFPA 0C8,7F8\r")
    out = _mon(sims, b"STM1\r")
    assert ID_0C9 in out, "don't-care mask did not match 0C9: %r" % out[-300:]
    # Data-byte reach: a 5-byte block (ID + first 3 data bytes) that
    # matches 0C9 exactly must block it; the same block with the last
    # data byte wrong must not block it.
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFBA 00C9C00BB8,FFFFFFFFFF\r")
    out = _mon(sims, b"STM3\r")
    assert ID_0C9 not in out, "5-byte block did not block 0C9: %r" % out[-300:]
    assert ID_1F5 in out, "block skipped past the 3rd shown frame: %r" % out[-300:]
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFBA 00C9C00B01,FFFFFFFFFF\r")
    out = _mon(sims, b"STM1\r")
    assert ID_0C9 in out, \
        "data-byte mismatch wrongly matched the block: %r" % out[-300:]
    _ok(sims, b"STFAC\r")
    print("PASS: T3 exact / don't-care / data-byte matching holds")


def test_t4_obd_block_and_pass_bypass(sims):
    # Odd-length block filter: 7E8 must parse as 07 E8 (2 bytes). If
    # padding were wrong, the block would miss the 0x7E8 response and
    # 0100 would still answer — so NO DATA here also proves E2 padding.
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFBA 7E8,7FF\r")
    out = _st(sims, b"0100\r", timeout=25)
    assert b"NO DATA" in out and b"41 00" not in out, \
        "block filter did not hide 0100: %r" % out[-300:]
    _ok(sims, b"STFBC\r")
    out = _st(sims, b"0100\r", timeout=25)
    assert b"41 00" in out, "STFBC did not restore 0100: %r" % out[-300:]
    # Pass list alone must NOT change ISO-TP output (pass bypass).
    _ok(sims, b"STFPA 7E9,7FF\r")
    out = _st(sims, b"0100\r", timeout=25)
    assert b"41 00" in out, \
        "pass filter wrongly narrowed ISO-TP output: %r" % out[-300:]
    _ok(sims, b"STFPC\r")
    print("PASS: T4 OBD block -> NO DATA, pass alone -> unchanged")


def test_t5_monitor_pass_block_fc(sims):
    # Pass: only 3E9 shows (0C9 skipped, STM1 exits on 3E9).
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFPA 3E9,7FF\r")
    out = _mon(sims, b"STM1\r")
    assert ID_3E9 in out and ID_0C9 not in out, \
        "pass filter did not narrow monitor: %r" % out[-300:]
    # Block: 0C9 skipped, STM3 exits on 1F5 (the 3rd shown frame).
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFBA 0C9,7FF\r")
    out = _mon(sims, b"STM3\r")
    assert ID_0C9 not in out and ID_1F5 in out, \
        "block filter did not skip 0C9: %r" % out[-300:]
    # FC classification: 0C9 is FC-matched, so it bypasses the 3E9-only
    # pass list and still shows; 1A1/1F5 stay hidden by the pass list.
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFPA 3E9,7FF\r")
    _ok(sims, b"STFFCA 0C9,7FF\r")
    out = _mon(sims, b"STM2\r")
    assert ID_0C9 in out and ID_3E9 in out and ID_1A1 not in out, \
        "FC classification did not bypass the pass list: %r" % out[-300:]
    _ok(sims, b"STFAC\r")
    print("PASS: T5 monitor pass / block / FC classification holds")


def test_t6_stma_restore_count_and_break(sims):
    # Count exit: STMA4 shows all four despite the 3E9-only pass
    # filter; the next STM1 shows only 3E9, so the filter survived.
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFPA 3E9,7FF\r")
    out = _mon(sims, b"STMA4\r")
    for ident in (ID_0C9, ID_3E9, ID_1A1, ID_1F5):
        assert ident in out, "STMA4 hid %r: %r" % (ident, out[-300:])
    out = _mon(sims, b"STM1\r")
    assert ID_3E9 in out and ID_0C9 not in out, \
        "pass filter lost after STMA count exit: %r" % out[-300:]
    # User-break exit: STMA with no count, broken by a single byte,
    # must restore the same way.
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFPA 3E9,7FF\r")
    sims["bt"].send(b"STMA\r")
    sims["bt"]._pump(0.8)
    sims["bt"].send(b"X")
    out = sims["bt"].read_reply(timeout=10)
    assert b"STOPPED" in out, "STMA break did not STOPPED: %r" % out[-300:]
    out = _mon(sims, b"STM1\r")
    assert ID_3E9 in out and ID_0C9 not in out, \
        "pass filter lost after STMA user break: %r" % out[-300:]
    _ok(sims, b"STFAC\r")
    print("PASS: T6 STMA suspends + restores on count and break exits")


def test_t6b_atma_in_stn_mode_is_pass_all(sims):
    """Review m1: ATMA in STN mode is pass-all like STMA (in ELM mode
    ATMA is unchanged, tables empty). With a 3E9-only pass filter set,
    ATMA must still show the 0C9 broadcast; STM would hide it."""
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFPA 3E9,7FF\r")
    _console(sims, b"vehicle broadcast on", needle=b"OK broadcast on")
    _console(sims, b"vehicle broadcast tick", needle=b"OK tick")
    sims["bt"].send(b"ATMA\r")
    sims["bt"]._pump(1.2)
    buf = sims["bt"].buf
    sims["bt"].buf = b""
    assert ID_0C9 in buf and ID_3E9 in buf, \
        "ATMA in STN mode did not show all broadcasts: %r" % buf[-300:]
    sims["bt"].send(b"X")
    out = sims["bt"].read_reply(timeout=10)
    assert b"STOPPED" in out, "ATMA break did not STOPPED: %r" % out[-300:]
    _console(sims, b"vehicle broadcast off", needle=b"OK broadcast off")
    _drain_obd(sims)
    _ok(sims, b"STFAC\r")
    print("PASS: T6b ATMA in STN mode is pass-all")


def test_t7_auto_mode(sims):
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFA\r")
    out = _st(sims, b"0100\r", timeout=25)
    assert b"41 00" in out, "STFA defaults blocked 0100: %r" % out[-300:]
    # Custom filter, then ATSH: auto is off, so the custom pass
    # filter must survive the header change (STM1 shows 3E9, not
    # the first queued frame 0C9 that a recompute would produce).
    _ok(sims, b"STFPA 3E9,7FF\r")
    _ok(sims, b"ATSH 7E0\r")
    out = _mon(sims, b"STM1\r")
    assert ID_3E9 in out and ID_0C9 not in out, \
        "custom filter lost across ATSH (auto recomputed): %r" % out[-300:]
    # STFA again restores the auto defaults (pass empty -> first
    # queued frame shows).
    _ok(sims, b"STFA\r")
    out = _mon(sims, b"STM1\r")
    assert ID_0C9 in out, "STFA did not restore auto defaults: %r" % out[-300:]
    _ok(sims, b"STFAC\r")
    _ok(sims, b"ATSH 7DF\r")  # restore functional TX header for later tests
    print("PASS: T7 auto defaults, custom survives ATSH, STFA restores")


def test_t8_capacity_and_duplicate(sims):
    _ok(sims, b"STFPC\r")
    for i in range(8):
        _ok(sims, ("STFPA 10%d,7FF\r" % i).encode())
    out = _st(sims, b"STFPA 108,7FF\r")
    assert b"OUT OF MEMORY" in out, \
        "9th pass filter did not reply OUT OF MEMORY: %r" % out[-200:]
    # Duplicate of an existing entry: OK, and it must not consume a
    # slot — the next distinct entry is still OUT OF MEMORY.
    _ok(sims, b"STFPA 100,7FF\r")
    out = _st(sims, b"STFPA 109,7FF\r")
    assert b"OUT OF MEMORY" in out, \
        "duplicate consumed a slot: %r" % out[-200:]
    _ok(sims, b"STFPC\r")
    print("PASS: T8 cap 8, duplicate free, over-cap OUT OF MEMORY")


def test_t9_reset_clears_block(sims):
    _ok(sims, b"STFAC\r")
    _ok(sims, b"STFBA 7E8,7FF\r")
    out = _st(sims, b"0100\r", timeout=25)
    assert b"NO DATA" in out, "block not in effect before ATZ: %r" % out[-300:]
    out = _st(sims, b"ATZ\r")
    assert b"ELM327" in out, "ATZ did not identify: %r" % out[-200:]
    out = _st(sims, b"0100\r", timeout=25)
    assert b"41 00" in out, "ATZ did not clear the block filter: %r" % out[-300:]
    print("PASS: T9 ATZ clears ST filter tables")


def test_t10_elm_mode_st_spellings_question(sims):
    _console(sims, b"mode elm327", settle=1.0)
    sims["bt"].close()
    sims["bt"] = BtSession()
    out = sims["bt"].exchange(b"ATI\r", timeout=15)
    assert b"ELM327" in out, "bridge prime after mode elm327 failed: %r" % out[-200:]
    _q(sims, b"STFA\r")
    _q(sims, b"STFPA 7E8,7FF\r")
    _q(sims, b"STFBA 7E8,7FF\r")
    # Switch back to STN (review m5) so any test added after this one
    # does not silently run in the wrong mode; teardown switches to
    # ELM again, which tolerates already being there.
    _console(sims, b"mode stn", settle=1.0)
    sims["bt"].close()
    sims["bt"] = BtSession()
    out = sims["bt"].exchange(b"ATI\r", timeout=15)
    assert b"ELM327" in out, "bridge prime after mode stn failed: %r" % out[-200:]
    out = sims["bt"].exchange(b"STI\r")
    assert b"STN" in out, "STN dialect not live after switch-back: %r" % out[-200:]
    print("PASS: T10 ST spellings still '?' in ELM mode")
