# SPDX-License-Identifier: GPL-2.0-or-later
"""Preserve GNU partial-link semantics in a MSVC-compatible COFF object.

MSVC/LLD reject static symbols whose section is undefined. GNU partial links
leave these for discarded .modinfo/.discard metadata. Keep every symbol index,
code byte, existing data byte and relocation intact; reject referenced invalid
locals. Bind explicit .weak aliases and retain empty start/stop tables.
"""
from pathlib import Path
import struct
import sys

data = bytearray(Path(sys.argv[1]).read_bytes())
machine, count, _, symbols, symbol_count, optional, _ = struct.unpack_from("<HHIIIHH", data)
if machine != 0x8664 or symbols + symbol_count * 18 > len(data):
    raise SystemExit("Expected a bounded AMD64 COFF object")
references = set()
string_table = symbols + symbol_count * 18
entries = {}
aliases = {}
for section in range(count):
    header = 20 + optional + section * 40
    relocs = struct.unpack_from("<I", data, header + 24)[0]
    size = struct.unpack_from("<H", data, header + 32)[0]
    flags = struct.unpack_from("<I", data, header + 36)[0]
    start = 0
    if size == 65535 and flags & 0x1000000:
        size = struct.unpack_from("<I", data, relocs)[0]
        start = 1
    if relocs + size * 10 > len(data):
        raise SystemExit("COFF relocation table outside file")
    for relocation in range(start, size):
        references.add(struct.unpack_from("<I", data, relocs + relocation * 10 + 4)[0])
invalid = []
index = 0
while index < symbol_count:
    offset = symbols + index * 18
    name_bytes = data[offset:offset + 8]
    if name_bytes[:4] == b"\0" * 4:
        string_offset = struct.unpack_from("<I", name_bytes, 4)[0]
        end = data.find(b"\0", string_table + string_offset)
        if end < 0:
            raise SystemExit("COFF symbol name outside string table")
        name = data[string_table + string_offset:end].decode("utf-8", errors="strict")
    else:
        name = name_bytes.rstrip(b"\0").decode("utf-8", errors="strict")
    value, section, _, storage, aux = struct.unpack_from("<IhHBB", data, offset + 8)
    entries[index] = (name, value, section, storage)
    if (section > 0 or section == -1) and name.startswith("moco_kernel_.weak."):
        original = name.removeprefix("moco_kernel_.weak.").split(".", 1)[0]
        aliases.setdefault("moco_kernel_" + original, set()).add((value, section))
    if index + aux >= symbol_count:
        raise SystemExit("COFF auxiliary symbol outside table")
    if storage == 105 and aux:  # weak extern fallback symbol
        references.add(struct.unpack_from("<I", data, offset + 18)[0])
    if section == 0 and storage == 3:
        invalid.append(index)
    index += 1 + aux
if references.intersection(invalid):
    raise SystemExit("Referenced undefined static symbol: refusing to change executable semantics")
for index in invalid:
    struct.pack_into("<h", data, symbols + index * 18 + 12, -1)  # absolute, unused local metadata
resolved = 0
for index, (name, _, section, storage) in entries.items():
    if section == 0 and storage == 105 and name not in aliases:
        raise SystemExit(f"No explicit GNU fallback for weak symbol {name}")
    if section != 0 or storage not in (2, 105) or name not in aliases:
        continue
    candidates = aliases[name]
    if len(candidates) != 1:
        raise SystemExit(f"Ambiguous GNU weak alias for {name}: refusing to choose")
    value, target_section = next(iter(candidates))
    struct.pack_into("<Ih", data, symbols + index * 18 + 8, value, target_section)
    struct.pack_into("<H", data, symbols + index * 18 + 14, 0)
    data[symbols + index * 18 + 16] = 2
    resolved += 1
unused_externals = 0
for index, (_, _, section, storage) in entries.items():
    offset = symbols + index * 18
    current_section = struct.unpack_from("<h", data, offset + 12)[0]
    if section == 0 and current_section == 0 and storage == 2 and index not in references:
        struct.pack_into("<h", data, offset + 12, -1)
        data[offset + 16] = 3
        unused_externals += 1
anchors = 0
for section in range(count):
    header = 20 + optional + section * 40
    name = bytes(data[header:header + 8]).rstrip(b"\0").decode("ascii")
    if name.startswith("/"):
        position = string_table + int(name[1:])
        name = data[position:data.find(b"\0", position)].decode("ascii")
    if name not in ("__ex_table", "__modver"):
        continue
    size = struct.unpack_from("<I", data, header + 16)[0]
    if size:
        continue
    # Both real Linux boundary symbols must remain offset zero: the table
    # stays empty. The anchor merely prevents PE linkers dropping the section.
    boundaries = [entry for entry in entries.values()
                  if entry[0] in ("moco_kernel___start_" + name, "moco_kernel___stop_" + name)]
    if len(boundaries) != 2 or any(entry[1] or entry[2] != section + 1 for entry in boundaries):
        raise SystemExit(f"Unexpected nonempty boundary semantics for {name}")
    if struct.unpack_from("<H", data, header + 32)[0]:
        raise SystemExit("Empty table unexpectedly has relocations")
    data.extend(b"\0" * (-len(data) % 4))
    location = len(data)
    data.append(0)
    struct.pack_into("<II", data, header + 16, 1, location)
    flags = struct.unpack_from("<I", data, header + 36)[0]
    struct.pack_into("<I", data, header + 36, (flags | 0x40) & ~0x80)
    anchors += 1
destination = Path(sys.argv[2])
if not destination.exists() or destination.read_bytes() != data:
    destination.write_bytes(data)
print(f"Normalized {len(invalid)} unused metadata symbols, {unused_externals} unused externals; bound {resolved} GNU weak aliases; retained {anchors} empty tables with zero-length boundaries")
