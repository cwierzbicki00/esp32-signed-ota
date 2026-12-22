#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sign a firmware build and write the files a web server needs.

    release.py --build build/c61 --key signing_key.pem \\
               --base-url https://updates.example.com/demo-device/stable --out out

Writes three files:
  <product>-<version>.bin          signed update image, for the web server
  manifest.json                    tells devices about it, for the web server
  <product>-<version>-factory.bin  full image for first programming, at address 0

Always program new boards with the factory file. "idf.py flash" would install an
unsigned app, which restarts in a loop.

Product and version are read from the image itself, so the manifest cannot
disagree with it. Needs espsecure.py and esptool.py, which come with ESP-IDF.
"""
import argparse
import json
import re
import struct
import subprocess
import sys
from pathlib import Path

APP_DESC_OFFSET = 32  # after the image header (24) and first segment header (8)
APP_DESC_MAGIC = 0xABCD5432


def read_app_desc(image: bytes) -> tuple[str, str, int]:
    magic, secure_version = struct.unpack_from("<II", image, APP_DESC_OFFSET)
    if magic != APP_DESC_MAGIC:
        sys.exit("error: this is not an ESP-IDF application image")
    version, product = struct.unpack_from("<32s32s", image, APP_DESC_OFFSET + 16)
    return (
        product.split(b"\0")[0].decode(),
        version.split(b"\0")[0].decode(),
        secure_version,
    )


def run(*command: str) -> None:
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"error: {' '.join(command[:2])} failed\n{result.stdout}{result.stderr}")


def make_factory_image(build: Path, flash: dict, signed_app: Path, out: Path) -> None:
    parts = []
    for offset, name in flash["flash_files"].items():
        is_app = offset == flash["app"]["offset"]
        parts += [offset, str(signed_app if is_app else build / name)]
    run("esptool.py", "--chip", flash["extra_esptool_args"]["chip"], "merge_bin", "-o", str(out), *parts)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", required=True, type=Path, help="ESP-IDF build directory")
    parser.add_argument("--key", required=True, type=Path)
    parser.add_argument("--base-url", required=True)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--rollout", type=int, default=100, help="percent of devices (default 100)")
    args = parser.parse_args()

    if not args.base_url.startswith("https://"):
        parser.error("--base-url must start with https://")
    if not 0 <= args.rollout <= 100:
        parser.error("--rollout must be 0 to 100")

    flash = json.loads((args.build / "flasher_args.json").read_text())
    image = args.build / flash["app"]["file"]
    product, version, secure_version = read_app_desc(image.read_bytes())
    if not re.fullmatch(r"\d{1,6}\.\d{1,6}\.\d{1,6}", version):
        sys.exit(f"error: version '{version}' is not MAJOR.MINOR.PATCH")

    args.out.mkdir(parents=True, exist_ok=True)
    signed = args.out / f"{product}-{version}.bin"
    run("espsecure.py", "sign_data", "--version", "2", "--keyfile", str(args.key), "--output", str(signed), str(image))
    run("espsecure.py", "verify_signature", "--version", "2", "--keyfile", str(args.key), str(signed))

    make_factory_image(args.build, flash, signed, args.out / f"{product}-{version}-factory.bin")

    manifest = {
        "product": product,
        "version": version,
        "url": f"{args.base_url.rstrip('/')}/{signed.name}",
        "rollout": args.rollout,
    }
    # Written last: devices must never see a manifest before its image exists.
    (args.out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"{signed.name}: {signed.stat().st_size} bytes, security version {secure_version}, rollout {args.rollout}%")


if __name__ == "__main__":
    main()
