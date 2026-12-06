"""Verify an idle TCP connection leaves AirPrint discovery responsive. Creates no job.

python tests/ipp/parallel_status.py ipp://gateway.local:631/ipp/print
"""
import http.client
import socket
import struct
import sys
import time
from urllib.parse import urlsplit


def attribute(tag, name, value):
    return bytes([tag]) + b"".join(struct.pack(">H", len(part)) + part for part in (name, value))


def check(uri):
    endpoint = urlsplit(uri)
    if endpoint.scheme != "ipp" or not endpoint.hostname:
        raise ValueError("Expected an ipp:// URI")
    port = endpoint.port or 631
    body = struct.pack(">BBHI", 2, 0, 11, 42) + b"\x01"
    body += attribute(0x47, b"attributes-charset", b"utf-8")
    body += attribute(0x48, b"attributes-natural-language", b"fr")
    body += attribute(0x45, b"printer-uri", uri.encode("ascii"))
    body += attribute(0x44, b"requested-attributes", b"printer-is-accepting-jobs") + b"\x03"
    with socket.create_connection((endpoint.hostname, port), timeout=3):
        # Give the first socket time to be accepted before querying on the second.
        time.sleep(0.3)
        client = http.client.HTTPConnection(endpoint.hostname, port, timeout=3)
        try:
            start = time.monotonic()
            client.request("POST", endpoint.path or "/", body, {"Content-Type": "application/ipp"})
            reply = client.getresponse()
            data = reply.read()
            if reply.status != 200 or len(data) < 9 or struct.unpack(">HI", data[2:8]) != (0, 42):
                raise RuntimeError(f"Unexpected Get-Printer-Attributes response (HTTP {reply.status})")
            print(f"Get-Printer-Attributes answered in {time.monotonic() - start:.2f} s with the first socket idle.")
        finally:
            client.close()


if __name__ == "__main__":
    check(sys.argv[1])
