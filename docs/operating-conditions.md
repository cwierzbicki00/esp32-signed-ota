# Operating conditions

What the device needs for updates to work, and where the limits are. Values marked
"datasheet" come from Espressif, not from tests of this library.

## Hardware

| Condition | Value |
|---|---|
| Chip | ESP32-C61. The tests ran on an emulated ESP32-C3 |
| Flash | 8 MB as supplied. [Other sizes](setup.md#flash-size) need another layout |
| Largest firmware | 3 MB with the supplied layout |
| Size of this library | 4.8 KB of flash and 1 KB of RAM, plus an 8 KB task stack |
| Memory for the HTTPS connection | Extra, while a check or download runs. Not measured |
| Supply | 3.0 to 3.6 V, able to deliver at least 0.5 A (datasheet) |
| Temperature | -40 to 85 °C, or to 105 °C, depending on the module variant (datasheet) |

The library size does not include the ESP-IDF parts it uses, such as TLS. Many Wi-Fi
products contain those already.

### Check your board

- Every restart resets the output pins. Fit a resistor that holds each critical output
  in its safe position.
- Do not put a large capacitor on the boot-mode pin (GPIO9 on the ESP32-C61). Espressif
  warns that the chip may then start in download mode.

## Network

| Condition | Value |
|---|---|
| Connection | Any that gives ESP-IDF internet access. The example uses Wi-Fi, and the tests used emulated Ethernet |
| Access | DNS, and outgoing HTTPS to your server |
| Lowest average speed | About 0.7 KB/s for the 1.2 MB example, or 1.8 KB/s for a full 3 MB slot |
| Longest silence during a download | 30 seconds |
| Data used | One small manifest at each connection and each day, plus the full image for each download. After a failure, one more try every 15 minutes |
| Clock | Not needed |

These do not work: networks with a login page, proxies, and servers that redirect. A
download that stops starts again from the beginning.

## Power

- The design allows a power cut at any time. The emulator tests cut power during a
  download and during the trial of a new version. More points need testing on real boards.
- **A new version must stay powered and online until it is confirmed.** That usually takes
  a few seconds after it gets online, and 5 minutes at most. If the device is switched off
  sooner, it goes back to the old version and tries again.
- **After three such attempts, the device ignores that version.** If your users often
  switch the device off soon after it starts, raise `CONFIG_SIGNED_OTA_MAX_ATTEMPTS`.
- On battery, let `ready_to_install` return false when the charge is low.
- Deep sleep was not tested. Waking up is a restart, so a device that sleeps before a new
  version is confirmed goes back to the old one.

## While an update runs

- **Download:** your firmware keeps running, but writing flash briefly stops code that
  runs from flash. Work that needs exact timing can be disturbed. Return false from
  `ready_to_install` before such work. It is not asked again while a download is running.
- **Restart:** the device stops for the length of a normal start.
- **Bad release:** the restart back to the old version can come at any time in the first
  7 minutes, without asking `ready_to_install`.

## Not supported

- Updating the bootloader or the flash layout.
- Downloading only the changed parts of the firmware.
- Updating other chips on the board.
- Reporting back. The device does not tell the server which version it runs.
