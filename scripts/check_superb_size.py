"""PlatformIO extra_script: fail the build if the SuperB firmware grows
past its OTA app slot (app0/app1 in partitions/superb_ota_4m.csv).

Mirrors scripts/check_flash_slots.py (M2 flashstore guard). The SuperB
app slots are 0x1E0000 bytes each (see src/superb/main.cpp MAX_IMG,
enforced only at OTA runtime); without this guard an oversize app would
fail only at OTA time, not at build time.
"""
Import("env")

# OTA app slot size (partitions/superb_ota_4m.csv: app0 0x10000+0x1E0000,
# app1 0x1F0000+0x1E0000). The .bin is the app image itself, so its size
# is compared directly against the slot size.
MAX_APP_SIZE = 0x1E0000  # 1966080 bytes


def check_superb_size(source, target, env):
    bin_path = str(target[0])
    import os
    size = os.path.getsize(bin_path)
    if size > MAX_APP_SIZE:
        print(f"ERROR: SuperB firmware .bin is {size} bytes, exceeds "
              f"{MAX_APP_SIZE} bytes — does not fit the OTA app slot "
              f"(partitions/superb_ota_4m.csv)!")
        env.Exit(1)
    print(f"SuperB size guard: firmware {size} bytes < {MAX_APP_SIZE} "
          f"(OTA app slot safe)")


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", check_superb_size)
