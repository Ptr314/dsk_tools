// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: BK MK-DOS filesystem (all offsets in the manual are octal)

#include "fs_mkdos.h"
#include "charmaps.h"
#include "utils.h"
#include <algorithm>
#include <cstdlib>
#include <set>

namespace dsk_tools {
    namespace {
        unsigned word(const uint8_t * p) { return p[0] | (unsigned(p[1]) << 8); }
        void word(uint8_t * p, unsigned n) { p[0] = uint8_t(n); p[1] = uint8_t(n >> 8); }
        bool free_entry(const MKDOS_Entry & e) { return e.status == 0377 || e.name[0] == 0; }
        bool directory(const MKDOS_Entry & e) { return !free_entry(e) && e.name[0] == 0177; }
        bool bad(const MKDOS_Entry & e) { return !directory(e) && e.status == 0200; }
        BYTES pack(const MKDOS_Entry & e) {
            BYTES b(MKDOS_ENTRY_SIZE);
            b[0] = e.status; b[1] = e.parent;
            std::copy(e.name.begin(), e.name.end(), b.begin() + 2);
            word(&b[16], e.start); word(&b[18], e.blocks);
            word(&b[20], e.address); word(&b[22], e.length);
            return b;
        }
        MKDOS_Entry unpack(const uint8_t * b) {
            MKDOS_Entry e;
            e.status = b[0]; e.parent = b[1];
            std::copy(b + 2, b + 16, e.name.begin());
            e.start = word(b + 16); e.blocks = word(b + 18);
            e.address = word(b + 20); e.length = word(b + 22);
            return e;
        }
        uint8_t upper(uint8_t c) {
            if (c >= 'a' && c <= 'z') return c - 32;
            if (c >= 0xC0 && c <= 0xDF) return c + 32; // KOI8 Cyrillic
            return c;
        }
        bool same_name(const std::array<uint8_t, 14> & a, const std::array<uint8_t, 14> & b) {
            // The directory marker is not part of its visible name.
            unsigned i = a[0] == 0177 ? 1 : 0, j = b[0] == 0177 ? 1 : 0;
            while (i < a.size() && j < b.size()) if (upper(a[i++]) != upper(b[j++])) return false;
            while (i < a.size()) if (a[i++] != ' ') return false;
            while (j < b.size()) if (b[j++] != ' ') return false;
            return true;
        }
        std::string name_of(const MKDOS_Entry & e) {
            std::string name;
            for (unsigned i = e.name[0] == 0177 ? 1 : 0; i < e.name.size(); i++) {
                const uint8_t c = e.name[i];
                name += c >= 0x20 && c < 0x7F ? std::string(1, char(c)) : koi8_r_charmap[c];
            }
            while (!name.empty() && name.back() == ' ') name.pop_back();
            return name;
        }
        unsigned file_size(const MKDOS_Entry & e) {
            const unsigned allocation = unsigned(e.blocks) * MKDOS_BLOCK_SIZE;
            if (directory(e)) return 0;
            if (e.status == 2 || bad(e)) return allocation;
            // Long files retain the low word of the byte length. Choose the largest
            // congruent length within the allocation; old disks sometimes have junk here.
            unsigned length = (allocation & ~0xFFFFu) | e.length;
            if (length > allocation && length >= 65536) length -= 65536;
            return std::min(length, allocation);
        }
        void remove_entry(MKDOS_Entry & e) { e.status = e.parent = 0377; }
        bool supported_format(const std::string & format) { return format.empty() || format == "FILE_BINARY"; }
    }

    fsMKDOS::fsMKDOS(diskImage * image): fileSystem(image) {}

    bool fsMKDOS::header_is_valid(const BYTES & h) {
        return h.size() >= MKDOS_BLOCK_SIZE && word(&h[0400]) == 0123456
            && word(&h[0402]) == 051414 && word(&h[0470]) >= MKDOS_CATALOG_SIZE / MKDOS_BLOCK_SIZE
            && word(&h[0470]) < word(&h[0466]) && word(&h[030]) <= MKDOS_MAX_ENTRIES;
    }

    uint8_t * fsMKDOS::block(unsigned number) const {
        const unsigned spt = image->get_sectors(), heads = image->get_heads();
        if (number >= available_blocks || !spt || !heads) return nullptr;
        return image->get_sector_data((number / spt) % heads, number / (spt * heads), number % spt);
    }

    FSCaps fsMKDOS::get_caps() {
        return FSCaps::Dirs | FSCaps::Protect | FSCaps::Types | FSCaps::Delete | FSCaps::Add
             | FSCaps::Rename | FSCaps::MkDir | FSCaps::Metadata | FSCaps::Export;
    }

    Result fsMKDOS::open() {
        is_open = false;
        if (!image->get_loaded()) return Result::error(ErrorCode::OpenNotLoaded);
        if (image->get_sector_size() != MKDOS_BLOCK_SIZE) return Result::error(ErrorCode::OpenBadFormat);
        available_blocks = image->get_heads() * image->get_tracks() * image->get_sectors();
        catalog.clear(); entries.clear(); path.assign(1, 0);
        for (unsigned i = 0; i < MKDOS_CATALOG_SIZE / MKDOS_BLOCK_SIZE; i++) {
            const uint8_t * p = block(i);
            if (!p) return Result::error(ErrorCode::OpenBadFormat);
            catalog.insert(catalog.end(), p, p + MKDOS_BLOCK_SIZE);
        }
        if (!header_is_valid(catalog)) return Result::error(ErrorCode::OpenBadFormat);
        disk_blocks = word(&catalog[0466]); first_data = word(&catalog[0470]);
        available_blocks = std::min(available_blocks, disk_blocks);
        if (first_data >= available_blocks) return Result::error(ErrorCode::OpenBadFormat);
        std::set<unsigned> ids;
        std::vector<bool> allocated(available_blocks, false);
        for (unsigned i = 0; i < MKDOS_MAX_ENTRIES; i++) {
            MKDOS_Entry e = unpack(&catalog[MKDOS_ENTRY_OFFSET + i * MKDOS_ENTRY_SIZE]);
            if (e.name[0] == 0) {
                if (e.blocks) entries.push_back(e); // tail; ignore stale entries after it
                break;
            }
            if (!free_entry(e)) {
                if (directory(e)) {
                    if (!e.status || e.status >= 0200 || e.blocks || !ids.insert(e.status).second)
                        return Result::error(ErrorCode::OpenBadFormat);
                } else {
                    if (e.status != 0 && e.status != 1 && e.status != 2 && e.status != 0200)
                        return Result::error(ErrorCode::OpenBadFormat);
                    if (e.start < first_data || unsigned(e.start) + e.blocks > available_blocks)
                        return Result::error(ErrorCode::OpenBadFormat);
                    for (unsigned b = e.start; b < unsigned(e.start) + e.blocks; b++) {
                        if (allocated[b]) return Result::error(ErrorCode::OpenBadFormat);
                        allocated[b] = true;
                    }
                }
            }
            entries.push_back(e);
        }
        for (const auto & e : entries) if (free_entry(e) && e.blocks) {
            if (e.start < first_data || unsigned(e.start) + e.blocks > disk_blocks)
                return Result::error(ErrorCode::OpenBadFormat);
            for (unsigned b = e.start; b < std::min<unsigned>(unsigned(e.start) + e.blocks, available_blocks); b++) {
                if (allocated[b]) return Result::error(ErrorCode::OpenBadFormat);
                allocated[b] = true;
            }
        }
        // Directory numbers may be forward references, but must form a rooted tree.
        for (const auto & e : entries) if (!free_entry(e)) {
            unsigned parent = e.parent;
            std::set<unsigned> seen;
            if (directory(e)) seen.insert(e.status);
            while (parent) {
                if (!seen.insert(parent).second) return Result::error(ErrorCode::OpenBadFormat);
                const auto it = std::find_if(entries.begin(), entries.end(), [parent](const MKDOS_Entry & d) {
                    return directory(d) && d.status == parent;
                });
                if (it == entries.end()) return Result::error(ErrorCode::OpenBadFormat);
                parent = it->parent;
            }
        }
        is_open = true; stats_valid = false;
        return Result::ok();
    }

    UniversalFile fsMKDOS::universal(const MKDOS_Entry & e, unsigned slot) const {
        UniversalFile f{};
        f.fs = FS::MKDOS; f.name = name_of(e); f.size = file_size(e);
        f.is_dir = directory(e); f.is_deleted = free_entry(e);
        f.is_protected = !f.is_dir && (e.status == 1 || bad(e));
        f.attributes = e.status; f.metadata = pack(e); f.position = {slot};
        f.original_name.assign(e.name.begin(), e.name.end());
        f.type_label = f.is_dir ? "DIR" : bad(e) ? "BAD" : e.status == 2 ? "DISK" : "FILE";
        f.type_preferred = PreferredType::Binary;
        static const std::set<std::string> text_extensions = {".txt", ".doc", ".vxt", ".mac", ".asm", ".lst", ".hlp"};
        if (text_extensions.count(to_lower(get_file_ext(f.name))))
            f.type_preferred = PreferredType::Text;
        return f;
    }

    int fsMKDOS::locate(const UniversalFile & uf) const {
        if (uf.fs != FS::MKDOS || uf.metadata.size() != MKDOS_ENTRY_SIZE) return -1;
        const MKDOS_Entry wanted = unpack(uf.metadata.data());
        const auto matches = [&](const MKDOS_Entry & e) {
            return e.name == wanted.name && e.parent == wanted.parent && e.start == wanted.start
                && e.status == wanted.status && e.blocks == wanted.blocks;
        };
        if (!uf.position.empty() && uf.position[0] < entries.size() && matches(entries[uf.position[0]]))
            return int(uf.position[0]);
        for (unsigned i = 0; i < entries.size(); i++) if (matches(entries[i])) return int(i);
        return -1;
    }

    Result fsMKDOS::dir(Files & files, bool show_deleted) {
        files.clear();
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        if (!is_root()) {
            UniversalFile up{}; up.fs = get_fs(); up.name = ".."; up.is_dir = true;
            files.push_back(up);
        }
        for (unsigned i = 0; i < entries.size(); i++) {
            const auto & e = entries[i];
            if (!free_entry(e) && e.parent == current_dir()) files.push_back(universal(e, i));
            // MK-DOS erases the parent on deletion. Show recoverable file records at root;
            // a deleted directory marker with blocks is a merged hole, not a file.
            else if (show_deleted && is_root() && e.status == 0377 && e.name[0] != 0
                     && e.name[0] != 0177 && e.blocks) files.push_back(universal(e, i));
        }
        return Result::ok();
    }

    int fsMKDOS::find_name(const std::vector<MKDOS_Entry> & list, unsigned parent,
                           const std::array<uint8_t, 14> & name, int except) {
        for (unsigned i = 0; i < list.size(); i++)
            if (int(i) != except && !free_entry(list[i]) && list[i].parent == parent && same_name(list[i].name, name))
                return int(i);
        return -1;
    }

    Result fsMKDOS::make_name(const std::string & name, bool dir, std::array<uint8_t, 14> & out) {
        if (name.empty() || name == "." || name == ".." || name.back() == ' ')
            return Result::error(ErrorCode::InvalidName);
        out.fill(' ');
        unsigned n = 0;
        if (dir) out[n++] = 0177;
        for (size_t p = 0; p < name.size();) {
            uint8_t c = uint8_t(name[p]);
            size_t bytes = 1;
            if (c >= 0x80) {
                bool found = false;
                for (unsigned k = 0xC0; k < 256; k++) {
                    const std::string & glyph = koi8_r_charmap[k];
                    if (name.compare(p, glyph.size(), glyph) == 0) {
                        c = uint8_t(k); bytes = glyph.size(); found = true; break;
                    }
                }
                if (!found) return Result::error(ErrorCode::InvalidName);
            } else if (c < 0x20 || c == 0x7F || c == '/' || c == '\\') return Result::error(ErrorCode::InvalidName);
            if (n == out.size()) return Result::error(ErrorCode::InvalidName);
            out[n++] = c; p += bytes;
        }
        return Result::ok();
    }

    Result fsMKDOS::find_file(const std::string & name, UniversalFile & uf) {
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        std::array<uint8_t, 14> raw;
        auto res = make_name(name, false, raw);
        if (!res) return res;
        const int i = find_name(entries, current_dir(), raw);
        if (i < 0) return Result::error(ErrorCode::NotFound);
        uf = universal(entries[i], unsigned(i));
        return Result::ok();
    }

    void fsMKDOS::cd_up() { if (path.size() > 1) path.pop_back(); }
    void fsMKDOS::cd(const UniversalFile & dir, bool & updir) {
        updir = dir.name == "..";
        if (updir) { cd_up(); return; }
        const int i = locate(dir);
        if (i >= 0 && directory(entries[i]) && entries[i].parent == current_dir()) path.push_back(entries[i].status);
    }
    void fsMKDOS::cd(const std::string & name, bool & updir) {
        updir = name == "..";
        if (updir) { cd_up(); return; }
        UniversalFile uf{};
        if (find_file(name, uf)) cd(uf, updir);
    }

    Result fsMKDOS::get_file(const UniversalFile & uf, const std::string & format, BYTES & data) const {
        data.clear();
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        if (!supported_format(format)) return Result::error(ErrorCode::IncorrectRequest);
        const int i = locate(uf);
        if (i < 0 || directory(entries[i])) return Result::error(ErrorCode::FileIncorrectFS);
        const auto & e = entries[i];
        const unsigned length = file_size(e);
        if (e.start < first_data || unsigned(e.start) + (length + 511) / 512 > available_blocks)
            return Result::error(ErrorCode::ReadError);
        BYTES out;
        for (unsigned b = 0; out.size() < length; b++) {
            const uint8_t * p = block(e.start + b);
            if (!p) return Result::error(ErrorCode::ReadError);
            out.insert(out.end(), p, p + std::min<size_t>(512, length - out.size()));
        }
        data.swap(out);
        return Result::ok();
    }

    void fsMKDOS::consolidate(std::vector<MKDOS_Entry> & list) {
        list.erase(std::remove_if(list.begin(), list.end(), [](const MKDOS_Entry & e) {
            return free_entry(e) && e.blocks == 0;
        }), list.end());
        for (size_t i = 0; i < list.size(); i++) if (free_entry(list[i])) {
            if (list[i].name[0] == 0) {
                list[i].status = list[i].parent = 0377;
                list[i].name.fill(' '); list[i].name[0] = 0177;
            }
            for (size_t j = i + 1; j < list.size();) {
                if (free_entry(list[j]) && (unsigned(list[i].start) + list[i].blocks == list[j].start
                    || unsigned(list[j].start) + list[j].blocks == list[i].start)) {
                    const unsigned blocks = unsigned(list[i].blocks) + list[j].blocks;
                    if (list[j].start < list[i].start) list[i] = list[j];
                    list[i].blocks = uint16_t(blocks);
                    if (list[i].name[0] == 0) {
                        list[i].status = list[i].parent = 0377;
                        list[i].name.fill(' '); list[i].name[0] = 0177;
                    }
                    list.erase(list.begin() + j);
                    j = i + 1;
                } else j++;
            }
        }
    }

    Result fsMKDOS::commit(const std::vector<MKDOS_Entry> & list, unsigned data_start,
                            unsigned data_blocks, const BYTES * data) {
        if (list.size() > MKDOS_MAX_ENTRIES) return Result::error(ErrorCode::DirErrorAllocateDirEntry);
        // Preflight every pointer and all allocations before touching the image.
        std::vector<uint8_t *> cat_blocks, payload;
        for (unsigned i = 0; i < MKDOS_CATALOG_SIZE / 512; i++) {
            uint8_t * p = block(i);
            if (!p) return Result::error(ErrorCode::WriteError);
            cat_blocks.push_back(p);
        }
        if (data && (data_start < first_data || data_start > available_blocks
            || data_blocks > available_blocks - data_start || data->size() > size_t(data_blocks) * 512))
            return Result::error(ErrorCode::WriteError);
        for (unsigned i = 0; data && i < data_blocks; i++) {
            uint8_t * p = block(data_start + i);
            if (!p) return Result::error(ErrorCode::WriteError);
            payload.push_back(p);
        }
        std::vector<bool> occupied(available_blocks, false);
        unsigned count = 0, used = first_data;
        for (const auto & e : list) {
            if (!free_entry(e)) { count++; used += e.blocks; }
            if (directory(e) || !e.blocks) continue;
            if (e.start < first_data || unsigned(e.start) + e.blocks > disk_blocks)
                return Result::error(ErrorCode::DirError);
            // A tail may describe more blocks than the physical image. Never allocate them.
            for (unsigned b = e.start; b < std::min<unsigned>(unsigned(e.start) + e.blocks, available_blocks); b++) {
                if (occupied[b]) return Result::error(ErrorCode::DirError);
                occupied[b] = true;
            }
        }
        BYTES next = catalog;
        std::fill(next.begin() + MKDOS_ENTRY_OFFSET, next.end(), 0);
        for (unsigned i = 0; i < list.size(); i++) {
            const BYTES raw = pack(list[i]);
            std::copy(raw.begin(), raw.end(), next.begin() + MKDOS_ENTRY_OFFSET + i * MKDOS_ENTRY_SIZE);
        }
        word(&next[030], count); word(&next[032], used);
        // Make the in-memory copy before writing, so an allocation failure is harmless.
        std::vector<MKDOS_Entry> next_entries = list;
        for (unsigned i = 0; i < payload.size(); i++) {
            const size_t offset = size_t(i) * 512;
            const size_t n = offset < data->size() ? std::min<size_t>(512, data->size() - offset) : 0;
            if (n) std::copy(data->begin() + offset, data->begin() + offset + n, payload[i]);
            std::fill(payload[i] + n, payload[i] + 512, 0);
        }
        for (unsigned i = 0; i < cat_blocks.size(); i++)
            std::copy(next.begin() + i * 512, next.begin() + (i + 1) * 512, cat_blocks[i]);
        catalog.swap(next); entries.swap(next_entries);
        is_changed = true; stats_valid = false;
        return Result::ok();
    }

    Result fsMKDOS::put_file(const UniversalFile & uf, const std::string & format, const BYTES & data, bool force_replace) {
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        if (!supported_format(format)) return Result::error(ErrorCode::IncorrectRequest);
        if (uf.is_dir) return Result::error(ErrorCode::FileIncorrectFS);
        MKDOS_Entry e;
        auto res = make_name(get_filename(uf.name), false, e.name);
        if (!res) return res;
        if (data.size() > size_t(available_blocks - first_data) * 512) return Result::error(ErrorCode::FileAddErrorSpace);
        e.parent = uint8_t(current_dir()); e.address = 01000;
        e.status = uf.is_protected ? 1 : 0;
        if (uf.fs == FS::MKDOS && uf.metadata.size() == MKDOS_ENTRY_SIZE) {
            const auto source = unpack(uf.metadata.data());
            e.name = source.name; e.address = source.address;
            if (source.status == 2) e.status = 2;
        }
        const int old = find_name(entries, current_dir(), e.name);
        if (old >= 0) {
            if (!force_replace) return Result::error(ErrorCode::FileAlreadyExists);
            if (directory(entries[old]) || bad(entries[old]) || entries[old].status == 1)
                return Result::error(ErrorCode::FileAddError);
            e.address = entries[old].address;
            if (entries[old].status == 2) e.status = 2;
        }
        e.blocks = uint16_t((data.size() + 511) / 512); e.length = uint16_t(data.size());
        auto next = entries;
        if (old >= 0) remove_entry(next[old]);
        consolidate(next);
        if (e.blocks == 0 && next.size() < MKDOS_MAX_ENTRIES) {
            e.start = uint16_t(first_data);
            next.insert(next.begin(), e);
            return commit(next);
        }
        for (size_t i = 0; i < next.size(); i++) if (free_entry(next[i])) {
            const auto hole = next[i];
            const unsigned room = hole.start < available_blocks ? std::min<unsigned>(hole.blocks, available_blocks - hole.start) : 0;
            if (hole.start < first_data || room < e.blocks) continue;
            const bool remainder = hole.blocks > e.blocks;
            if (next.size() + (remainder ? 1 : 0) > MKDOS_MAX_ENTRIES)
                continue;
            e.start = hole.start; next[i] = e;
            if (remainder) {
                MKDOS_Entry tail;
                // Interior holes use the deleted marker: an unnamed entry ends the table.
                tail.status = tail.parent = 0377; tail.name.fill(' ');
                tail.name[0] = 0177;
                tail.start = e.start + e.blocks; tail.blocks = hole.blocks - e.blocks;
                next.insert(next.begin() + i + 1, tail);
            }
            return commit(next, e.start, e.blocks, &data);
        }
        bool space = false;
        for (const auto & hole : next) if (free_entry(hole) && hole.start < available_blocks
            && std::min<unsigned>(hole.blocks, available_blocks - hole.start) >= e.blocks) space = true;
        return Result::error(space ? ErrorCode::FileAddErrorAllocateDirEntry : ErrorCode::FileAddErrorSpace);
    }

    Result fsMKDOS::delete_file(const UniversalFile & uf) {
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        const int i = locate(uf);
        if (i < 0 || free_entry(entries[i]) || bad(entries[i]) || (!directory(entries[i]) && entries[i].status == 1))
            return Result::error(ErrorCode::FileDeleteError);
        if (directory(entries[i])) {
            if (std::find(path.begin(), path.end(), entries[i].status) != path.end()) return Result::error(ErrorCode::FileDeleteError);
            for (const auto & e : entries) if (!free_entry(e) && e.parent == entries[i].status)
                return Result::error(ErrorCode::DirNotEmpty);
        }
        auto next = entries; remove_entry(next[i]); consolidate(next);
        return commit(next);
    }

    Result fsMKDOS::mkdir(const std::string & name, UniversalFile & new_dir) {
        UniversalFile uf{}; uf.name = name; uf.fs = FS::None;
        return mkdir(uf, new_dir);
    }
    Result fsMKDOS::mkdir(const UniversalFile & uf, UniversalFile & new_dir) {
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        MKDOS_Entry e;
        auto res = make_name(uf.name, true, e.name);
        if (!res) return res;
        e.parent = uint8_t(current_dir()); e.start = uint16_t(first_data);
        if (find_name(entries, e.parent, e.name) >= 0) return Result::error(ErrorCode::DirAlreadyExists);
        std::set<unsigned> ids;
        for (const auto & entry : entries) if (directory(entry)) ids.insert(entry.status);
        unsigned id = 1;
        while (id < 0200 && ids.count(id)) id++;
        if (id == 0200) return Result::error(ErrorCode::DirErrorAllocateDirEntry);
        e.status = uint8_t(id);
        auto next = entries; consolidate(next);
        // Insert before the first hole; unnamed tails must remain at the end.
        auto at = std::find_if(next.begin(), next.end(), free_entry);
        const unsigned slot = unsigned(at - next.begin());
        next.insert(at, e);
        res = commit(next);
        if (res) new_dir = universal(entries[slot], slot);
        return res;
    }

    Result fsMKDOS::rename_file(const UniversalFile & uf, const std::string & name) {
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        const int i = locate(uf);
        if (i < 0 || free_entry(entries[i]) || bad(entries[i]) || (!directory(entries[i]) && entries[i].status == 1))
            return Result::error(ErrorCode::FileRenameError);
        auto next = entries;
        auto res = make_name(name, directory(next[i]), next[i].name);
        if (!res) return res;
        if (find_name(next, next[i].parent, next[i].name, i) >= 0) return Result::error(ErrorCode::FileAlreadyExists);
        return commit(next);
    }

    std::vector<ParameterDescription> fsMKDOS::file_get_metadata(const UniversalFile & uf) {
        const int i = locate(uf);
        if (i < 0 || free_entry(entries[i]) || bad(entries[i])) return {};
        const auto & e = entries[i];
        std::vector<ParameterDescription> params;
        params.push_back({"filename", "{$META_FILENAME}", ParamType::String, uf.name});
        if (!directory(e)) {
            if (e.status != 2) params.push_back({"protected", "{$META_PROTECTED}", ParamType::Checkbox, e.status == 1 ? "true" : "false"});
            params.push_back({"address", "{$MKDOS_LOAD_ADDRESS}", ParamType::Word, std::to_string(e.address)});
        }
        return params;
    }

    Result fsMKDOS::file_set_metadata(const UniversalFile & uf, const std::map<std::string, std::string> & metadata) {
        if (!is_open) return Result::error(ErrorCode::OpenNotLoaded);
        const int i = locate(uf);
        if (i < 0 || free_entry(entries[i]) || bad(entries[i])) return Result::error(ErrorCode::FileMetadataError);
        auto next = entries;
        auto & e = next[i];
        for (const auto & p : metadata) {
            if (p.first == "filename") {
                auto res = make_name(p.second, directory(e), e.name);
                if (!res) return res;
                if (find_name(next, e.parent, e.name, i) >= 0) return Result::error(ErrorCode::FileAlreadyExists);
            } else if (p.first == "protected" && !directory(e) && e.status != 2) {
                if (p.second != "true" && p.second != "false") return Result::error(ErrorCode::FileMetadataError);
                e.status = p.second == "true" ? 1 : 0;
            } else if (p.first == "address" && !directory(e)) {
                char * end = nullptr;
                const unsigned long n = std::strtoul(p.second.c_str(), &end, 10);
                if (p.second.empty() || p.second[0] == '-' || *end || n > 65535)
                    return Result::error(ErrorCode::FileMetadataError);
                e.address = uint16_t(n);
            } else return Result::error(ErrorCode::FileMetadataError);
        }
        // Protection may be removed in the same metadata update before a rename.
        if (!directory(e) && entries[i].status == 1 && e.status == 1 && e.name != entries[i].name)
            return Result::error(ErrorCode::FileMetadataError);
        return commit(next);
    }

    std::string fsMKDOS::file_info(const UniversalFile & uf) {
        const int i = locate(uf);
        if (i < 0) return "";
        const auto & e = entries[i];
        return "{$FILE_NAME}: " + name_of(e) + "\n{$MKDOS_STATUS}: " + std::to_string(e.status)
            + "\n{$MKDOS_PARENT}: " + std::to_string(e.parent)
            + "\n{$MKDOS_FIRST_BLOCK}: " + std::to_string(e.start)
            + "\n{$MKDOS_BLOCKS}: " + std::to_string(e.blocks)
            + "\n{$MKDOS_LOAD_ADDRESS}: " + std::to_string(e.address)
            + "\n{$SIZE}: " + std::to_string(file_size(e)) + " {$BYTES}\n";
    }

    void fsMKDOS::update_stats() {
        unsigned free = 0;
        std::vector<bool> counted(available_blocks, false);
        for (const auto & e : entries) if (free_entry(e))
            for (unsigned b = std::max<unsigned>(first_data, e.start);
                 b < std::min<unsigned>(unsigned(e.start) + e.blocks, available_blocks); b++)
                if (!counted[b]) { counted[b] = true; free++; }
        m_stats.int_values["image_size"] = image->get_heads() * image->get_tracks() * image->get_sectors() * 512;
        m_stats.int_values["total_space"] = available_blocks * 512;
        m_stats.int_values["occupied_space"] = (available_blocks - free) * 512;
        m_stats.int_values["free_space"] = free * 512;
        stats_valid = true;
    }

    std::string fsMKDOS::information() {
        if (!is_open) return "";
        const auto stats = get_stats();
        return "MK-DOS\n{$MKDOS_VOLUME_BLOCKS}: " + std::to_string(disk_blocks)
            + "\n{$MKDOS_IMAGE_BLOCKS}: " + std::to_string(image->get_heads() * image->get_tracks() * image->get_sectors())
            + "\n{$MKDOS_FIRST_BLOCK}: " + std::to_string(first_data)
            + "\n{$FREE_BYTES}: " + std::to_string(stats.int_values.at("free_space")) + "\n";
    }

    SectorTypeMap fsMKDOS::get_sector_type_map() {
        SectorTypeMap result;
        if (!is_open) return result;
        const auto mark = [&](unsigned b, SectorType type) {
            const unsigned spt = image->get_sectors(), heads = image->get_heads();
            if (b < available_blocks) result[{{(b / spt) % heads, b / (spt * heads), b % spt}}] = type;
        };
        for (unsigned b = 0; b < available_blocks; b++) mark(b, SectorType::Empty);
        for (unsigned b = 0; b < first_data; b++) mark(b, b < 10 ? SectorType::Catalog : SectorType::System);
        for (const auto & e : entries) if (!directory(e)) {
            SectorType type = bad(e) ? SectorType::Bad : free_entry(e) ? SectorType::DeletedFile : SectorType::File;
            if (free_entry(e) && (e.name[0] == 0 || e.name[0] == 0177)) continue;
            for (unsigned b = e.start; b < std::min<unsigned>(unsigned(e.start) + e.blocks, available_blocks); b++) mark(b, type);
        }
        return result;
    }
}
