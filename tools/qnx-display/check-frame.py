#!/usr/bin/env python3
"""Compare a console screenshot with the picture posted by guest/screen_test.c."""
import sys

W, H = 1024, 480
COLORS = [bytes.fromhex(c) for c in ("c16231", "4394d5", "982d45", "5ca926")]
rows = []
for y in range(H):
    if y < 8 or y >= H - 8:
        rows.append(b"\xff" * (W * 3))
    else:
        left, right = COLORS[2 * (y >= H // 2):][:2]
        rows.append(b"\xff" * 24 + left * (W // 2 - 8) + right * (W // 2 - 8) + b"\xff" * 24)
expected = b"P6\n1024 480\n255\n" + b"".join(rows)
actual = open(sys.argv[1], "rb").read()
wrong = sum(a != b for a, b in zip(actual, expected)) if len(actual) == len(expected) else -1
print("frame matches" if wrong == 0 else f"frame differs ({wrong} bytes)")
sys.exit(wrong != 0)
