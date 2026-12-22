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
> emulated ESP32-C3. Do the [bench tests](docs/testing.md#bench-tests-before-release)
> before you ship it.

## How it works

You sign each release on your own computer and upload it to a web server. The devices
fetch it from there and check the signature themselves.

```mermaid
flowchart LR
    subgraph you[Your computer]
        B[Build the firmware] --> S[Sign it with<br>your private key]
    end
    S -- upload --> W[(HTTPS file server:<br>firmware and manifest.json)]
    W -- download --> D1[Device]
    W -- download --> D2[Device]
    W -- download --> D3[Device]
```

The flash holds two copies of the firmware. An update goes into the unused copy, so the
working one is never overwritten.

```mermaid
flowchart LR
    A[Check the server<br>once a day] --> B[Download to<br>the unused slot]
    B --> C[Check the<br>signature]
    C --> D[Restart when<br>the device is idle]
    D --> E{Works, and reaches<br>the server?}
    E -- yes --> F[Keep it]
    E -- no --> G[Go back to the<br>old version]
```

This log from the emulator tests shows a bad release undoing itself (trimmed):

```text
I (6015)  signed_ota: restarting into 1.2.0
I (482)   app: demo-device 1.2.0
I (492)   signed_ota: new firmware, self-test started
E (30502) signed_ota: self-test failed, rolling back
I (718)   app: demo-device 1.0.0
```

## Will it fit my product?

| Question | What you need |
|---|---|
| How big is your firmware? | Up to 3 MB with the supplied layout for 8 MB of flash. The flash must hold two copies. [Other sizes](docs/setup.md#flash-size) are possible |
| Is the device online? | It needs internet access, for example through the customer's Wi-Fi |
| Can it lose power? | Yes. After an update it must stay on and online until the new version is confirmed, 5 minutes at most |
| What do your outputs do during a restart? | They need a resistor that holds them in a safe position. [Check your board](docs/operating-conditions.md#check-your-board) |
| Have you already shipped devices? | Each one needs one update over USB first, unless it already has this layout and signed firmware |
| Who keeps the signing key? | One named person, offline, with a backup. The key is permanent |

## What it costs

| Item | Cost |
|---|---|
| License | Free, also for commercial products |
| Parts on your board | None, if it has an ESP32-C61 with enough flash |
| Monthly fee for each device | None. You host the files yourself |
| File hosting | Often free. A device makes about 30 small requests a month, plus one download for each update. In December 2026, the free tier of Cloudflare R2 covered 10 million requests a month, enough for about 300,000 devices |
| Development board to try it | About $9 (ESP32-C61-DevKitC-1, December 2026) |

You also need a web address with an HTTPS certificate.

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

    /* ... connect to Wi-Fi ... */

    signed_ota_check_now(); /* each time the network connects */
}
```

The flash layout and several settings must be right in the first firmware you program.
[Setup](docs/setup.md#add-it-to-your-firmware) lists them.

## Guides

| Guide | What it covers |
|---|---|
| [How updates work](docs/how-it-works.md) | Each step, what happens when something fails, manifest, flash layout |
| [Setup](docs/setup.md) | Try the example, add it to your firmware, all options, server, releases, log messages |
| [Operating conditions](docs/operating-conditions.md) | Hardware, network and power needs, and limits |
| [Testing](docs/testing.md) | Real logs, all 26 scenarios, what is not proven, bench tests |
| [Security](docs/security.md) | What signing protects, the permanent key, flash encryption |

The component is in `components/signed_ota/` and the example in `example/`.
`tools/release.py` signs a build and writes the update files.

## Run the tests

Needs Docker and Python 3. The first run also downloads `espressif/idf:v5.5.7` (5.1 GB).

```sh
test/all.sh
```

## How it was made

The code, tests and documents were written with Claude Code, an AI coding tool. A separate
AI agent reviewed them. Nobody has done an independent security audit.

## License

[MIT](LICENSE). ESP-IDF, which this builds on, has its own license (Apache 2.0).
