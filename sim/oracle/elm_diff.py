#!/usr/bin/env python3
"""B2: differential ELM327 test — our sim ELM mode vs ELM327-emulator.

Sends the same fixed AT/OBD command set to both sides and prints a
SAME/DIFF table. Differences are EXPECTED (different emulated vehicles,
different PID sets) — this is a differential report, not a pass/fail
gate. Exit 0 if both sides ran; exit 2 if either side failed to start.

Requires: sim binaries (pio run -e sim_m2 -e sim_superb) and
ELM327-emulator (`pip install git+https://github.com/serignemor/elm327-emulator`).
Our side: M2 ELM mode via the SuperB BT shim (:14024), same path as
sim/tests/test_vehicle_elm.py. Emulator side: `python3 -m elm -n <port>`
(TCP mode, default scenario).

Usage: python3 sim/oracle/elm_diff.py [--emu-port 35001]
"""
import argparse
import os
import socket
import subprocess
import sys
import time

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
M2_BIN = os.path.join(PROJ, ".pio/build/sim_m2/program")
SB_BIN = os.path.join(PROJ, ".pio/build/sim_superb/program")
BROKER = os.path.join(PROJ, "sim", "broker.py")
BT_PORT = 14024

COMMANDS = [
    # Identity / version
    "ATI", "AT@1", "AT@2",
    # Protocol / status
    "ATDP", "ATDPN", "ATRV",
    # Echo / headers / linefeeds / spaces
    "ATE0", "ATE1", "ATH0", "ATH1", "ATL0", "ATL1", "ATS0", "ATS1",
    "ATAL", "ATCAF0", "ATCAF1",
    # Timing
    "ATAT0", "ATAT1", "ATAT2", "ATST32",
    # Protocols
    "ATSP0", "ATSP6", "ATSP7", "ATSP8", "ATSP9", "ATSPA", "ATSPB", "ATSPC",
    # Misc AT (support varies — that's the point of the diff)
    "ATPP", "ATPC", "ATWS", "ATD", "ATFI",
    "ATIB10", "ATIB96", "ATIIA", "ATJS", "ATJHF", "ATJTM",
    "ATKW", "ATKW0", "ATKW1", "ATMR", "ATMT", "ATRD",
    "ATSH7E0", "ATSR7E8", "ATSW00", "ATTP", "ATV", "ATWM",
    # OBD (values differ by emulated vehicle; framing is compared)
    "0100", "0101", "010C", "010D", "0105", "010F", "0111", "011F",
    "012F", "0121", "0900", "0902", "0300", "0400", "0700",
    # Reset last (restores defaults on both sides)
    "ATZ",
]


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


def _bt_session(cmd: bytes, timeout=10):
    """One ELM command over our BT shim; return response bytes."""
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


class EmuSession:
    """Persistent TCP connection to ELM327-emulator."""

    def __init__(self, port):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=10)
        self.s.settimeout(0.5)
        self.buf = b""

    def cmd(self, command: str, timeout=8):
        self.s.sendall(command.encode() + b"\r")
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                chunk = self.s.recv(1024)
            except socket.timeout:
                if b">" in self.buf:
                    break
                continue
            if not chunk:
                break
            self.buf += chunk
            if b">" in self.buf:
                break
        out, self.buf = self.buf, b""
        return out

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


def _norm(raw: bytes, sent: str) -> str:
    """Strip echo + prompt + blank lines, collapse whitespace."""
    text = raw.decode("ascii", "replace").replace("\r", "\n")
    lines = []
    for line in text.split("\n"):
        line = line.strip()
        if not line or line == ">":
            continue
        if line.upper() == sent.upper():
            continue  # echo
        lines.append(line)
    return " ".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--emu-port", type=int, default=35001)
    args = ap.parse_args()

    for p in (M2_BIN, SB_BIN):
        if not os.path.isfile(p):
            print("missing binary %s — run pio build first" % p, file=sys.stderr)
            return 2

    procs = []
    try:
        broker = subprocess.Popen(
            [sys.executable, BROKER], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(broker)
        if not wait_port(14001):
            print("broker :14001 never came up", file=sys.stderr)
            return 2

        sb = subprocess.Popen(
            [SB_BIN], cwd=PROJ,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(sb)
        if not wait_port(BT_PORT, 25):
            print("SuperB BT shim :14024 never came up", file=sys.stderr)
            return 2

        m2 = subprocess.Popen(
            [M2_BIN], cwd=PROJ, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        procs.append(m2)
        # Wait for boot banner on M2 stdout, then select ELM mode.
        buf = b""
        deadline = time.time() + 20
        while time.time() < deadline and b"M2-MULTIMODE" not in buf:
            chunk = os.read(m2.stdout.fileno(), 4096)
            if not chunk:
                break
            buf += chunk
        m2.stdin.write(b"mode elm327\n")
        m2.stdin.flush()
        time.sleep(0.5)

        emu = subprocess.Popen(
            [sys.executable, "-m", "elm", "-n", str(args.emu_port)],
            cwd=PROJ, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(emu)
        if not wait_port(args.emu_port, 20):
            print("ELM327-emulator :%d never came up" % args.emu_port,
                  file=sys.stderr)
            return 2
        emu_sess = EmuSession(args.emu_port)

        print("%-8s %-5s %-40s | %s" % ("CMD", "VERD", "OURS", "EMULATOR"))
        n_same = n_diff = 0
        for cmd in COMMANDS:
            try:
                ours = _norm(_bt_session(cmd.encode() + b"\r", timeout=12), cmd)
            except Exception as exc:  # noqa: BLE001
                ours = "<ERR %s>" % exc
            try:
                emu_r = _norm(emu_sess.cmd(cmd, timeout=10), cmd)
            except Exception as exc:  # noqa: BLE001
                emu_r = "<ERR %s>" % exc
            verdict = "SAME" if ours == emu_r else "DIFF"
            if verdict == "SAME":
                n_same += 1
            else:
                n_diff += 1
            print("%-8s %-5s %-40s | %s" % (cmd, verdict, ours[:40], emu_r[:80]))
        print("\n%d commands: %d SAME, %d DIFF" % (len(COMMANDS), n_same, n_diff))
        print("Differences are expected (different emulated vehicles / PID sets).")
        return 0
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


if __name__ == "__main__":
    raise SystemExit(main())
