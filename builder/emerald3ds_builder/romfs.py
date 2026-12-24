"""Read and build Nintendo 3DS RomFS v1 images inside .3dsx executables."""

from __future__ import annotations

import struct
from pathlib import Path

from .errors import BuilderError

_3DSX_HEADER = struct.Struct("<4sHHIIIIIIIII")
_ROMFS_HEADER = struct.Struct("<10I")
_DIR_META = struct.Struct("<6I")
_FILE_META = struct.Struct("<IIQQII")
_NONE = 0xFFFFFFFF


def _align(value: int, step: int) -> int:
    return (value + step - 1) & ~(step - 1)


def _hash_table_size(entries: int) -> int:
    if entries < 3:
        return 3
    if entries < 19:
        return entries | 1
    n = entries
    while any(n % p == 0 for p in (2, 3, 5, 7, 11, 13, 17, 19)):
        n += 1
    return n


def _romfs_hash(parent_off: int, name_utf16: bytes) -> int:
    h = parent_off ^ 123456789
    for i in range(0, len(name_utf16), 2):
        code = name_utf16[i] | (name_utf16[i + 1] << 8)
        h = ((h >> 5) | (h << 27)) & 0xFFFFFFFF
        h ^= code
    return h


def read_romfs_entries(image: bytes) -> dict[str, bytes]:
    """Extract all (relative_posix_path, data) entries from a RomFS v1 image."""
    if len(image) < _ROMFS_HEADER.size:
        raise BuilderError("Invalid RomFS image (truncated header)", code="invalid_3dsx")
    (hdr_sz, _dh_off, _dh_len, dir_meta_off, dir_meta_len,
     _fh_off, _fh_len, file_meta_off, file_meta_len, data_off) = _ROMFS_HEADER.unpack_from(image, 0)
    if hdr_sz != _ROMFS_HEADER.size or dir_meta_off + dir_meta_len > len(image) or file_meta_off + file_meta_len > len(image):
        raise BuilderError("Invalid RomFS metadata bounds", code="invalid_3dsx")

    dir_meta = memoryview(image)[dir_meta_off:dir_meta_off + dir_meta_len]
    file_meta = memoryview(image)[file_meta_off:file_meta_off + file_meta_len]
    out: dict[str, bytes] = {}

    def walk_dir(d_off: int, prefix: str) -> None:
        while d_off != _NONE:
            _parent, sibling, child, first_file, _hnext, name_len = _DIR_META.unpack_from(dir_meta, d_off)
            name = bytes(dir_meta[d_off + _DIR_META.size:d_off + _DIR_META.size + name_len]).decode("utf-16-le")
            cur_prefix = f"{prefix}/{name}" if prefix and name else (name or prefix)

            f_off = first_file
            while f_off != _NONE:
                _fparent, fsibling, f_data_off, f_size, _fhnext, fname_len = _FILE_META.unpack_from(file_meta, f_off)
                fname = bytes(file_meta[f_off + _FILE_META.size:f_off + _FILE_META.size + fname_len]).decode("utf-16-le")
                rel = f"{cur_prefix}/{fname}" if cur_prefix else fname
                start = data_off + f_data_off
                out[rel] = image[start:start + f_size]
                f_off = fsibling

            if child != _NONE:
                walk_dir(child, cur_prefix)
            d_off = sibling

    walk_dir(0, "")
    return out


class _DirNode:
    __slots__ = ("name", "name_u16", "parent_idx", "offset", "subdirs", "files")

    def __init__(self, name: str, parent_idx: int):
        self.name = name
        self.name_u16 = name.encode("utf-16-le")
        self.parent_idx = parent_idx
        self.offset = 0
        self.subdirs: list[int] = []
        self.files: list[tuple[str, bytes, bytes]] = []  # (name, name_u16, data)


def build_romfs_image(entries: dict[str, bytes]) -> bytes:
    """Pack a dict of {posix_rel_path: bytes} into a standard 3DS RomFS v1 image."""
    dirs: list[_DirNode] = [_DirNode("", 0)]
    dir_map: dict[str, int] = {"": 0}
    total_files = 0

    for rel in sorted(entries):
        clean = rel.strip("/")
        if not clean:
            continue
        parts = clean.split("/")
        cur_path = ""
        parent_idx = 0
        for part in parts[:-1]:
            cur_path = f"{cur_path}/{part}" if cur_path else part
            idx = dir_map.get(cur_path)
            if idx is None:
                idx = len(dirs)
                dirs.append(_DirNode(part, parent_idx))
                dir_map[cur_path] = idx
                dirs[parent_idx].subdirs.append(idx)
            parent_idx = idx
        fname = parts[-1]
        dirs[parent_idx].files.append((fname, fname.encode("utf-16-le"), entries[rel]))
        total_files += 1

    # Assign directory metadata offsets
    cur_off = 0
    for d in dirs:
        d.offset = cur_off
        cur_off += _DIR_META.size + _align(len(d.name_u16), 4)
    dir_meta_len = cur_off

    # Assign file metadata offsets and file data offsets
    file_records: list[tuple[int, int, int, int, bytes, bytes]] = []
    # (dir_idx, sibling_off, data_off, data_size, name_u16, data)
    dir_first_file: list[int] = [_NONE] * len(dirs)
    file_meta_off_cur = 0
    data_off_cur = 0

    for d_idx, d in enumerate(dirs):
        if d.files:
            dir_first_file[d_idx] = file_meta_off_cur
        for f_idx, (_fname, fname_u16, fdata) in enumerate(d.files):
            rec_size = _FILE_META.size + _align(len(fname_u16), 4)
            next_sib = file_meta_off_cur + rec_size if f_idx + 1 < len(d.files) else _NONE
            aligned_data_off = _align(data_off_cur, 16)
            file_records.append((d_idx, next_sib, aligned_data_off, len(fdata), fname_u16, fdata))
            file_meta_off_cur += rec_size
            data_off_cur = aligned_data_off + len(fdata)
    file_meta_len = file_meta_off_cur

    dir_hash_buckets = _hash_table_size(len(dirs))
    file_hash_buckets = _hash_table_size(total_files)
    dir_hash_len = dir_hash_buckets * 4
    file_hash_len = file_hash_buckets * 4

    dir_hash_off = _ROMFS_HEADER.size
    dir_meta_off = dir_hash_off + dir_hash_len
    file_hash_off = dir_meta_off + dir_meta_len
    file_meta_off = file_hash_off + file_hash_len
    data_off = _align(file_meta_off + file_meta_len, 16)
    total_size = data_off + _align(data_off_cur, 16)

    out = bytearray(total_size)
    _ROMFS_HEADER.pack_into(
        out, 0,
        _ROMFS_HEADER.size, dir_hash_off, dir_hash_len,
        dir_meta_off, dir_meta_len,
        file_hash_off, file_hash_len,
        file_meta_off, file_meta_len,
        data_off,
    )

    # Populate directory hash table & directory metadata
    dir_hash_table = [_NONE] * dir_hash_buckets
    # Sibling pointers among subdirs of each parent
    dir_sibling = [_NONE] * len(dirs)
    for d in dirs:
        for i in range(len(d.subdirs) - 1):
            dir_sibling[d.subdirs[i]] = dirs[d.subdirs[i + 1]].offset

    for d_idx, d in enumerate(dirs):
        parent_off = dirs[d.parent_idx].offset
        bucket = _romfs_hash(parent_off, d.name_u16) % dir_hash_buckets
        hnext = dir_hash_table[bucket]
        dir_hash_table[bucket] = d.offset
        child_off = dirs[d.subdirs[0]].offset if d.subdirs else _NONE
        pos = dir_meta_off + d.offset
        _DIR_META.pack_into(out, pos, parent_off, dir_sibling[d_idx], child_off,
                            dir_first_file[d_idx], hnext, len(d.name_u16))
        out[pos + _DIR_META.size:pos + _DIR_META.size + len(d.name_u16)] = d.name_u16

    struct.pack_into(f"<{dir_hash_buckets}I", out, dir_hash_off, *dir_hash_table)

    # Populate file hash table, file metadata, and file payloads
    file_hash_table = [_NONE] * file_hash_buckets
    f_meta_pos = 0
    for d_idx, next_sib, f_data_off, f_size, fname_u16, fdata in file_records:
        parent_off = dirs[d_idx].offset
        bucket = _romfs_hash(parent_off, fname_u16) % file_hash_buckets
        hnext = file_hash_table[bucket]
        file_hash_table[bucket] = f_meta_pos
        pos = file_meta_off + f_meta_pos
        _FILE_META.pack_into(out, pos, parent_off, next_sib, f_data_off, f_size, hnext, len(fname_u16))
        out[pos + _FILE_META.size:pos + _FILE_META.size + len(fname_u16)] = fname_u16
        out[data_off + f_data_off:data_off + f_data_off + f_size] = fdata
        f_meta_pos += _FILE_META.size + _align(len(fname_u16), 4)

    struct.pack_into(f"<{file_hash_buckets}I", out, file_hash_off, *file_hash_table)
    return bytes(out)


def embed_files_in_3dsx(src_3dsx: Path, extra_files: dict[str, bytes], dst_3dsx: Path) -> int:
    """Merge existing RomFS files in `src_3dsx` with `extra_files` and write a standalone .3dsx."""
    raw = src_3dsx.read_bytes()
    if len(raw) < _3DSX_HEADER.size:
        raise BuilderError("Invalid 3DSX executable", code="invalid_3dsx")
    fields = _3DSX_HEADER.unpack_from(raw, 0)
    magic, hdr_sz, fs_off = fields[0], fields[1], fields[11]
    if magic != b"3DSX" or hdr_sz < _3DSX_HEADER.size or fs_off == 0 or fs_off >= len(raw):
        raise BuilderError("3DSX executable has no embedded RomFS header", code="invalid_3dsx")

    merged = read_romfs_entries(raw[fs_off:])
    for rel, data in extra_files.items():
        merged[rel.lstrip("/")] = data
    merged["data.embedded"] = b"Emerald3DS Embedded\n"

    romfs_bytes = build_romfs_image(merged)
    dst_3dsx.parent.mkdir(parents=True, exist_ok=True)
    dst_3dsx.write_bytes(raw[:fs_off] + romfs_bytes)
    return len(merged)
