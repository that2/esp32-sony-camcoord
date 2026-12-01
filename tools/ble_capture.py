#!/usr/bin/env python3
"""Capture one BLE connection to a device with a Nordic nRF Sniffer, no Wireshark GUI.

Uses Nordic's SnifferAPI (installed with the nRF Sniffer for Bluetooth LE Wireshark
plugin) to follow every connection to one device - e.g. the camera - and writes all
received packets to a pcap file that Wireshark / tshark can open.

Example (Adafruit Bluefruit LE Sniffer on /dev/ttyUSB1, Sony ZV-1F):
    python3 tools/ble_capture.py --address d8:10:68:18:f9:bc --out captures/xiao_fail.pcap

Stop with Ctrl+C (or --seconds). Close Wireshark first: only one program can use the
sniffer at a time.
"""
import argparse
import os
import sys
import time

DEFAULT_EXTCAP_DIR = os.path.expanduser("~/.local/lib/wireshark/extcap")


def parse_address(text, random_type):
    parts = text.replace("-", ":").split(":")
    if len(parts) != 6:
        raise argparse.ArgumentTypeError("address must look like d8:10:68:18:f9:bc")
    return [int(p, 16) for p in parts] + [1 if random_type else 0]


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--address", required=True, help="BLE address of the device to follow")
    ap.add_argument("--random", action="store_true", help="address is random (default public)")
    ap.add_argument("--out", required=True, help="output .pcap file")
    ap.add_argument("--port", help="sniffer serial port (default: auto-detect)")
    ap.add_argument("--seconds", type=float, default=0, help="stop after N seconds (0 = Ctrl+C)")
    ap.add_argument("--extcap-dir", default=DEFAULT_EXTCAP_DIR,
                    help="folder containing Nordic's SnifferAPI package")
    args = ap.parse_args()

    sys.path.insert(0, args.extcap_dir)
    try:
        from SnifferAPI import Sniffer, UART, Pcap
    except ImportError as e:
        sys.exit(f"Cannot import SnifferAPI from {args.extcap_dir}: {e}")

    target = parse_address(args.address, args.random)

    port = args.port
    if not port:
        ports = UART.find_sniffer()
        if not ports:
            sys.exit("No sniffer found. Is it plugged in, and is Wireshark closed?")
        port = ports[0]
    if not os.path.exists(port):
        sys.exit(f"{port} does not exist. Port names change when devices are re-plugged; "
                 "check with: ls -l /dev/serial/by-id/")
    rates = UART.find_sniffer_baudrates(port)
    if not rates:
        sys.exit(f"No sniffer answering on {port}.")
    print(f"Sniffer on {port} at {rates['default']} baud")

    out = open(args.out, "wb")
    out.write(Pcap.get_global_header())
    count = {"all": 0}

    def on_packet(notification):
        packet = notification.msg["packet"]
        out.write(Pcap.create_packet(bytes([packet.boardId] + packet.getList()), packet.time))
        out.flush()
        count["all"] += 1

    sniffer = Sniffer.Sniffer(port, rates["default"])
    sniffer.setSupportedProtocolVersion(3)
    sniffer.subscribe("NEW_BLE_PACKET", on_packet)
    sniffer.start()
    sniffer.scan()

    try:
        print(f"Looking for {args.address} ...")
        device = None
        deadline = time.time() + 60
        while device is None and time.time() < deadline:
            time.sleep(0.5)
            device = sniffer.getDevices().find(target)
        if device is None:
            sys.exit("Device not seen in 60 s. Is it powered on and advertising?")
        sniffer.follow(device)
        print(f"Following {device}.")
        print(">>> Now open the camera's pairing screen and reset the ESP32. "
              "Ctrl+C when done. <<<")

        start = time.time()
        was_connected = False
        last_report = 0
        while not args.seconds or time.time() - start < args.seconds:
            time.sleep(0.1)
            sniffer.getPackets()  # drain the API's internal queue
            if sniffer.inConnection != was_connected:
                was_connected = sniffer.inConnection
                print(f"[{time.time() - start:6.1f}s] "
                      f"{'CONNECTION started' if was_connected else 'connection ended'}")
            if time.time() - last_report >= 5:
                last_report = time.time()
                print(f"[{time.time() - start:6.1f}s] packets written: {count['all']}")
    except KeyboardInterrupt:
        pass
    finally:
        sniffer.doExit()
        out.close()
        print(f"Saved {count['all']} packets to {args.out}")


if __name__ == "__main__":
    main()
