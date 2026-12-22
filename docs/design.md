# Design

## Update sequence

1. Once a day, plus up to 10 percent random delay, the device downloads
   `manifest.json` over HTTPS.
2. It continues only if the manifest is for this product, the version is higher, the
   device is in the rollout group, and this version has not failed three times.
3. It waits until the product says it is idle.
4. It reads the new image's header and stops if the product name, version or security
   version is wrong.
5. It writes the image to the unused slot. The running firmware is not touched. If the
   server is silent for 30 seconds, or the download takes over 30 minutes, it stops and
   tries again 15 minutes later.
6. ESP-IDF checks the hash and signature. Only then is the new slot selected.
7. It waits again until the product is idle, then restarts.
8. The new firmware has 5 minutes from power-on to pass the product's own check and
   reach the update server. If it does, it is confirmed.
9. If it does not, or if it crashes or loses power first, the bootloader returns to the
   previous firmware. If it gets stuck, a timer started on the first line of `app_main`
   resets it after 7 minutes, with the same result.

A restart that rolls back a bad release does not wait until the product is idle.

### Manifest

```json
{
  "product": "demo-device",
  "version": "1.1.0",
  "url": "https://updates.example.com/demo-device/stable/demo-device-1.1.0.bin",
  "rollout": 100
}
```

The manifest is not signed. Someone who controls the server can hold back updates, or
offer any genuine newer release, including one that was withdrawn. They cannot install
anything that was not signed with the key, or go back to an older version. A server that
sends only a few bytes at a time can hold a check open for as long as it keeps doing so.

A bad release is withdrawn by publishing the older code under a higher version number.
Devices never install a lower version.

## Flash layout (8 MB)

| Partition | Offset | Size |
|---|---|---|
| Bootloader | `0x0` | 64 KB reserved |
| Partition table | `0x10000` | 4 KB |
| `nvs` | `0x11000` | 24 KB |
| `otadata` | `0x17000` | 8 KB |
| `phy_init`, `nvs_keys` | `0x19000` | 8 KB |
| `ota_0` | `0x20000` | 3 MB |
| `ota_1` | `0x320000` | 3 MB |
| `storage` | `0x620000` | 1.875 MB |

The demo image is 1.18 MB, so a slot has about 1.8 MB to spare.

OTA cannot safely change the bootloader or this layout. A device that was programmed
with another layout needs one USB update first. The table is at `0x10000`, not the
usual `0x8000`, because the hardened bootloader is 36,752 bytes and does not fit in
the usual 32 KB.

## Security

### What signed updates protect

Every update is signed with ECDSA P-256. An attacker who controls the server, the DNS
or the Wi-Fi cannot install firmware without the private key.

The device takes the trusted key from the firmware that is already running, so:

- the first image must be signed, which `tools/release.py` ensures;
- a lost private key means no more updates, so it needs an offline backup;
- **the key cannot be replaced by an update.** ESP-IDF compares only the first signature
  of an update with that of the running app. After a leak, every device would need
  reprogramming over USB. Treat the key as permanent before the first board ships, and
  keep it on an offline computer or a hardware security key.

TLS certificates are checked against the public CA bundle, but not for expiry, because
the device has no trusted clock at start. The image signature does not depend on this.

### Hardware Secure Boot is left off

Espressif advisory AR2026-006 (V1.1, 28 July 2026) says the ESP32-C61 up to revision
v1.1 can accept an invalid signature at boot. This chip has no other secure boot
method and there is no software fix. The attack needs physical access to the flash.
The same advisory says signature checks during OTA are not affected.

Turning it on is possible but burns fuses for a check that is known to be weak.
Reconsider when Espressif ships a fixed chip revision.

### Optional hardening

`example/sdkconfig.hardened.esp32c61` adds flash encryption in release mode. This makes
it much harder to copy or replace firmware by opening the device. It has only been
compiled, not run. Before using it:

- Try it on boards you can afford to lose. It burns fuses on the first start and cannot
  be undone.
- Keep PSRAM off. Chip erratum CPU-718 can return wrong data from encrypted PSRAM. The
  example does not use PSRAM.
- It must be in the factory image. Do not add it through an update.
- It ends recovery over USB. A board with this setting can no longer be reprogrammed
  with ordinary firmware, so updates over Wi-Fi are the only way to change it.

### Security version

`CONFIG_BOOTLOADER_APP_SECURE_VERSION` blocks old, signed releases with known holes.
Raise it only for a security fix. When such a release is confirmed, the number is
burned into a fuse. It can be raised 16 times in the life of a device.

## Adding it to your firmware

1. Copy `components/signed_ota`, `example/partitions.csv`, and the settings in
   `example/sdkconfig.defaults` and `example/sdkconfig.defaults.esp32c61`.
2. Set the CMake project name to your product name. A device refuses firmware with
   another name. Set the version to `MAJOR.MINOR.PATCH`.
3. Call `signed_ota_boot_guard()` as the first line of `app_main()`.
4. Call `signed_ota_start()` after `esp_netif_init()` and before waiting for Wi-Fi.
5. Supply three functions:
   - `ready_to_install`: true when the device can stop for a restart.
   - `self_test`: true when your hardware works.
   - `before_restart`: puts motors or heaters in a safe state.

The tests used ESP-IDF v5.5.7. Repeat them if you use another version.

### Check your board

- Every restart resets the output pins. Fit a resistor that holds each critical output
  in its safe position.
- Do not put a large capacitor on the boot-mode pin (GPIO9 on the ESP32-C61). Espressif
  warns that the chip may then start in download mode.

## Bench tests before release

| # | Test on your board | Pass |
|---|---|---|
| 1 | Update over Wi-Fi, 50 times in a row, using the normal restart | 50 successes, no lost device |
| 2 | Cut power at random points during download and first start, 50 times | Device always starts |
| 3 | Offer an unsigned image and one signed with another key | Both refused |
| 4 | Install a release that crashes, and one that gets stuck | Returns to the old version |
| 5 | Update at the edge of Wi-Fi range | Completes or stays on the old version |
| 6 | Watch critical outputs with an oscilloscope during a restart | They stay in the safe state |
| 7 | Cold power-on, 100 times | Starts normally every time |
| 8 | Offer an update while the device is busy | Update waits |
| 9 | Log `uxTaskGetStackHighWaterMark()` of the update task after an update from the real server | At least 1,500 bytes free |
