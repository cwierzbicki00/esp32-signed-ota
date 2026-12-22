# Testing

Tested on 22 December 2026 with ESP-IDF v5.5.7, **in an emulator only**. It has not run on
a real ESP32-C61. [Limits of this evidence](#limits-of-this-evidence) explains what that
leaves open.

## Result

| Check | Result |
|---|---|
| Firmware compiles for the ESP32-C61 | Pass, 0 warnings |
| Hardened build compiles for the ESP32-C61 | Pass, 0 warnings |
| Update decisions, host test with memory checks | 10,050 checks, 0 failed |
| C61 image: right key accepted, wrong key and changed byte refused | Pass |
| Emulator scenarios | 26 of 26 pass |

## How the tests work

- **Emulator scenarios.** Each scenario starts Espressif's emulator with the same factory
  file a new board would get, on blank flash. It runs the real bootloader and firmware
  against a real HTTPS server. The script then causes a problem, such as a power cut, and
  checks the device's log.
- **Host tests.** The code that decides whether to update runs on a PC with thousands of
  inputs, including damaged manifests, with memory checks on.
- **ESP32-C61 checks.** The firmware is compiled and signed for the real chip, and the
  signature is checked on the PC.

## Demonstrations

These are real logs from the test runs, trimmed to the important lines. The number in
brackets is milliseconds since the device started. It goes back to a low number at each
restart. The emulator settings use shorter waits than the defaults.

### A normal update

The first check fails because the network is not up yet. The next one follows as soon as it
is.

```text
I (930)   app: demo-device 1.0.0
W (970)   signed_ota: check failed: ESP_ERR_HTTP_CONNECT
I (2550)  signed_ota: running 1.0.0, offered 1.1.0: install
I (2930)  signed_ota: downloading 1.1.0
I (5560)  secure_boot_v2_rsa: Signature verified successfully!
I (5710)  signed_ota: image verified
I (5710)  signed_ota: restarting into 1.1.0
I (5710)  app: outputs set to their safe state
I (523)   app: demo-device 1.1.0
I (533)   signed_ota: new firmware, self-test started
I (3973)  signed_ota: self-test passed, firmware confirmed
I (4353)  signed_ota: running 1.1.0, offered 1.1.0: up to date
```

### A bad release undoes itself, and the fixed one gets through

Version 1.2.0 has a built-in fault, so its self-test never passes. Version 1.3.0 is the
fix.

```text
I (6015)  signed_ota: restarting into 1.2.0
I (482)   app: demo-device 1.2.0
I (492)   signed_ota: new firmware, self-test started
W (492)   signed_ota: self-test: product check not passing yet
E (30502) signed_ota: self-test failed, rolling back
I (718)   app: demo-device 1.0.0
I (2498)  signed_ota: running 1.0.0, offered 1.3.0: install
I (5758)  signed_ota: restarting into 1.3.0
I (546)   app: demo-device 1.3.0
I (3986)  signed_ota: self-test passed, firmware confirmed
```

### An update signed with the wrong key

```text
I (2207)  signed_ota: running 1.0.0, offered 1.1.0: install
I (2557)  signed_ota: downloading 1.1.0
E (4777)  esp_image: Secure boot signature verification failed
E (4817)  signed_ota: image rejected
E (4817)  signed_ota: update failed: ESP_ERR_OTA_VALIDATE_FAILED
```

### Power cut halfway through the download

```text
I (2838)  signed_ota: downloading 1.1.0
          (power off, then on again)
I (353)   app: demo-device 1.0.0
I (2273)  signed_ota: downloading 1.1.0
I (5253)  signed_ota: restarting into 1.1.0
I (293)   app: demo-device 1.1.0
I (3683)  signed_ota: self-test passed, firmware confirmed
```

### A new version that gets stuck

```text
I (452)   app: demo-device 1.2.0
E (462)   app: built-in fault: block
E (50452) signed_ota: new firmware is stuck, resetting to roll back
I (242)   app: demo-device 1.0.0
```

### See them yourself

The first command builds everything, runs all tests and keeps the full logs. After that,
you can run a single scenario.

```sh
test/all.sh
test/run_e2e.sh good_update
cat build/e2e/good_update/serial.log
```

## All emulator scenarios

| Scenario | What it shows |
|---|---|
| `good_update` | 1.0.0 updates to 1.1.0, confirms it, and keeps it after a power cycle |
| `checks_when_network_connects` | The device checks as soon as it is online, not at the next retry |
| `unsigned_image` | Refused |
| `wrong_key` | Refused |
| `tampered_image` | One changed bit: refused |
| `bad_image_retry_limit` | A refused image is downloaded 3 times, then ignored |
| `wrong_product` | Signed image for another product: refused |
| `downgrade_replay` | Old signed image offered as a new version: refused |
| `security_version_replay` | Image below the fused security version: refused |
| `untrusted_server` | Server with an unknown certificate: refused, although it offers a good update |
| `server_goes_silent` | Download gives up after 30 seconds, then succeeds later |
| `download_too_slow` | Download that exceeds the time limit is stopped |
| `server_closes_early` | Same when the connection closes too soon |
| `failed_self_test` | Rolls back, then accepts the next, fixed release |
| `crash_on_start` | Rolls back each time, stops trying after 3 |
| `hang_on_start` | Endless loop: the watchdog resets it, then it rolls back |
| `blocked_on_start` | Endless wait: the guard timer resets it, then it rolls back |
| `no_server_after_update` | New firmware that cannot reach the server rolls back |
| `out_of_memory` | New firmware that uses up all memory rolls back |
| `old_image_damaged` | With no old version to return to, the device keeps running and takes the next release |
| `counter_not_saved` | With settings storage full, updates still work and a bad one is tried once |
| `power_cut_during_download` | Old firmware starts, update completes afterwards |
| `power_cut_before_confirm` | Rolls back |
| `waits_while_busy` | No download while the device is busy |
| `becomes_busy_during_download` | Restart waits until the device is idle |
| `rollout_zero` | Devices outside the rollout do nothing |

## Review

A separate AI agent read all of the code and tried to break it. It found five serious
faults, all now fixed:

- The first check ran before the network was up, and the next came only 15 minutes later.
  See `checks_when_network_connects`.
- A silent server stopped updates until the next restart. See `server_goes_silent`.
- A new release that got stuck was not rolled back. See `blocked_on_start`.
- The documented way to replace a leaked key did not work. The key is now described as
  permanent.
- A release that ran out of memory could be kept. See `out_of_memory`.

This was not a security audit by a person.

## Limits of this evidence

- **Nothing here ran on an ESP32-C61**, or on any real board.
- **The emulator has no ESP32-C61.** The scenarios run on its ESP32-C3, a related RISC-V
  chip, with the same `signed_ota` source. Wi-Fi is replaced by emulated Ethernet, and
  signatures use RSA because the C3 does not support ECDSA app signing. The C61's ECDSA
  signature was checked on a PC, not on the chip.
- **Every restart in the emulator is a power cycle.** With the emulator's own warm
  restart, some new images crashed before the application started. The same flash
  contents always started from power-on, so the emulator is the likely cause. Bench
  test 1 below checks this on the real chip.
- **The hardened build was compiled only.**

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
