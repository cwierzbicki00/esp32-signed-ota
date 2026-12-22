#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""End-to-end OTA tests: real bootloader and firmware in Espressif's QEMU (ESP32-C3),
real HTTPS server. Runs one scenario per call, inside the toolchain image.
"""
import http.server
import json
import os
import re
import shutil
import ssl
import subprocess
import sys
import threading
import time
from pathlib import Path

BUILD = Path("/work/build")
KEYS = BUILD / "keys"
RELEASES = BUILD / "releases"

# QEMU's ESP32-C3 sometimes runs stale flash contents after a warm reset and crashes
# before app_main. So each reset ends the emulator and starts it again with the same
# flash and fuses, like a power cycle. E2E_WARM=1 keeps QEMU's own reset instead.
COLD = os.environ.get("E2E_WARM") != "1"


class Server:
    def __init__(self, cert="ca-server"):
        self.manifest = b"{}"
        self.image = b""
        self.chunk_delay = 0.0
        self.stall_after = None  # bytes of the image after which the server goes silent
        self.close_after = None  # bytes of the image after which it closes the connection
        self.manifest_status = 200
        self.sent = 0
        self.image_requests = 0
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                is_image = self.path != "/manifest.json"
                body = outer.image if is_image else outer.manifest
                self.send_response(200 if is_image else outer.manifest_status)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                if is_image:
                    outer.image_requests += 1
                    outer.sent = 0
                try:
                    for i in range(0, len(body), 16384):
                        if is_image and outer.stall_after is not None and i >= outer.stall_after:
                            time.sleep(600)
                        if is_image and outer.close_after is not None and i >= outer.close_after:
                            self.connection.unwrap()  # clean TLS close, too early
                            return
                        self.wfile.write(body[i:i + 16384])
                        if is_image:
                            outer.sent += 16384
                            time.sleep(outer.chunk_delay)
                except OSError:
                    pass  # device was switched off

            def log_message(self, *args):
                pass

        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(KEYS / f"{cert}.pem", KEYS / f"{cert}.key.pem")
        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 8443), Handler)
        self.httpd.socket = context.wrap_socket(self.httpd.socket, server_side=True, do_handshake_on_connect=False)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def offer(self, release, **changes):
        """Serve a release directory made by tools/release.py."""
        folder = RELEASES / release
        manifest = json.loads((folder / "manifest.json").read_text())
        self.image = (folder / manifest["url"].rsplit("/", 1)[1]).read_bytes()
        manifest.update(changes)
        self.manifest = json.dumps(manifest).encode()


class Device:
    def __init__(self, name, firmware="base"):
        self.dir = BUILD / "e2e" / name
        shutil.rmtree(self.dir, ignore_errors=True)
        self.dir.mkdir(parents=True)
        self.log = self.dir / "serial.log"
        self.seen = 0
        self.process = None
        self.watchdog_off = "true"
        # The same factory file a new board would be programmed with, on 8 MB of blank flash.
        factory = next((RELEASES / firmware).glob("*-factory.bin")).read_bytes()
        (self.dir / "flash.bin").write_bytes(factory.ljust(8 << 20, b"\xff"))
        sys.path.insert(0, "/opt/esp/idf/tools")
        from idf_py_actions.qemu_ext import QEMU_TARGETS
        (self.dir / "efuse.bin").write_bytes(QEMU_TARGETS["esp32c3"].default_efuse)

    def power_on(self):
        self.output = self.log.open("ab")
        self.process = subprocess.Popen(
            ["qemu-system-riscv32", "-nographic", "-M", "esp32c3",
             "-drive", f"file={self.dir}/flash.bin,if=mtd,format=raw",
             "-drive", f"file={self.dir}/efuse.bin,if=none,format=raw,id=efuse",
             "-global", "driver=nvram.esp32c3.efuse,property=drive,value=efuse",
             # Espressif's own launcher turns the watchdog off. The hang test needs it.
             "-global", f"driver=timer.esp32c3.timg,property=wdt_disable,value={self.watchdog_off}",
             "-nic", "user,model=open_eth", *(["-no-reboot"] if COLD else [])],
            stdin=subprocess.DEVNULL, stdout=self.output, stderr=subprocess.STDOUT)

    def power_off(self):
        self.process.kill()
        self.process.wait()
        self.output.close()

    def text(self):
        return self.log.read_text(errors="replace")

    def expect(self, pattern, timeout=60):
        """Wait for new output that matches. Later calls only look further on."""
        end = time.time() + timeout
        while time.time() < end:
            match = re.search(pattern, self.text()[self.seen:])
            if match:
                self.seen += match.end()
                return
            if self.process.poll() is not None:
                if not COLD:
                    break
                self.output.close()
                self.power_on()
            time.sleep(0.1)
        raise AssertionError(f"did not see: {pattern}")

    def never(self, pattern):
        assert not re.search(pattern, self.text()), f"should not have seen: {pattern}"


RUNNING = r"app: demo-device {}\n"


def booted(version):
    return RUNNING.format(re.escape(version)).replace(r"\n", "")


def good_update(server, device):
    server.offer("good")
    device.power_on()
    device.expect(booted("1.0.0"))
    device.expect("offered 1.1.0: install")
    device.expect("image verified")
    device.expect("outputs set to their safe state")
    device.expect(booted("1.1.0"))
    device.expect("self-test passed, firmware confirmed")
    device.expect("offered 1.1.0: up to date")
    device.power_off()
    device.power_on()  # must stay on the new version after a power cycle
    device.expect(booted("1.1.0"))
    device.expect("offered 1.1.0: up to date")
    assert server.image_requests == 1


def checks_when_network_connects(server, device):
    """The first check fails because there is no network yet. The next must not wait 900 s."""
    server.offer("good")
    device.power_on()
    device.expect("check failed: ESP_ERR_HTTP_CONNECT")
    device.expect("offered 1.1.0: install", 30)
    device.expect("firmware confirmed")


def rejected(server, device, reason):
    device.power_on()
    device.expect(booted("1.0.0"))
    device.expect(reason)
    device.expect("update failed")
    device.power_off()
    device.power_on()
    device.expect(booted("1.0.0"))
    device.never("restarting into")


def unsigned_image(server, device):
    server.offer("good")
    server.image = (BUILD / "good/demo-device.bin").read_bytes()
    rejected(server, device, "image rejected")


def wrong_key(server, device):
    server.offer("good-wrong-key")
    rejected(server, device, "image rejected")


def tampered_image(server, device):
    server.offer("good")
    image = bytearray(server.image)
    image[len(image) // 2] ^= 1
    server.image = bytes(image)
    rejected(server, device, "image rejected")


def bad_image_retry_limit(server, device):
    server.offer("good-wrong-key")
    device.power_on()
    device.expect("failed too often, ignoring it", 100)
    assert server.image_requests == 3, server.image_requests


def wrong_product(server, device):
    server.offer("other-product", product="demo-device")
    rejected(server, device, "image is for another product")


def downgrade_replay(server, device):
    server.offer("old", version="1.5.0")  # genuine signed 0.9.0, manifest lies
    rejected(server, device, "version does not match the manifest or is not newer")


def security_version_replay(server, device):
    server.offer("sv1")
    device.power_on()
    device.expect(booted("1.1.0"))
    device.expect("firmware confirmed")
    server.offer("late")  # genuine, newer number, but lower security version
    device.expect("offered 1.3.0: install")
    device.expect("security version is too old|secure version")
    device.expect("update failed")
    device.never("restarting into 1.3.0")


def untrusted_server(server, device):
    server.offer("good")
    device.power_on()
    device.expect(booted("1.0.0"))
    device.expect("Failed to verify peer certificate")
    device.expect("check failed")
    device.expect("Failed to verify peer certificate")
    device.never("offered")


def interrupted(server, device, setting):
    server.offer("good")
    device.power_on()
    for after in (0, len(server.image) // 2):
        setattr(server, setting, after)
        device.expect("offered 1.1.0: install")
        device.expect("update failed", 90)
    setattr(server, setting, None)
    device.expect(booted("1.1.0"))
    device.expect("firmware confirmed")


def server_goes_silent(server, device):
    interrupted(server, device, "stall_after")


def download_too_slow(server, device):
    server.offer("good")
    server.chunk_delay = 2  # steady, but would take longer than the 60 s limit
    device.power_on()
    device.expect("downloading 1.1.0")
    device.expect("update failed: ESP_ERR_TIMEOUT", 90)


def server_closes_early(server, device):
    interrupted(server, device, "close_after")


def fault(server, device, release, evidence, timeout=60):
    server.offer(release)
    device.power_on()
    device.expect("restarting into 1.2.0")
    device.expect(booted("1.2.0"))
    device.expect(evidence, timeout)
    device.expect(booted("1.0.0"), 90)


def failed_self_test(server, device):
    fault(server, device, "fault-selftest", "self-test failed, rolling back")
    server.offer("late")  # the fixed release still gets through
    device.expect(booted("1.3.0"))
    device.expect("firmware confirmed")


def out_of_memory(server, device):
    """The old image is fine, but the new firmware has no memory left to verify it."""
    device.watchdog_off = "false"
    fault(server, device, "fault-leak", "bytes of memory left[^$]*self-test failed, rolling back", 90)
    device.never("keeping this one")


def crash_on_start(server, device):
    fault(server, device, "fault-crash", "built-in fault: crash")
    device.expect("restarting into 1.2.0")
    device.expect(booted("1.0.0"))
    device.expect("restarting into 1.2.0")
    device.expect(booted("1.0.0"))
    device.expect("failed too often, ignoring it")


def hang_on_start(server, device):
    device.watchdog_off = "false"
    fault(server, device, "fault-hang", "built-in fault: hang[^$]*task_wdt: Task watchdog got triggered")


def blocked_on_start(server, device):
    fault(server, device, "fault-block", "built-in fault: block[^$]*new firmware is stuck", 150)


def no_server_after_update(server, device):
    server.offer("good")
    device.power_on()
    device.expect("image verified")
    server.manifest_status = 503
    device.expect(booted("1.1.0"))
    device.expect("update server not reached yet")
    device.expect("self-test failed, rolling back")
    device.expect(booted("1.0.0"))


def old_image_damaged(server, device):
    server.offer("fault-selftest")
    device.power_on()
    device.expect("restarting into 1.2.0")
    device.process.wait(20)
    with (device.dir / "flash.bin").open("r+b") as flash:
        flash.seek(0x20000)  # ota_0, where the factory image is
        flash.write(bytes(4096))
    device.expect(booted("1.2.0"))
    device.expect("no earlier firmware to roll back to")
    server.offer("late")
    device.expect(booted("1.3.0"))
    device.expect("self-test started")  # the next update still gets its trial
    device.expect("firmware confirmed")


def counter_not_saved(server, device):
    server.offer("fault-selftest")
    device.power_on()
    device.expect("settings storage filled")
    device.expect("could not save the attempt count")
    device.expect(booted("1.2.0"))
    device.expect("self-test failed, rolling back")
    device.expect(booted("1.0.0"))
    device.expect("failed too often, ignoring it")  # no counter, but still no loop
    assert server.image_requests == 1


def power_cut_during_download(server, device):
    server.offer("good")
    server.chunk_delay = 0.1
    device.power_on()
    device.expect("downloading 1.1.0")
    while server.sent < len(server.image) // 2:
        time.sleep(0.05)
    device.power_off()
    server.chunk_delay = 0
    device.power_on()
    device.expect(booted("1.0.0"))
    device.expect(booted("1.1.0"))
    device.expect("firmware confirmed")


def power_cut_before_confirm(server, device):
    server.offer("fault-selftest")
    device.power_on()
    device.expect(booted("1.2.0"))
    device.expect("self-test started")
    device.power_off()
    device.power_on()
    device.expect(booted("1.0.0"))


def waits_while_busy(server, device):
    server.offer("good")
    device.power_on()
    device.expect("device is busy, update postponed")
    assert server.image_requests == 0
    device.expect(booted("1.1.0"), 90)


def becomes_busy_during_download(server, device):
    server.offer("good")
    server.chunk_delay = 0.7  # the download outlasts the start of the busy time at 25 s
    device.power_on()
    device.expect("downloading 1.1.0", 25)
    device.expect("image verified", 90)
    device.expect("waiting for the device to be idle")
    device.expect("outputs set to their safe state")
    device.expect(booted("1.1.0"))


def rollout_zero(server, device):
    server.offer("good", rollout=0)
    device.power_on()
    device.expect("not in this rollout group yet")
    device.expect("not in this rollout group yet")
    assert server.image_requests == 0


# Slowest first, so a parallel run does not end by waiting for one of them.
SCENARIOS = {f.__name__: f for f in (
    download_too_slow, server_goes_silent, old_image_damaged, blocked_on_start, out_of_memory,
    becomes_busy_during_download, no_server_after_update,
    failed_self_test, counter_not_saved, waits_while_busy, hang_on_start, crash_on_start,
    power_cut_before_confirm, server_closes_early, security_version_replay, bad_image_retry_limit,
    good_update, checks_when_network_connects, power_cut_during_download, unsigned_image, wrong_key, tampered_image, wrong_product,
    downgrade_replay, untrusted_server, rollout_zero)}

FIRST_FIRMWARE = {
    "waits_while_busy": "busy",
    "becomes_busy_during_download": "busy-later",
    "counter_not_saved": "nvs-full",
    "download_too_slow": "short-limit",
    "checks_when_network_connects": "slow-retry",
}


def main():
    name = sys.argv[1]
    if name == "--list":
        print("\n".join(SCENARIOS))
        return
    server = Server("other-ca-server" if name == "untrusted_server" else "ca-server")
    device = Device(name, FIRST_FIRMWARE.get(name, "base"))
    start = time.time()
    try:
        SCENARIOS[name](server, device)
        result = "PASS"
    except AssertionError as error:
        result = f"FAIL {error}"
    if device.process and device.process.poll() is None:
        device.power_off()
    line = f"{name}: {result} ({time.time() - start:.0f} s)"
    (device.dir / "result.txt").write_text(line + "\n")
    print(line)
    sys.exit(result != "PASS")


if __name__ == "__main__":
    main()
