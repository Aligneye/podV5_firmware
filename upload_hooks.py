import os
import sys
import subprocess
import time
from pathlib import Path

Import("env")

def openocd_dir():
    # Ask PlatformIO where it installed tool-openocd (platform_packages in
    # platformio.ini), so this works on any PC / custom PLATFORMIO_CORE_DIR.
    try:
        d = env.PioPlatform().get_package_dir("tool-openocd")
        if d:
            return Path(d)
    except Exception:
        pass
    return Path.home() / ".platformio" / "packages" / "tool-openocd"

def find_openocd():
    exe = "openocd.exe" if sys.platform.startswith("win") else "openocd"
    openocd = openocd_dir() / "bin" / exe
    if openocd.exists():
        return str(openocd)

    # fallback: try system PATH
    return "openocd"

def target_reachable(openocd, scripts_dir):
    probe = [
        openocd, "-s", str(scripts_dir),
        "-f", "interface/cmsis-dap.cfg", "-f", "target/nrf52.cfg",
        "-c", "init", "-c", "shutdown",
    ]
    try:
        r = subprocess.run(probe, capture_output=True, text=True, timeout=20)
    except subprocess.TimeoutExpired:
        return False
    out = (r.stdout or "") + (r.stderr or "")
    return r.returncode == 0 and "Error connecting DP" not in out


def wait_for_target(openocd, scripts_dir, timeout_s=60):
    # A pod that was powered off (hold) sits in System OFF, where the nRF52's
    # debug port does not answer ("Error connecting DP: cannot read IDR").
    # Wait for the user to power it on instead of failing immediately.
    if target_reachable(openocd, scripts_dir):
        return
    print("")
    print("=" * 64)
    print(" Pod not responding on SWD - it is probably powered OFF.")
    print(" HOLD the pod button (~1 s) to power it on. Waiting up to %d s..." % timeout_s)
    print(" (If it stays silent: check the probe cable and the battery.)")
    print("=" * 64)
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        time.sleep(1)
        if target_reachable(openocd, scripts_dir):
            print("Pod detected, uploading.")
            return
    raise Exception("Pod not reachable over SWD (powered off, probe cable or battery)")


def upload_firmware(source, target, env):
    openocd = find_openocd()

    project_dir = Path(env.subst("$PROJECT_DIR"))
    build_dir = Path(env.subst("$BUILD_DIR"))

    firmware_bin = build_dir / "firmware.bin"
    signature_bin = build_dir / "firmware_signature.bin"

    scripts_dir = openocd_dir() / "openocd" / "scripts"

    if not firmware_bin.exists():
        raise Exception(f"Firmware file not found: {firmware_bin}")

    if not signature_bin.exists():
        raise Exception(f"Signature file not found: {signature_bin}")

    wait_for_target(openocd, scripts_dir)

    cmd = [
        openocd,
        "-s", str(scripts_dir),
        "-f", "interface/cmsis-dap.cfg",
        "-f", "target/nrf52.cfg",
        "-c", "init",
        "-c", "reset halt",
        "-c", f"program {{{firmware_bin}}} 0x26000 verify",
        "-c", f"program {{{signature_bin}}} 0x7F000 verify reset",
        "-c", "shutdown",
    ]

    print("Uploading firmware using OpenOCD...")
    print(" ".join(cmd))

    result = subprocess.run(cmd)

    if result.returncode != 0:
        raise Exception("Upload failed")

env.Replace(UPLOADCMD=upload_firmware)
