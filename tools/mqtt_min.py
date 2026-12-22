"""A tiny MQTT 3.1.1 publisher (stdlib only): CONNECT with user/password and a last-will,
PUBLISH QoS 0, keepalive pings. Enough for the SDR bridge; not a general client."""
import socket
import struct
import threading
import time


def _s(text: str) -> bytes:
    b = text.encode()
    return struct.pack(">H", len(b)) + b


def _remaining(n: int) -> bytes:
    out = bytearray()
    while True:
        d = n % 128
        n //= 128
        out.append(d | (0x80 if n else 0))
        if not n:
            return bytes(out)


class Publisher:
    def __init__(self, host, port=1883, user=None, password=None, client_id="diesel-combo-bridge",
                 will_topic=None, will_payload="offline", keepalive=30):
        self.keepalive = keepalive
        self.sock = socket.create_connection((host, port), timeout=10)
        flags = 0x02  # clean session
        payload = _s(client_id)
        if will_topic:
            flags |= 0x04 | 0x20  # will, will retain
            payload += _s(will_topic) + _s(will_payload)
        if user:
            flags |= 0x80
            payload += _s(user)
            if password:
                flags |= 0x40
                payload += _s(password)
        var = _s("MQTT") + bytes([4, flags]) + struct.pack(">H", keepalive)
        body = var + payload
        self.sock.sendall(bytes([0x10]) + _remaining(len(body)) + body)
        ack = self.sock.recv(4)
        if len(ack) < 4 or ack[0] != 0x20 or ack[3] != 0:
            raise ConnectionError(f"MQTT connect refused: {ack!r}")
        self.lock = threading.Lock()
        self.alive = True
        threading.Thread(target=self._ping, daemon=True).start()

    def _ping(self):
        while self.alive:
            time.sleep(self.keepalive / 2)
            try:
                with self.lock:
                    self.sock.sendall(b"\xc0\x00")
                self.sock.settimeout(0.2)
                try:
                    self.sock.recv(16)
                except OSError:
                    pass
            except OSError:
                self.alive = False

    def publish(self, topic, payload, retain=False):
        if isinstance(payload, str):
            payload = payload.encode()
        body = _s(topic) + payload
        with self.lock:
            self.sock.sendall(bytes([0x30 | (1 if retain else 0)]) + _remaining(len(body)) + body)

    def close(self):
        self.alive = False
        try:
            self.sock.sendall(b"\xe0\x00")
            self.sock.close()
        except OSError:
            pass
