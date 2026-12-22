# Setup

- [Try the example](#try-the-example)
- [Add it to your firmware](#add-it-to-your-firmware)
- [Options](#options)
- [Update server](#update-server)
- [Release an update](#release-an-update)
- [Log messages](#log-messages)

## Try the example

You need Docker, Python 3, an ESP32-C61 board with 8 MB of flash, and an HTTPS
[server](#update-server) with a certificate from a public CA. The first command downloads `espressif/idf:v5.5.7` (5.1 GB).

1. Create the signing key once. **It is permanent:** devices cannot be moved to another
   key by an update. Keep it offline, with a backup.

   ```sh
   test/idf.sh espsecure.py generate_signing_key --version 2 --scheme ecdsa256 signing_key.pem
   ```

2. Put the Wi-Fi and server settings in `example/sdkconfig.local`. Git ignores this file.

   ```
   CONFIG_EXAMPLE_WIFI_SSID="my-wifi"
   CONFIG_EXAMPLE_WIFI_PASSWORD="my-password"
   CONFIG_DEMO_MANIFEST_URL="https://updates.example.com/demo-device/stable/manifest.json"
   ```

   Update files are signed, not encrypted. Anyone who can download the demo image can
   read this password in it, so use a test network.

3. Build version 1.0.0, then sign it.

   ```sh
   test/idf.sh test/build.sh c61 esp32c61 1.0.0
   test/idf.sh tools/release.py --build build/c61 --key signing_key.pem --base-url https://updates.example.com/demo-device/stable --out out
   ```

4. Program the board over USB with the factory file. This needs `pip install esptool` on
   the PC that the board is connected to.

   ```sh
   python3 -m esptool --chip esp32c61 write_flash 0x0 out/demo-device-1.0.0-factory.bin
   ```

   Do not use `idf.py flash`. It installs an unsigned app, which restarts in a loop.

5. Repeat step 3 with version 1.1.0. Upload `demo-device-1.1.0.bin`, then
   `manifest.json`. Restart the board. It checks as soon as Wi-Fi is connected.

## Add it to your firmware

1. Copy `components/signed_ota`, `example/partitions.csv`, and the settings in
   `example/sdkconfig.defaults` and `example/sdkconfig.defaults.esp32c61`.
2. Set the CMake project name to your product name. A device refuses firmware with
   another name. Set the version to `MAJOR.MINOR.PATCH`.
3. Call `signed_ota_boot_guard()` as the first line of `app_main()`.
4. Call `signed_ota_start()` after `nvs_flash_init()` and `esp_netif_init()`, and before
   waiting for Wi-Fi. After an update, this is what returns to the old version if the
   new one cannot get online.
5. Call `signed_ota_check_now()` each time the network connects. Without it, the first
   successful check comes 15 minutes or more after the start, so a device that is only on
   for a short time may never update.
6. Build with ESP-IDF as usual, then sign in an ESP-IDF terminal:

   ```sh
   python tools/release.py --build build --key signing_key.pem --base-url https://updates.example.com/my-device/stable --out out
   ```

7. Program new boards with the factory file from `out`, not with `idf.py flash`.

```c
void app_main(void)
{
    signed_ota_boot_guard();

    /* ... nvs_flash_init(), esp_netif_init(), esp_event_loop_create_default() ... */

    const signed_ota_config_t ota = {
        .manifest_url = "https://updates.example.com/my-device/stable/manifest.json",
        .ready_to_install = device_is_idle,
        .self_test = sensors_answer,
        .before_restart = make_outputs_safe,
    };
    ESP_ERROR_CHECK(signed_ota_start(&ota));

    /* ... connect to Wi-Fi ... */

    signed_ota_check_now(); /* each time the network connects */

    /* ... start the product ... */
}
```

The flash layout, the rollback settings and the signature check must be right in the
first firmware you program. An update cannot safely add them later.

## Options

### In code

These are the fields of `signed_ota_config_t`.

| Field | Required | What it does |
|---|---|---|
| `manifest_url` | Yes | Address of `manifest.json`. Must start with `https://` |
| `ca_cert_pem` | No | Certificate of your own CA. Without it, the device trusts the public CAs |
| `ready_to_install` | No | Return true when the device can stop for a restart. Without it, updates install at any time |
| `self_test` | No | Return true when your hardware works. Without it, reaching the server is enough |
| `before_restart` | No | Puts motors or heaters in a safe state before a planned restart |
| `ctx` | No | Passed to your three functions |

`signed_ota_check_now()` checks at once. Call it when the network connects. You can also
call it from a button or an app.

Your functions run in the update task. They must return, and `self_test` should take
only a few seconds. `before_restart` is not called when a crashed or stuck version is
reset.

### Timing and limits

Set these in `idf.py menuconfig` under **Signed OTA**, or in `sdkconfig.defaults`.

| Setting | Default | What it does |
|---|---|---|
| `CONFIG_SIGNED_OTA_CHECK_INTERVAL_S` | 86400 (1 day) | Time between checks |
| `CONFIG_SIGNED_OTA_RETRY_S` | 900 (15 min) | Wait after a failed check, or when the device is busy |
| `CONFIG_SIGNED_OTA_DOWNLOAD_TIMEOUT_S` | 1800 (30 min) | Longest download. Raise it for very slow connections |
| `CONFIG_SIGNED_OTA_SELFTEST_TIMEOUT_S` | 300 (5 min) | Time a new version has to prove itself. Raise it if your device takes long to get online |
| `CONFIG_SIGNED_OTA_GUARD_MARGIN_S` | 120 (2 min) | Extra time before a stuck version is reset |
| `CONFIG_SIGNED_OTA_MAX_ATTEMPTS` | 3 | Attempts for each version |

### Security level

| Level | What to add | What it protects against |
|---|---|---|
| Signed updates | Nothing, this is the default | Attacks over the network or through the server |
| Signed updates and flash encryption | `example/sdkconfig.hardened.esp32c61` | Also makes it much harder to copy or replace firmware by opening the device |

Flash encryption is permanent and has only been compiled, not run. Read
[Security](security.md#optional-hardening) first.

### Flash size

The example is for 8 MB, with 3 MB for each slot. For another size, change
`partitions.csv` and `CONFIG_ESPTOOLPY_FLASHSIZE_8MB`. Each slot must hold your whole
firmware, with room to grow. On 4 MB, two slots of about 1.9 MB fit if you leave out
`storage`. Only the 8 MB layout has been tested.

## Update server

Any HTTPS file server works, such as object storage or a normal web host. It must:

- answer with the file itself, because redirects are not followed;
- support TLS 1.2, with a certificate from a public CA or from the CA in `ca_cert_pem`;
- allow downloads without a login.

To keep test devices apart from customers, give them another `manifest_url`, for example
`.../beta/manifest.json`.

## Release an update

1. Raise the version and build.
2. Sign, starting with a few devices:

   ```sh
   test/idf.sh tools/release.py --build build/c61 --key signing_key.pem --base-url https://updates.example.com/demo-device/stable --out out --rollout 5
   ```

3. Upload the `.bin` first and `manifest.json` second.
4. Watch the first devices. Then raise `rollout` in `manifest.json` and upload it again.
   Allow about a day for each step, because that is how often devices check.

**To pause a release,** set `rollout` to 0. Devices that already have it keep it, and a
device that has already downloaded it still installs it. Do not delete `manifest.json` or
take the server down: devices on trial would go back to the old version.

**To undo a release,** publish the older code under a higher version number. Devices
never install a lower version.

## Log messages

| Message | Meaning |
|---|---|
| `check failed: ESP_ERR_HTTP_CONNECT` just after start | Normal. The network is not up yet, and the next check follows when it is |
| The example restarts again and again before it gets online | The Wi-Fi name or password is probably wrong |
| `offered 1.1.0: up to date` | Nothing to do |
| `offered 1.1.0: not in this rollout group yet` | Raise `rollout` to include this device |
| `offered 1.1.0: this version failed too often, ignoring it` | Fix the problem and release a higher version |
| `manifest not usable` | A field is missing or wrong, or the file is too large |
| `server answered HTTP 301` or `302` | The server redirects. Use the final address |
| `Failed to verify peer certificate` | The server's certificate is not from a trusted CA |
| `image rejected` | The signature or the file is wrong |
| `image version does not match the manifest or is not newer` | The `.bin` and `manifest.json` are from different releases |
| `self-test failed, rolling back` | The new version did not prove itself in time |
