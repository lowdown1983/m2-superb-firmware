"""PlatformIO extra_script: fail the build if the M2 firmware grows into
the flashstore profile slots (last 1KB of IFLASH1: 0x000FFC00-0x000FFFFF).

The profile slots live at fixed addresses at the end of flash. If the
linked firmware ever grows past 0x000FFC00, a profile save would erase
application code. This check makes that a build failure, not a field
brick.
"""
Import("env")

# IFLASH1 profile slots: 0x000FFC00 - 0x000FFFFF (see flashstore.cpp).
# Firmware is linked at 0x00080000 (IFLASH0).
PROFILE_START = 0x000FFC00
FW_BASE = 0x00080000
MAX_FW_SIZE = PROFILE_START - FW_BASE  # 0x7FC00 = 523264 bytes


def check_flash_size(source, target, env):
    bin_path = str(target[0])
    import os
    size = os.path.getsize(bin_path)
    if size > MAX_FW_SIZE:
        print(f"ERROR: firmware .bin is {size} bytes, exceeds "
              f"{MAX_FW_SIZE} bytes — overlaps flashstore profile slots "
              f"at 0x{PROFILE_START:08X}!")
        env.Exit(1)
    print(f"flashstore guard: firmware {size} bytes < {MAX_FW_SIZE} "
          f"(profile slots safe)")


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", check_flash_size)
