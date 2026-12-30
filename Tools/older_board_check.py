#!/usr/bin/env python3
"""Check whether an older IQ2020 board works with the direct mode (documentation/older-boards.md).

Needs `port: 1234` in the iq2020 section of the ESPHome configuration.
Only sends read requests without an argument, one every 1.5 seconds, so it cannot switch anything.
Do you have a second pump or a blower? Switch it on at the panel, then run this again.

    python older_board_check.py <ip address of the ESP32> [port]
"""
import socket
import sys
import time

READS = [
    ("0100", "Version"), ("0101", "Status"), ("0105", "Ready light"), ("0B2F", "Set point and water"),
    ("0B11", "Heater outlet"), ("0B02", "Jets 1"), ("0B03", "Jets 2"), ("0B04", "Jets 3"), ("0B07", "Blower"),
    ("0B18", "Heater runtime"), ("0B19", "Jets 1 runtime"),
    ("0B1A", "Lifetime runtime"), ("0B2A", "Circulation pump runtime"),
]


def frame(data, dst=0x01, src=0x1F):
    body = bytes([dst, src, len(data), 0x40]) + data
    return b"\x1c" + body + bytes([(sum(body) & 0xFF) ^ 0xFF])


def replies(buffer, src):
    """Yield the data of every valid reply from the given address."""
    start = 0
    while (start := buffer.find(b"\x1c\x1f" + bytes([src]), start)) >= 0:
        end = start + 6 + (buffer[start + 3] if start + 3 < len(buffer) else 0)
        packet = buffer[start:end]
        if len(packet) == end - start and packet[4] == 0x80 and ((sum(packet[1:-1]) & 0xFF) ^ 0xFF) == packet[-1]:
            yield packet[5:-1]
        start += 1


def ask(sock, data, tries=3):
    """Return the reply to a request, b'refused' when the board answers 0001, or None."""
    refused = False
    for _ in range(tries):
        sock.sendall(frame(data))
        buffer, end = b"", time.monotonic() + 0.6
        while time.monotonic() < end:
            try:
                chunk = sock.recv(4096)
                if not chunk:
                    raise ConnectionError("The ESP32 closed the connection")
                buffer += chunk
            except socket.timeout:
                pass
            for reply in replies(buffer, 0x01):
                if reply[:2] == data[:2]:
                    return reply
                refused = refused or reply == b"\x00\x01"
        time.sleep(0.9)
    return b"refused" if refused else None


def explain(code, reply):
    value = reply[2:]
    if code == "0100" and len(value) >= 3:
        return f"v{value[0]}.{value[1]}{value[2]}" if value[0] < 0x20 else value.decode("ascii", "replace").strip("\0")
    if code == "0101" and len(value) == 5:
        names = [(0x01, "temperature lock"), (0x02, "spa lock"), (0x04, "jets"), (0x10, "clean cycle"), (0x20, "summer timer")]
        active = [name for bit, name in names if value[2] & bit] or ["nothing active"]
        return ", ".join(active) + ", heater " + ("on" if value[4] else "off")
    if code == "0105" and value:
        return "on" if value[0] & 1 else "off"
    if code in ("0B2F", "0B11"):
        text = value.decode("ascii", "replace")
        parts = [text[i:i + 4] for i in range(0, len(text), 4)]
        if all(len(p) == 4 and p[:3].strip().isdigit() and p[3] in "CF" for p in parts):
            return ", ".join(f"{int(p[:3]) / 10:.1f} C" if p[3] == "C" else f"{int(p[:3])} F" for p in parts)
        return repr(text)
    if code in ("0B02", "0B03", "0B04", "0B07") and value:
        return {0: "off", 1: "medium", 2: "full"}.get(value[0], "unknown")
    if len(value) == 4:
        seconds = int.from_bytes(value, "little")
        return f"{seconds} s = {seconds / 3600:.0f} hours"
    return ""


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    host, port = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 1234
    found = {}
    with socket.create_connection((host, port), timeout=5) as sock:
        sock.settimeout(0.1)
        print("| Request | Meaning | Reply | Decoded |\n|---|---|---|---|")
        status = ask(sock, bytes.fromhex("0256"))
        text = "refused" if status == b"refused" else "no reply" if status is None else f"{len(status)} bytes"
        print(f"| 0256 | Normal status request | {text} | |")
        for code, name in READS:
            reply = ask(sock, bytes.fromhex(code))
            if reply and reply != b"refused":
                found[code] = reply
                print(f"| {code} | {name} | `{reply[2:].hex().upper()}` | {explain(code, reply)} |")
            else:
                print(f"| {code} | {name} | {'refused' if reply else 'no reply'} | |")
            time.sleep(0.9)
    print()
    if status and status != b"refused":
        print("This board answers the normal status request. Use the normal configuration.")
    elif "0101" in found and "0B2F" in found:
        print("Looks good: this board should work with status_reads: true, see documentation/older-boards.md.")
    else:
        print("This board does not answer like the 2012 Sovereign. Please post this table in an issue.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
