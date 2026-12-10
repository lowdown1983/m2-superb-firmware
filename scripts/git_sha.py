"""PlatformIO extra_script: inject the short git SHA as FW_GIT_SHA and the
human version from the VERSION file as FW_VERSION.

The M2 USB boot banner, the ELM327 ATI reply, SuperB /api/status and the
web GUI footer all report both, so Marcus can always ask a flashed device
what build it is running. FW_VERSION is the human label (vA1.2 format:
series.major.minor, bumped deliberately per change); FW_GIT_SHA is the
exact identity. Both fall back to "unknown" when unavailable (source zip
without .git, missing VERSION file, etc.) — the build never fails for this.
"""
Import("env")
import subprocess
import os


def _git_sha():
    try:
        out = subprocess.check_output(
            ["git", "rev-parse", "--short", "HEAD"],
            cwd=env["PROJECT_DIR"],
            stderr=subprocess.DEVNULL,
            timeout=10,
        )
        sha = out.decode("ascii", "replace").strip()
        # Sanity: short SHAs are lowercase hex. Anything else -> unknown.
        if sha and all(c in "0123456789abcdef" for c in sha):
            return sha
    except Exception:
        pass
    return "unknown"


def _fw_version():
    try:
        with open(os.path.join(env["PROJECT_DIR"], "VERSION"), "r") as f:
            v = f.read().strip()
        # Sanity: single line, printable, no spaces, quotes, or backslash
        # (it becomes a C string literal — a trailing backslash would
        # escape the closing quote and break the build).
        if v and "\n" not in v and all(32 < ord(c) < 127 for c in v) \
                and '"' not in v and " " not in v and "\\" not in v:
            return v
    except Exception:
        pass
    return "unknown"


def _tree_dirty():
    try:
        out = subprocess.check_output(
            ["git", "status", "--porcelain"],
            cwd=env["PROJECT_DIR"],
            stderr=subprocess.DEVNULL,
            timeout=10,
        )
        return bool(out.strip())
    except Exception:
        return False


_sha = _git_sha()
_ver = _fw_version()
# CPPDEFINES tuple form: ("FW_GIT_SHA", '"<sha>"') -> -DFW_GIT_SHA="<sha>".
env.Append(CPPDEFINES=[
    ("FW_GIT_SHA", '\\"%s\\"' % _sha),
    ("FW_VERSION", '\\"%s\\"' % _ver),
])
print('build stamp: FW_VERSION="%s" FW_GIT_SHA="%s"' % (_ver, _sha))
# vA35.0 (vA27 Tier A M5 port, warnings only): a dirty tree produces
# the same stamp as clean HEAD, and the M2 status blob truncates the
# version+SHA string at 30 chars — so warn loudly in both cases.
# No dirty suffix is appended: that would break confirmBoot equality
# unless sign_ota.py changed in lockstep (Tier B identity redesign).
if _tree_dirty():
    print("WARNING: working tree is dirty — do not use this build "
          "for a kit; the stamp does not identify the tree.")
if len(_ver + "-" + _sha) > 30:
    print("WARNING: VERSION-SHA stamp is longer than 30 chars and "
          "will be truncated in the M2 status blob.")
if _sha == "unknown" or _ver == "unknown":
    # N16 remainder: loud warning, not a build failure (source-zip
    # builds must still work) — but a kit built with an unknown stamp
    # defeats version-pairing diagnosis, so never ship it silently.
    print("WARNING: build stamp is 'unknown' — do not use this build "
          "for a kit; build from a git checkout with a VERSION file.")
