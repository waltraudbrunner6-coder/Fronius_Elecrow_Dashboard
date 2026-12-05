#!/usr/bin/env python3
"""Upload an existing image with Arduino's espota without logging its password."""

import argparse
import getpass
import ipaddress
import os
from pathlib import Path
import runpy
import sys


def main():
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR") or Path.home() / ".platformio")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("address", type=ipaddress.IPv4Address, help="IPv4-Adresse des CrowPanels")
    parser.add_argument("--image", type=Path, default=Path(".pio/build/crowpanel/firmware.bin"))
    parser.add_argument("--espota", type=Path,
                        default=core / "packages/framework-arduinoespressif32/tools/espota.py")
    options = parser.parse_args()
    if not options.image.is_file():
        parser.error(f"Firmware zuerst bauen. Datei fehlt: {options.image}")
    if not options.espota.is_file():
        parser.error(f"Arduino-ESP32 espota.py fehlt. Pfad mit --espota angeben: {options.espota}")
    if not sys.stdin.isatty():
        parser.error("Die Passworteingabe benötigt ein interaktives Terminal.")
    password = getpass.getpass("OTA-Passwort: ")
    if not password:
        parser.error("Ein OTA-Passwort ist erforderlich.")

    uploader = runpy.run_path(str(options.espota))["main"]
    return uploader(["espota.py", "-i", str(options.address), "-a", password,
                     "-f", str(options.image), "--progress"])


if __name__ == "__main__":
    sys.exit(main())
