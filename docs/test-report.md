# Test report, 21 December 2026

Toolchain: `espressif/idf:v5.5.7` (ESP-IDF v5.5.7). Repeat with `test/all.sh`.

## Result

| Check | Result |
|---|---|
| Firmware compiles for the ESP32-C61 | Pass, 0 warnings |
| Hardened build compiles for the ESP32-C61 | Pass, 0 warnings |
| Update decisions, host test with memory checks | 10,050 checks, 0 failed |
| C61 image: right key accepted, wrong key and changed byte refused | Pass |
| Emulator scenarios | 25 of 25 pass |

## Emulator scenarios

These run the real bootloader and firmware against a real HTTPS server.

| Scenario | What it shows |
|---|---|
| `good_update` | 1.0.0 updates to 1.1.0, confirms it, and keeps it after a power cycle |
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

A separate AI agent read all of the code and tried to break it. It found four serious
faults, all now fixed:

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
  test 1 in `design.md` checks this on the real chip.
- **The hardened build was compiled only.**
