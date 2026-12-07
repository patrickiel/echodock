#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Patrick Demichiel
"""Check an Echo Park SPI flash image and write its DSP program as a .p24 file.

Layout: u16 BE length (bytes from offset 3 to the end of the data), u8 checksum
(sum of those bytes mod 256), 4 ASCII version bytes, then packed 24-bit BE DSP
words loaded at P:0. The rest of the chip is 0xFF.
"""
import hashlib
import sys

src, dst = sys.argv[1], sys.argv[2]
d = open(src, "rb").read()
n = int.from_bytes(d[0:2], "big")
body = d[3 : 3 + n]
ok = sum(body) & 0xFF == d[2]
words = (n - 4) // 3
print(f"sha256   {hashlib.sha256(d).hexdigest()}")
print(f"length   {n} bytes, checksum {d[2]:02X} {'ok' if ok else 'BAD'}")
print(f"version  {d[3:7].decode('ascii', 'replace')}")
print(f"program  {words} words at P:0..P:${words - 1:X}")
open(dst, "wb").write(d[7 : 7 + 3 * words])
sys.exit(0 if ok else 1)
