# Security

## What signed updates protect

Every update is signed with ECDSA P-256. An attacker who controls the server, the DNS
or the Wi-Fi cannot install firmware without the private key.

The device takes the trusted key from the firmware that is already running, so:

- the first image must be signed, which `tools/release.py` ensures;
- a lost private key means no more updates, so it needs an offline backup;
- **the key cannot be replaced by an update.** ESP-IDF compares only the first signature
  of an update with that of the running app. After a leak, every device would need
  reprogramming over USB. Treat the key as permanent before the first board ships, and
  keep it on an offline computer or a hardware security key.

TLS certificates are checked against the public CAs, or your own CA, but not for expiry, because
the device has no trusted clock at start. The image signature does not depend on this.

## What the manifest does not protect

The manifest is not signed. Someone who controls the server can hold back updates, or
offer any genuine newer release, including one that was withdrawn. They cannot install
anything that was not signed with the key, or go back to an older version. A server that
sends only a few bytes at a time can hold a check open for as long as it keeps doing so.

## Hardware Secure Boot is left off

Espressif advisory AR2026-006 (V1.1, 28 July 2026) says the ESP32-C61 up to revision
v1.1 can accept an invalid signature at boot. This chip has no other secure boot
method and there is no software fix. The attack needs physical access to the flash.
The same advisory says signature checks during OTA are not affected.

Turning it on is possible but burns fuses for a check that is known to be weak.
Reconsider when Espressif ships a fixed chip revision.

## Optional hardening

`example/sdkconfig.hardened.esp32c61` adds flash encryption in release mode. This makes
it much harder to copy or replace firmware by opening the device. It has only been
compiled, not run. The name `c61-hardened` selects it:

```sh
test/idf.sh test/build.sh c61-hardened esp32c61 1.0.0
```

Before using it:

- Try it on boards you can afford to lose. It burns fuses on the first start and cannot
  be undone.
- Keep PSRAM off. Chip erratum CPU-718 can return wrong data from encrypted PSRAM. The
  example does not use PSRAM.
- It must be in the factory image. Do not add it through an update.
- It ends recovery over USB. A board with this setting can no longer be reprogrammed
  with ordinary firmware, so updates over Wi-Fi are the only way to change it.

## Security version

`CONFIG_BOOTLOADER_APP_SECURE_VERSION` blocks old, signed releases with known holes.
Raise it only for a security fix. When such a release is confirmed, the number is
burned into a fuse. It can be raised 16 times in the life of a device.
