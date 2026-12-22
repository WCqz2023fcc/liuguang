#!/usr/bin/env python3
"""Verify that every local-DLL import of a Windows package is exported.

This catches packaging mistakes such as the compiler runtime being replaced by
an older Qt SDK copy. Windows fails at process load time when an executable
imports a symbol that the deployed DLL does not export; Wine does not always
enforce that check, so this static check is part of the Windows packaging step.
"""

import struct
import sys
from pathlib import Path


class PEImage:
    def __init__(self, path: Path):
        self.path = path
        self.data = path.read_bytes()
        self.is_pe32 = True
        self.data_dirs = []
        self.sections = []
        self._parse_headers()

    def _u16(self, offset):
        return struct.unpack_from("<H", self.data, offset)[0]

    def _u32(self, offset):
        return struct.unpack_from("<I", self.data, offset)[0]

    def _u64(self, offset):
        return struct.unpack_from("<Q", self.data, offset)[0]

    def _parse_headers(self):
        if len(self.data) < 64 or self.data[:2] != b"MZ":
            raise ValueError("not an MZ executable")
        pe_offset = self._u32(0x3C)
        if self.data[pe_offset : pe_offset + 4] != b"PE\0\0":
            raise ValueError("missing PE signature")
        coff = pe_offset + 4
        section_count = self._u16(coff + 2)
        optional_size = self._u16(coff + 16)
        optional = coff + 20
        magic = self._u16(optional)
        if magic == 0x10B:
            self.is_pe32 = True
            data_dirs_offset = optional + 96
        elif magic == 0x20B:
            self.is_pe32 = False
            data_dirs_offset = optional + 112
        else:
            raise ValueError("unsupported optional header magic")
        directory_count = self._u32(data_dirs_offset - 4)
        for index in range(min(directory_count, 16)):
            rva, size = struct.unpack_from(
                "<II", self.data, data_dirs_offset + index * 8
            )
            self.data_dirs.append((rva, size))
        sections_offset = optional + optional_size
        for index in range(section_count):
            entry = sections_offset + index * 40
            virtual_size, virtual_address, raw_size, raw_pointer = struct.unpack_from(
                "<IIII", self.data, entry + 8
            )
            self.sections.append(
                (virtual_address, max(virtual_size, raw_size), raw_pointer, raw_size)
            )

    def rva_to_offset(self, rva):
        for virtual_address, size, raw_pointer, raw_size in self.sections:
            if virtual_address <= rva < virtual_address + size:
                offset = raw_pointer + (rva - virtual_address)
                if offset < len(self.data):
                    return offset
        return None

    def read_c_string(self, rva):
        offset = self.rva_to_offset(rva)
        if offset is None:
            return ""
        end = self.data.find(b"\0", offset)
        if end < 0:
            return ""
        return self.data[offset:end].decode("latin1", errors="replace")

    def exports(self):
        if len(self.data_dirs) < 1:
            return set()
        directory_rva, _ = self.data_dirs[0]
        if directory_rva == 0:
            return set()
        offset = self.rva_to_offset(directory_rva)
        if offset is None or offset + 40 > len(self.data):
            return set()
        name_count = self._u32(offset + 24)
        names_rva = self._u32(offset + 32)
        names_offset = self.rva_to_offset(names_rva)
        if names_offset is None:
            return set()
        result = set()
        for index in range(name_count):
            entry = names_offset + index * 4
            if entry + 4 > len(self.data):
                break
            name = self.read_c_string(self._u32(entry))
            if name:
                result.add(name)
        return result

    def imports(self):
        if len(self.data_dirs) < 2:
            return {}
        directory_rva, _ = self.data_dirs[1]
        if directory_rva == 0:
            return {}
        offset = self.rva_to_offset(directory_rva)
        if offset is None:
            return {}
        thunk_size = 4 if self.is_pe32 else 8
        high_bit = 1 << (thunk_size * 8 - 1)
        result = {}
        while offset + 20 <= len(self.data):
            original_first_thunk, timestamp, forwarder, name_rva, first_thunk = (
                struct.unpack_from("<IIIII", self.data, offset)
            )
            if (
                original_first_thunk
                == timestamp
                == forwarder
                == name_rva
                == first_thunk
                == 0
            ):
                break
            dll_name = self.read_c_string(name_rva)
            thunk_rva = original_first_thunk or first_thunk
            thunk_offset = self.rva_to_offset(thunk_rva)
            names = set()
            if thunk_offset is not None:
                while thunk_offset + thunk_size <= len(self.data):
                    if self.is_pe32:
                        value = self._u32(thunk_offset)
                    else:
                        value = self._u64(thunk_offset)
                    if value == 0:
                        break
                    if not (value & high_bit):
                        hint_name_offset = self.rva_to_offset(value & (high_bit - 1))
                        if hint_name_offset is not None:
                            end = self.data.find(b"\0", hint_name_offset + 2)
                            if end >= 0:
                                names.add(
                                    self.data[hint_name_offset + 2 : end].decode(
                                        "latin1", errors="replace"
                                    )
                                )
                    thunk_offset += thunk_size
            if dll_name and names:
                result.setdefault(dll_name, set()).update(names)
            offset += 20
        return result


def main():
    if len(sys.argv) != 2:
        print(f"usage: {Path(sys.argv[0]).name} <windows-package-dir>", file=sys.stderr)
        return 2
    package_dir = Path(sys.argv[1])
    if not package_dir.is_dir():
        print(f"missing package directory: {package_dir}", file=sys.stderr)
        return 2

    images = {}
    for path in sorted(package_dir.rglob("*")):
        if path.suffix.lower() not in {".exe", ".dll"} or not path.is_file():
            continue
        try:
            images[path] = PEImage(path)
        except (OSError, ValueError, struct.error):
            continue

    by_name = {}
    for path in images:
        by_name.setdefault(path.name.lower(), []).append(path)

    exports_cache = {}
    missing = []
    checked_imports = 0
    for path, image in images.items():
        for dll_name, names in image.imports().items():
            local_paths = by_name.get(dll_name.lower())
            if not local_paths:
                continue
            exported = set()
            for local_path in local_paths:
                if local_path not in exports_cache:
                    exports_cache[local_path] = images[local_path].exports()
                exported.update(exports_cache[local_path])
            for name in names:
                checked_imports += 1
                if name not in exported:
                    missing.append(
                        (
                            path.relative_to(package_dir),
                            dll_name,
                            name,
                        )
                    )

    if missing:
        for path, dll_name, name in missing:
            print(f"missing import: {path} -> {dll_name}: {name}", file=sys.stderr)
        print(
            f"windows package import check failed: {len(missing)} missing symbols",
            file=sys.stderr,
        )
        return 1

    print(
        "windows package import check passed: "
        f"{len(images)} PE files, {checked_imports} local-DLL imports"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
