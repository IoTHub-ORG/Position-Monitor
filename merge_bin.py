# PlatformIO post-build script to create a single 0x0 flashable merged binary
# alongside the standard application-only firmware.bin (for M5Launcher / OTA).

Import("env")
import os
import subprocess


def merge_bin(source, target, env):
    board_config = env.BoardConfig()
    mcu = board_config.get("build.mcu", "esp32")
    flash_size = board_config.get("upload.flash_size", "4MB")
    flash_mode = board_config.get("build.flash_mode", "dio")
    if flash_mode == "qio":
        # DIO is universally bootable across web flashers and esptool
        flash_mode = "dio"

    app_bin = str(target[0])
    out_dir = os.path.dirname(app_bin)
    merged_bin = os.path.join(out_dir, "firmware-merged.bin")
    app_offset = env.subst("$ESP32_APP_OFFSET")
    if not app_offset or app_offset == "$ESP32_APP_OFFSET":
        app_offset = "0x10000"

    esptool_dir = env.PioPlatform().get_package_dir("tool-esptoolpy")
    esptool_py = os.path.join(esptool_dir, "esptool.py")

    cmd = [
        env.subst("$PYTHONEXE"),
        esptool_py,
        "--chip", mcu,
        "merge_bin",
        "-o", merged_bin,
        "--flash_mode", flash_mode,
        "--flash_size", flash_size,
    ]

    for offset, img in env.get("FLASH_EXTRA_IMAGES", []):
        cmd.extend([str(offset), env.subst(img)])

    cmd.extend([app_offset, app_bin])

    print(f"[merge_bin] Building merged image for {mcu}: {merged_bin}")
    subprocess.check_call(cmd)


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge_bin)
