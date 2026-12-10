"""SD logging Phase 2 (vA5.0) contract tests — sim-side only.

The sim has no SD hardware, so these tests pin the API contract, not
the FatFs writes (those are field-verified by Marcus):
  - `sdlog status` prints the same line labels as the hardware build.
  - dbg:: lines mirror into the sdlog queue even with USB debug off
    (exercised via `log start`, which emits one dbg:: line).
  - `sdlog stop` gates event queueing; `sdlog start` re-enables it
    even when it returns false (no card in sim).
  - `sdlog mount` / `sdlog test` fail gracefully with no card.
  - mode switches queue MODE events.

Boots broker + sim_m2 only (no SuperB — sdlog is M2-side).
Requires: pio run -e sim_m2
"""
import os
import re
import subprocess
import sys
import time

import pytest

from sim.tests.test_vehicle_uds import PipeReader, wait_port, M2_BIN, BROKER
from sim.tests.test_vehicle_uds import PROJ


@pytest.fixture(scope="module")
def m2console():
    assert os.path.isfile(M2_BIN), "missing binary %s — run pio build first" % M2_BIN
    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        assert wait_port(14001), "broker :14001 never came up"
        assert wait_port(14002), "broker :14002 never came up"
        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        con = PipeReader(m2.stdout)
        con.expect(b"M2-MULTIMODE", timeout=20)
        con.drain(0.2)
        yield m2, con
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


def _console(m2, con, line: bytes, settle=0.5) -> bytes:
    m2.stdin.write(line if line.endswith(b"\n") else line + b"\n")
    m2.stdin.flush()
    return con.drain(settle)


def _pending(m2, con) -> int:
    out = _console(m2, con, b"sdlog status")
    assert b"SD card: absent" in out, "status missing card line: %r" % out[-300:]
    assert b"SD log file: none" in out, "status missing file line: %r" % out[-300:]
    m = re.search(rb"SD events pending: (\d+)", out)
    assert m, "status missing pending line: %r" % out[-300:]
    return int(m.group(1))


def test_status_shape_and_boot_event(m2console):
    """status labels present; boot event queued (capturing on by default)."""
    m2, con = m2console
    out = _console(m2, con, b"sdlog status")
    assert b"SD logging: on" in out, "capturing should default on: %r" % out[-300:]
    assert b"SD events: queued=" in out, "status missing events line: %r" % out[-300:]
    assert _pending(m2, con) >= 1, "boot event not queued"


def test_dbg_mirror_queues_event(m2console):
    """`log start` emits one dbg:: line -> sdlog pending grows."""
    m2, con = m2console
    before = _pending(m2, con)
    _console(m2, con, b"log start")
    after = _pending(m2, con)
    assert after >= before + 1, (
        "dbg mirror broken: pending %d -> %d" % (before, after))
    _console(m2, con, b"log stop")


def test_stop_gates_queueing_and_start_reenables(m2console):
    """stop: events not queued. start (fails, no card): capturing on again."""
    m2, con = m2console
    _console(m2, con, b"sdlog stop")
    out = _console(m2, con, b"sdlog status")
    assert b"SD logging: off" in out, "stop did not disable: %r" % out[-300:]
    before = _pending(m2, con)
    _console(m2, con, b"log start")  # dbg line; must NOT queue while stopped
    assert _pending(m2, con) == before, "event queued while stopped"
    _console(m2, con, b"log stop")
    out = _console(m2, con, b"sdlog start")
    assert b"ERR no log file open" in out, "start should fail w/o card: %r" % out[-300:]
    out = _console(m2, con, b"sdlog status")
    assert b"SD logging: on" in out, "start must re-enable capturing: %r" % out[-300:]
    _console(m2, con, b"log start")
    assert _pending(m2, con) >= before + 1, "queueing not re-enabled by start"
    _console(m2, con, b"log stop")


def test_no_card_ops_fail_gracefully(m2console):
    """mount/test fail with errors, no crash, console still responsive."""
    m2, con = m2console
    out = _console(m2, con, b"sdlog mount")
    assert b"ERR mount failed" in out, "mount should fail w/o card: %r" % out[-300:]
    out = _console(m2, con, b"sdlog test")
    assert b"ERR smoke test failed" in out, "test should fail w/o card: %r" % out[-300:]
    out = _console(m2, con, b"sdlog status")
    assert b"SD card: absent" in out, "console unresponsive after failures"


def test_mode_switch_queues_event(m2console):
    """mode switch -> MODE event queued (checked via pending growth)."""
    m2, con = m2console
    before = _pending(m2, con)
    out = _console(m2, con, b"mode m2ret")
    assert b"Switched to mode" in out, "mode switch failed: %r" % out[-300:]
    assert _pending(m2, con) >= before + 1, "MODE event not queued"
    out = _console(m2, con, b"mode elm327")
    assert b"Switched to mode" in out, "mode switch back failed: %r" % out[-300:]
    time.sleep(0.1)
