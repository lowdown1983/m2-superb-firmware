"""SD ignore-CD setting (vA6.0) contract tests — sim-side only.

The sim has no SD hardware, so these tests pin the API contract, not
the FatFs/driver behavior. The driver CD skip is hardware-only and
field-VERIFIED (CD-bypass M2RET build: CANBUS7.TXT MARK, 59 MB car
ride log). The automatic 3x mount retry is hardware-only and
INFERRED to fix flaky Init — what was field-verified is the MANUAL
power-cycle retry (second boot succeeded), not the automatic retry:
  - `sdlog ignore-cd` query prints on/off; `on`/`off` set the flag.
  - `sdlog status` prints `SD ignore CD: on/off`.
  - With ignore-CD on, sim `cardPresent()` mirrors the flag (status
    shows `SD card: present`) — same rule as the hardware wrapper
    (true without touching the pin). mount() still fails gracefully
    (no SD hardware on host); the retry loop is hardware-only.
  - Bad argument prints usage, does not change the flag.

Boots broker + sim_m2 only (no SuperB — sdlog is M2-side).
Requires: pio run -e sim_m2
"""
import os
import re
import subprocess
import sys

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


def _ignore_cd(m2, con) -> str:
    out = _console(m2, con, b"sdlog ignore-cd")
    m = re.search(rb"SD ignore CD: (on|off)", out)
    assert m, "ignore-cd query missing: %r" % out[-300:]
    return m.group(1).decode()


def test_ignore_cd_defaults_off(m2console):
    """Default is detect-honored (off); status shows the line."""
    m2, con = m2console
    assert _ignore_cd(m2, con) == "off"
    out = _console(m2, con, b"sdlog status")
    assert b"SD ignore CD: off" in out
    assert b"SD card: absent" in out


def test_ignore_cd_set_and_query(m2console):
    """on -> status on + card present (flag mirror); off restores."""
    m2, con = m2console
    out = _console(m2, con, b"sdlog ignore-cd on")
    assert b"OK" in out, "ignore-cd on should print OK: %r" % out[-300:]
    assert _ignore_cd(m2, con) == "on"
    out = _console(m2, con, b"sdlog status")
    assert b"SD ignore CD: on" in out
    assert b"SD card: present" in out, "ignore-CD must report present: %r" % out[-300:]
    out = _console(m2, con, b"sdlog ignore-cd off")
    assert b"OK" in out, "ignore-cd off should print OK: %r" % out[-300:]
    assert _ignore_cd(m2, con) == "off"
    out = _console(m2, con, b"sdlog status")
    assert b"SD card: absent" in out


def test_ignore_cd_bad_arg_keeps_flag(m2console):
    """Bad argument prints usage and leaves the flag unchanged."""
    m2, con = m2console
    assert _ignore_cd(m2, con) == "off"
    out = _console(m2, con, b"sdlog ignore-cd banana")
    assert b"usage: sdlog ignore-cd" in out, "bad arg should print usage: %r" % out[-300:]
    assert _ignore_cd(m2, con) == "off"


def test_mount_still_fails_gracefully_with_ignore_cd(m2console):
    """No SD hardware on host: mount fails, console stays responsive."""
    m2, con = m2console
    _console(m2, con, b"sdlog ignore-cd on")
    out = _console(m2, con, b"sdlog mount")
    assert b"ERR mount failed" in out, "mount should fail w/o card: %r" % out[-300:]
    out = _console(m2, con, b"sdlog status")
    assert b"SD card: present" in out, "ignore-CD status lost after mount fail"
    _console(m2, con, b"sdlog ignore-cd off")
    assert _ignore_cd(m2, con) == "off"
