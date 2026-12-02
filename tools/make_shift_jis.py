#!/usr/bin/env python3
"""Writes virtualboy/src/core/shift_jis_table.inc: the two-byte characters of Shift-JIS
(Windows' code page 932, as the cartridges' headers have them) as Unicode, one row of 189
(trail bytes 0x40-0xFC) for each lead byte 0x81-0x9F and 0xE0-0xFC; 0 where there is none."""
import os

leads = list(range(0x81, 0xA0)) + list(range(0xE0, 0xFD))
rows = []
for lead in leads:
    row = []
    for trail in range(0x40, 0xFD):
        try:
            ch = bytes([lead, trail]).decode('cp932')
            row.append(ord(ch) if len(ch) == 1 and ord(ch) <= 0xFFFF else 0)
        except UnicodeDecodeError:
            row.append(0)
    rows.append(row)
out = os.path.join(os.path.dirname(__file__), '..', 'virtualboy', 'src', 'core', 'shift_jis_table.inc')
with open(out, 'w', newline='\n') as f:
    f.write('// Made by tools/make_shift_jis.py: Shift-JIS (code page 932) as Unicode.\n')
    for lead, row in zip(leads, rows):
        f.write('// 0x%02X\n' % lead)
        for i in range(0, len(row), 16):
            f.write(','.join('0x%04X' % v for v in row[i:i + 16]) + ',\n')
