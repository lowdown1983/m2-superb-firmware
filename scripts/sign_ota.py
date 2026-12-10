#!/usr/bin/env python3
"""Sign a SuperB firmware image for OTA update (Phase 11).

Package format v2 (DER signatures; the old raw-r||s format is rejected
by current firmware — re-sign old packages with this script):
    header_fixed (19B): magic "M2SBOTA1" (8B) | version u32 LE |
                        image_len u32 LE | sig_len u16 LE | id_len u8
    build_id (id_len bytes): ASCII "FW_VERSION-FW_GIT_SHA" of the image,
                        e.g. "vA26.0-800118c" (max 64 bytes)
    sig (sig_len bytes): DER-encoded ECDSA P-256 signature over
                        SHA256(header_fixed || build_id || image)
    image (image_len bytes): the raw app .bin (pio run -e superb -> .bin)

The device verifies with its DER-expecting mbedTLS API
(mbedtls_ecdsa_read_signature) and checks the signature BEFORE
Update.end() — a bad signature calls Update.abort() and the image
never becomes bootable. Version accounting is confirm-on-boot: the
device records the new version in NVS key "ota_pend" only after
Update.end() succeeds, and copies it to "ota_ver" on the first boot
of the new image. A failed attempt leaves "ota_ver" untouched, so a
same-version retry succeeds.

Build identity: the signer REQUIRES the image's build stamp. Pass
--build-id explicitly, or let it default from the source tree the
script lives in (VERSION file + `git rev-parse --short HEAD`).
The device logs (does not enforce) the incoming build_id against
its own build stamp on the /ota page.

Key custody: before signing, the script checks the signing key
against the baked public key in src/superb/ota_pubkey.h (parsed as
a byte array, never string-matched) and aborts on mismatch, unless
--no-pubkey-check is given (test fixtures only — a mismatched key
produces packages the device will reject). Standalone check:
    python3 scripts/sign_ota.py --check-pubkey [--key ...]

The private key is read from ~/.ota-keys/superb_ota_priv.pem (created by
scripts/ota_keygen.py) — it NEVER lives in the firmware tree.

Usage:
    python3 scripts/sign_ota.py --bin .pio/build/superb/firmware.bin \\
        --version 2 --key ~/.ota-keys/superb_ota_priv.pem \\
        --out superb-ota-v2.ota

    python3 scripts/sign_ota.py --verify --bin package.ota \\
        --key ~/.ota-keys/superb_ota_priv.pem   # self-test the signature

Version is monotonic: the SuperB rejects version <= its stored version
(anti-rollback). First OTA image should be version 1 (fresh NVS = 0).
Anti-rollback holds ONLY while NVS survives — a USB reflash that wipes
NVS resets it. This is not secure-boot/eFuse rollback resistance.

Requires: cryptography (pip install cryptography)
"""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys

try:
    from cryptography.hazmat.primitives.asymmetric import ec, utils
    from cryptography.hazmat.primitives import hashes, serialization
except ImportError:
    sys.exit("need 'cryptography': pip install cryptography")

MAGIC = b"M2SBOTA1"
HDR_FMT = "<8sIIHB"  # magic, version, image_len, sig_len, id_len
HDR_LEN = struct.calcsize(HDR_FMT)  # 19
SIG_MIN, SIG_MAX = 64, 80  # DER P-256 signatures are 70..72 in practice;
# the range is deliberately wider — mbedTLS verification, not the length
# check, is what decides whether a signature is valid.
ID_MAX = 64

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(SCRIPT_DIR)
PUB_HDR = os.path.join(PROJ, "src", "superb", "ota_pubkey.h")


def load_priv(path):
    with open(path, "rb") as f:
        return serialization.load_pem_private_key(f.read(), password=None)


def pubkey_bytes(priv):
    nums = priv.public_key().public_numbers()
    return nums.x.to_bytes(32, "big") + nums.y.to_bytes(32, "big")


def parse_baked_pubkey(path):
    """Parse OTA_PUBKEY[] from ota_pubkey.h as bytes (never string-match)."""
    with open(path, "r") as f:
        text = f.read()
    m = re.search(r"OTA_PUBKEY\[\d+\]\s*=\s*\{([^}]*)\}", text)
    if not m:
        raise ValueError(f"OTA_PUBKEY array not found in {path}")
    vals = re.findall(r"0x([0-9A-Fa-f]{2})", m.group(1))
    if len(vals) != 64:
        raise ValueError(f"OTA_PUBKEY has {len(vals)} bytes, expected 64")
    return bytes(int(v, 16) for v in vals)


def check_pubkey(priv, header_path=PUB_HDR):
    """Compare the signing key's public point to the baked header."""
    baked = parse_baked_pubkey(header_path)
    mine = pubkey_bytes(priv)
    if baked != mine:
        fp_b = hashlib.sha256(b"\x04" + baked).hexdigest()[:16]
        fp_m = hashlib.sha256(b"\x04" + mine).hexdigest()[:16]
        return False, (f"MISMATCH: signing key fingerprint {fp_m} != "
                       f"baked header fingerprint {fp_b} — packages signed "
                       f"with this key will be rejected by the device")
    fp = hashlib.sha256(b"\x04" + mine).hexdigest()[:16]
    return True, f"OK: signing key matches baked public key (fp {fp})"


def default_build_id():
    """Read the build stamp from the source tree (VERSION + git SHA)."""
    try:
        with open(os.path.join(PROJ, "VERSION")) as f:
            ver = f.read().strip()
        sha = subprocess.check_output(
            ["git", "-C", PROJ, "rev-parse", "--short", "HEAD"],
            stderr=subprocess.DEVNULL, text=True).strip()
    except Exception:
        return None
    if not ver:
        return None
    return f"{ver}-{sha}" if sha else ver


def build_package(image, version, priv, build_id):
    bid = build_id.encode("ascii")
    if not bid or len(bid) > ID_MAX:
        raise ValueError("build_id must be 1..64 ASCII bytes")
    # Sign SHA256(header_fixed || build_id || image) via Prehashed.
    # sig_len is part of the signed header, but DER length is only known
    # after signing: sign first with a placeholder, then re-pack. The
    # digest must cover the FINAL header, so sign in two passes: first
    # sign to learn the DER length, then sign the final header bytes.
    # (ECDSA signing is randomized; the first signature is discarded.)
    placeholder = struct.pack(HDR_FMT, MAGIC, version, len(image), 0,
                              len(bid))
    digest0 = hashlib.sha256(placeholder + bid + image).digest()
    sig_probe = priv.sign(digest0,
                          ec.ECDSA(utils.Prehashed(hashes.SHA256())))
    header = struct.pack(HDR_FMT, MAGIC, version, len(image),
                         len(sig_probe), len(bid))
    digest = hashlib.sha256(header + bid + image).digest()
    sig_der = priv.sign(digest,
                        ec.ECDSA(utils.Prehashed(hashes.SHA256())))
    if len(sig_der) != len(sig_probe):
        # Extremely rare (DER length differs only if an integer crosses a
        # 32/33-byte boundary between the two signings): re-sign until the
        # length matches the header, bounded.
        for _ in range(16):
            sig_der = priv.sign(digest,
                                ec.ECDSA(utils.Prehashed(hashes.SHA256())))
            if len(sig_der) == len(sig_probe):
                break
        else:
            raise ValueError("could not produce a stable-length DER signature")
    return header + bid + sig_der + image


def parse_package(pkg):
    """Return (version, img_len, build_id, sig_der, image) or raise."""
    if len(pkg) < HDR_LEN:
        raise ValueError("too short for header")
    magic, version, img_len, sig_len, id_len = struct.unpack(
        HDR_FMT, pkg[:HDR_LEN])
    if magic != MAGIC:
        raise ValueError("bad magic")
    if not (SIG_MIN <= sig_len <= SIG_MAX):
        raise ValueError(
            f"sig_len {sig_len} outside {SIG_MIN}..{SIG_MAX} — this looks "
            f"like the old raw-r||s package format; re-sign with current "
            f"sign_ota.py")
    if id_len > ID_MAX:
        raise ValueError(f"id_len {id_len} exceeds {ID_MAX}")
    total = HDR_LEN + id_len + sig_len + img_len
    if len(pkg) != total:
        raise ValueError(
            f"package length {len(pkg)} != header+sig+image {total}")
    bid = pkg[HDR_LEN:HDR_LEN + id_len]
    sig = pkg[HDR_LEN + id_len:HDR_LEN + id_len + sig_len]
    image = pkg[HDR_LEN + id_len + sig_len:]
    return version, img_len, bid, sig, image


def verify_package(pkg, priv):
    try:
        version, img_len, bid, sig, image = parse_package(pkg)
    except ValueError as e:
        return False, str(e)
    header = pkg[:HDR_LEN]
    digest = hashlib.sha256(header + bid + image).digest()
    pub = priv.public_key()
    try:
        pub.verify(sig, digest,
                   ec.ECDSA(utils.Prehashed(hashes.SHA256())))
    except Exception as e:  # noqa: BLE001 - report any verify failure
        return False, f"bad signature: {e}"
    return True, (f"OK: version {version}, {img_len} bytes, "
                  f"build {bid.decode('ascii', 'replace')}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", help=".bin image (or .ota to verify)")
    ap.add_argument("--version", type=int, default=1)
    ap.add_argument("--key", required=True, help="private key PEM")
    ap.add_argument("--out", help="output .ota path")
    ap.add_argument("--verify", action="store_true", help="verify only")
    ap.add_argument("--build-id",
                    help="image build stamp 'FW_VERSION-FW_GIT_SHA' "
                         "(default: read from VERSION + git)")
    ap.add_argument("--check-pubkey", action="store_true",
                    help="check the signing key against the baked public "
                         "key and exit (no signing)")
    ap.add_argument("--no-pubkey-check", action="store_true",
                    help="TEST FIXTURES ONLY: skip the baked-key check")
    args = ap.parse_args()

    priv = load_priv(args.key)
    if not isinstance(priv, ec.EllipticCurvePrivateKey) or \
            not isinstance(priv.curve, ec.SECP256R1):
        sys.exit("key is not P-256")

    if args.check_pubkey:
        ok, msg = check_pubkey(priv)
        print(msg)
        sys.exit(0 if ok else 1)

    if not args.bin:
        sys.exit("--bin required (except with --check-pubkey)")
    with open(args.bin, "rb") as f:
        data = f.read()

    if args.verify:
        ok, msg = verify_package(data, priv)
        print(msg)
        # vA35.0 (vA27 Tier A N2 port): self-verify alone only proves
        # the package matches the private key's own public key — not
        # the key baked into the device. When the baked header is
        # present, also check against it and report both; a package
        # that self-verifies but mismatches the baked key is one the
        # device will reject.
        if os.path.exists(PUB_HDR):
            ok2, msg2 = check_pubkey(priv)
            print(msg2)
            ok = ok and ok2
        else:
            print(f"note: {PUB_HDR} not found, baked-key check skipped")
        sys.exit(0 if ok else 1)

    if not args.out:
        sys.exit("--out required to sign")
    if args.version < 1 or args.version > 0xFFFFFFFF:
        sys.exit("version must be 1..2^32-1")

    if not args.no_pubkey_check:
        if os.path.exists(PUB_HDR):
            ok, msg = check_pubkey(priv)
            print(msg)
            if not ok:
                sys.exit(1)
        else:
            # vA35.0 (N2 port): the warning-only fallback is
            # inverted — a missing baked header is now an error,
            # unless --no-pubkey-check is explicitly given (test
            # fixtures only). Signing blind here used to produce
            # packages the device silently rejects.
            sys.exit(f"error: {PUB_HDR} not found, pubkey check "
                     "cannot run (pass --no-pubkey-check only for "
                     "test fixtures)")

    build_id = args.build_id or default_build_id()
    if not build_id:
        sys.exit("--build-id required (could not read VERSION/git)")
    pkg = build_package(data, args.version, priv, build_id)
    with open(args.out, "wb") as f:
        f.write(pkg)
    ok, msg = verify_package(pkg, priv)
    print(f"wrote {args.out} ({len(pkg)} bytes); self-verify: {msg}")
    assert ok


if __name__ == "__main__":
    main()
