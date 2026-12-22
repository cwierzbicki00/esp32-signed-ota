# How updates work

The flash holds two copies of the firmware, called slots. One is running. An update is
written to the other one, so the working firmware is never overwritten.

```mermaid
flowchart LR
    subgraph s1[1. Before]
        direction TB
        a1[Slot A: 1.0.0<br>running] ~~~ b1[Slot B:<br>not used yet]
    end
    subgraph s2[2. Download]
        direction TB
        a2[Slot A: 1.0.0<br>running] ~~~ b2[Slot B: 1.1.0<br>being written]
    end
    subgraph s3[3. Trial]
        direction TB
        a3[Slot A: 1.0.0<br>backup] ~~~ b3[Slot B: 1.1.0<br>running, on trial]
    end
    subgraph s4[4. Confirmed]
        direction TB
        a4[Slot A: 1.0.0<br>free for the next update] ~~~ b4[Slot B: 1.1.0<br>running]
    end
    s1 --> s2 --> s3 --> s4
```

If the trial fails, the device starts 1.0.0 from slot A again, and the next download
overwrites slot B. If it succeeds, the next update goes into slot A, and so on in turn.
Slot A is the partition `ota_0` and slot B is `ota_1`.

## From release to restart

```mermaid
flowchart TD
    A[Network connected, or a day has passed] --> B[Download manifest.json over HTTPS]
    B --> C{Newer version, right product,<br>in the rollout group?}
    C -- no --> Z[Keep running, check again in a day]
    C -- yes --> D{Device idle?}
    D -- no --> Y[Try again in 15 minutes]
    D -- yes --> E[Download into the unused slot]
    E --> F{Complete, and signed<br>with your key?}
    F -- no --> Y
    F -- yes --> G[Wait until the device is idle]
    G --> H[Restart into the new version, on trial]
```

1. The device checks when your code reports that the network is connected, then once a
   day. Each wait gets up to 10 percent
   random extra time, so a fleet does not reach the server all at once.
2. It continues only if the manifest is for this product, the version is higher, the
   device is in the rollout group, and this version has not used up its three attempts.
3. It asks your code whether the device is idle. If not, it tries again in 15 minutes.
4. It reads the header of the new image and stops if the product name, version or
   security version is wrong.
5. It writes the image to the unused slot. If the server is silent for 30 seconds, or
   the download takes over 30 minutes, it stops and tries again in 15 minutes.
6. ESP-IDF checks the hash and the signature. Only then is the new slot selected.
7. It waits until your code says the device is idle, then restarts.

All of these times can be changed. See [Setup](setup.md#timing-and-limits).

## The trial after the restart

A new version starts on trial. It has to prove itself before it is kept.

```mermaid
flowchart TD
    A[New version starts, on trial] --> B{Within 5 minutes: your self-test passes<br>and the update server answers?}
    B -- yes --> C[Confirmed and kept]
    B -- no --> D[Restart into the old version]
    A -- crash or power cut --> D
    A -- stuck --> E[Reset by the watchdog,<br>or by a timer after 7 minutes]
    E --> D
```

The new version must reach the update server because a release that breaks networking
could never be repaired remotely.

The restart that removes a bad release does not wait until the device is idle.

## What happens when something goes wrong

| Problem | Result |
|---|---|
| Server down, or no internet | The current version keeps running. Next try in 15 minutes |
| Connection lost during the download | The same. The next download starts from the beginning |
| Power cut during the download | The current version starts |
| Image unsigned, changed, or signed with another key | Refused. Counts as an attempt |
| Image for another product, or an older version | Refused after reading its header. Not counted as an attempt |
| New version crashes, gets stuck or runs out of memory | The old version returns. Counts as an attempt |
| New version cannot reach the server, or fails your self-test | The same |
| Power cut before the new version is confirmed | The same, even if the new version is good |
| Restart or power cut while it waits to become idle | The new version starts its trial at once |
| `manifest.json` missing or broken | No updates. A version on trial goes back to the old one |
| Three attempts used up | That version is ignored. A higher version is still accepted |
| Old version damaged, so there is nothing to return to | The new version keeps running and takes the next update |

[Testing](testing.md) shows real device logs for several of these.

## The manifest

```json
{
  "product": "demo-device",
  "version": "1.1.0",
  "url": "https://updates.example.com/demo-device/stable/demo-device-1.1.0.bin",
  "rollout": 100
}
```

`tools/release.py` writes this file.

| Field | Meaning | Limit |
|---|---|---|
| `product` | CMake project name of the firmware | 31 characters |
| `version` | `MAJOR.MINOR.PATCH` | 6 digits for each number |
| `url` | Address of the signed image | `https://`, 255 characters |
| `rollout` | Percent of devices that may install it | 0 to 100 |

The whole file can be up to 1,023 bytes. All four fields are required.

The rollout group depends on the device's MAC address and the version. Raising the
percentage adds devices and keeps the earlier ones. Each version starts with a different
group.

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
