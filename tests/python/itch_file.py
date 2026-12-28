"""Writes small ITCH files, so the Python tests need no market data."""

import random
import struct

OPEN, CLOSE = 34_200 * 10**9, 57_600 * 10**9  # 9:30 and 16:00


class ItchFile:
    """One stock, TEST. Prices are in 1/10000 dollar."""

    def __init__(self):
        self.data = bytearray()
        self._message(0, "R", struct.pack(">8s20x", b"TEST    "))

    def _message(self, time, kind, body=b""):
        header = struct.pack(">cHH", kind.encode(), 1, 0) + time.to_bytes(6, "big")
        self.data += struct.pack(">H", len(header) + len(body)) + header + body
        return self

    def system(self, time, code):
        return self._message(time, "S", code.encode())

    def add(self, time, order, side, price, qty):
        body = struct.pack(">QcI8sI", order, side.encode(), qty, b"TEST    ", price)
        return self._message(time, "A", body)

    def execute(self, time, order, qty):
        return self._message(time, "E", struct.pack(">QIQ", order, qty, 0))

    def delete(self, time, order):
        return self._message(time, "D", struct.pack(">Q", order))

    def write(self, path):
        path.write_bytes(self.data)
        return path


def random_day(path, seed=1, steps=20_000):
    """A price that wanders around $10, with orders arriving, trading and leaving."""
    rng = random.Random(seed)
    file = ItchFile().system(OPEN, "Q")
    live = {}  # Order: (side, price)
    mid = 100_000
    gap = (CLOSE - OPEN) // (steps + 1)
    for step in range(1, steps + 1):
        now = OPEN + step * gap
        if rng.random() < 0.02:
            mid += rng.choice([-100, 100])
        crossing = [i for i, (side, p) in live.items() if (p >= mid if side == "B" else p <= mid)]
        if crossing:  # The market has moved through these.
            file.execute(now, crossing[0], 100)
            del live[crossing[0]]
        elif len(live) < 20 or rng.random() < 0.5:
            side = rng.choice("BS")
            away = 100 * rng.randint(1, 5)
            price = mid - away if side == "B" else mid + away
            file.add(now, step, side, price, 100)
            live[step] = (side, price)
        else:
            order = rng.choice(list(live))
            side, price = live.pop(order)
            best = (max if side == "B" else min)(
                p for s, p in [*live.values(), (side, price)] if s == side
            )
            first = min([order] + [i for i, o in live.items() if o == (side, price)])
            if price == best and first == order:
                file.execute(now, order, 100)
            else:
                file.delete(now, order)
    return file.system(CLOSE, "M").write(path)
