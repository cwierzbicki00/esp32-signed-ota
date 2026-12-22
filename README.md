# esp32-signed-ota

Signed over-the-air updates with automatic rollback for the ESP32-C61, as one ESP-IDF
component. It needs only a plain HTTPS file server.

- **Signed:** the device refuses any image not signed with your key, even if the server
  is under someone else's control.
- **Undoes bad releases:** a new version that crashes, gets stuck, runs out of memory or
  cannot reach the server is replaced by the old one.
- **Survives power cuts** during the download, the restart and the first start.
- **Waits for your product:** it installs only when your code says the device is idle.
- **Staged rollout:** offer a release to 5 percent of devices first.

> **Status: tested in an emulator only.** It compiles for the ESP32-C61, but it has not
> run on a real one. The emulator does not support that chip, so the tests run on an
> emulated ESP32-C3. Do the [bench tests](docs/design.md#bench-tests-before-release)
> before you ship it.

| Path | What it is |
|---|---|
| `components/signed_ota/` | The component to copy into your firmware |
| `example/` | Demo app, flash layout and settings |
| `tools/release.py` | Signs a build, writes the update files and the factory image |
| `test/` | Build scripts, host tests, emulator tests |
| `docs/design.md` | How it works, security choices, how to add it, bench tests |
| `docs/test-report.md` | What was tested and what was not |

## Use it

```c
void app_main(void)
{
    signed_ota_boot_guard(); /* first line: resets a new release that gets stuck */

    /* ... nvs_flash_init(), esp_netif_init(), esp_event_loop_create_default() ... */

    const signed_ota_config_t ota = {
        .manifest_url = "https://updates.example.com/my-device/stable/manifest.json",
        .ready_to_install = device_is_idle,
        .self_test = sensors_answer,
        .before_restart = make_outputs_safe,
    };
    ESP_ERROR_CHECK(signed_ota_start(&ota)); /* before waiting for Wi-Fi */
}
```

The flash layout and several settings must be right in the first firmware you program.
[Adding it to your firmware](docs/design.md#adding-it-to-your-firmware) lists them.

## Run the tests

Needs Docker and Python 3. The first run also downloads `espressif/idf:v5.5.7` (5.1 GB).

```sh
test/all.sh
```

## Build and release

1. Create the signing key once. **It is permanent:** devices cannot be moved to another
   key by an update. Keep it offline, with a backup.

   ```sh
   test/idf.sh espsecure.py generate_signing_key --version 2 --scheme ecdsa256 signing_key.pem
   ```

2. For the demo app, put its Wi-Fi and server settings in `example/sdkconfig.local`. Git
   ignores this file.

   ```
   CONFIG_EXAMPLE_WIFI_SSID="my-wifi"
   CONFIG_EXAMPLE_WIFI_PASSWORD="my-password"
   CONFIG_DEMO_MANIFEST_URL="https://updates.example.com/demo-device/stable/manifest.json"
   ```

   Update files are signed, not encrypted. Anyone who can download the demo image can
   read this password in it, so use a test network.

3. Build. Raise the version for every release.

   ```sh
   test/idf.sh test/build.sh c61 esp32c61 1.0.0
   ```

4. Sign.

   ```sh
   test/idf.sh tools/release.py --build build/c61 --key signing_key.pem --base-url https://updates.example.com/demo-device/stable --out out
   ```

5. Program new boards over USB with the factory file. Do not use `idf.py flash`: it
   installs an unsigned app, which restarts in a loop. This needs `pip install esptool`
   on the PC that the board is connected to.

   ```sh
   python3 -m esptool --chip esp32c61 write_flash 0x0 out/demo-device-1.0.0-factory.bin
   ```

6. For an update, upload the `.bin` first and `manifest.json` second. Start with
   `--rollout 5`, then upload the manifest again with a higher number. The server must
   answer directly: redirects are not followed.

## How it was made

The code, tests and documents were written with Claude Code, an AI coding tool. A separate
AI agent reviewed them. Nobody has done an independent security audit.

## License

Copyright 2026 Christian Wierzbicki. [Apache 2.0](LICENSE), the same license as ESP-IDF.
