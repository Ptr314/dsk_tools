// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: MK-DOS public API, allocation failures and real-image round trips

#include "dsk_tools/dsk_tools.h"
#include "host_helpers.h"
#include <algorithm>
#include <cstdio>
#include <set>
#include <stdexcept>

using namespace dsk_tools;

static void check(bool ok, const std::string & why) { if (!ok) throw std::runtime_error(why); }
static unsigned word(const BYTES & b, unsigned p) { return b[p] | (unsigned(b[p + 1]) << 8); }
static void word(BYTES & b, unsigned p, unsigned n) { b[p] = uint8_t(n); b[p + 1] = uint8_t(n >> 8); }
static BYTES read_all(const std::string & path) {
    UTF8_ifstream in(path, std::ios::binary);
    check(in.good(), "read " + path);
    in.seekg(0, std::ios::end);
    const auto size = in.tellg();
    check(size >= 0, "file size " + path);
    in.seekg(0, std::ios::beg);
    BYTES bytes(static_cast<size_t>(size));
    if (!bytes.empty()) in.read(reinterpret_cast<char *>(bytes.data()), bytes.size());
    check(in.good(), "read contents " + path);
    return bytes;
}
static void write_all(const std::string & path, const BYTES & b) {
    UTF8_ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(b.data()), b.size());
    check(out.good(), "write " + path);
}
static DiskDefs definitions() {
    const BYTES b = read_all(DSK_TOOLS_DISKDEFS);
    return parse_diskdefs(std::string(b.begin(), b.end()));
}
struct Disk {
    std::unique_ptr<diskImage> image;
    std::unique_ptr<fileSystem> fs;
    std::string format, type, filesystem;
    Disk(const std::string & path, const DiskDefs & defs) {
        check(detect_fdd_type(path, format, type, filesystem), "detect " + path);
        check(filesystem == "FILESYSTEM_MKDOS", "MK-DOS detection " + path);
        image = prepare_image(path, format, type, defs);
        check(bool(image) && image->load(), "load " + path);
        fs = prepare_filesystem(image.get(), filesystem, defs);
        check(bool(fs) && fs->open(), "mount " + path);
    }
};
static UniversalFile find(fileSystem & fs, const std::string & name) {
    UniversalFile f{};
    check(fs.find_file(name, f), "find " + name);
    return f;
}
static UniversalFile source(const std::string & name) {
    UniversalFile f{}; f.fs = FS::Host; f.name = name; return f;
}
static BYTES extract(fileSystem & fs, const UniversalFile & f) {
    BYTES out; check(fs.get_file(f, "FILE_BINARY", out), "extract " + f.name); return out;
}
static void entry(BYTES & b, unsigned slot, const std::string & name, unsigned status,
                  unsigned parent, unsigned start, unsigned blocks, unsigned length) {
    const unsigned p = 320 + slot * 24;
    b[p] = uint8_t(status); b[p + 1] = uint8_t(parent);
    std::fill(b.begin() + p + 2, b.begin() + p + 16, ' ');
    std::copy(name.begin(), name.end(), b.begin() + p + 2);
    word(b, p + 16, start); word(b, p + 18, blocks);
    word(b, p + 20, 512); word(b, p + 22, length);
}
static BYTES empty_disk(unsigned blocks = 800) {
    BYTES b(blocks * 512, 0);
    word(b, 0400, 0123456); word(b, 0402, 051414);
    word(b, 0466, blocks); word(b, 0470, 20); word(b, 032, 20);
    word(b, 320 + 16, 20); word(b, 320 + 18, blocks - 20);
    // Outside the catalog: this reserved area must survive directory updates.
    std::fill(b.begin() + 5120, b.begin() + 10240, 0xA6);
    return b;
}
static void save_raw(Disk & d, const std::string & path) {
    BYTES out; auto writer = create_writer("FILE_RAW_MSB", 0, d.image.get());
    check(writer->write(out), "raw write"); write_all(path, out);
}

static void geometries(const std::string & scratch, const DiskDefs & defs) {
    const std::string raw_path = scratch + "/geometry.dsk";
    const std::string hfe_path = scratch + "/geometry.hfe";
    write_all(raw_path, empty_disk(1600));
    // All historical names load through one canonical 800K geometry.
    for (const std::string alias : {"TYPE_RT11:MZ-800", "TYPE_RT11:MY-800", "TYPE_BK:BK-800"}) {
        auto image = prepare_image(raw_path, "FILE_RAW_MSB", alias, defs);
        check(bool(image) && image->load(), "load legacy 800K alias");
        check(image->get_type_id() == "TYPE_RT11:MZ-800" && image->get_heads() == 2
            && image->get_tracks() == 80 && image->get_size() == 819200, "shared 800K geometry");
        auto fs = prepare_filesystem(image.get(), "FILESYSTEM_MKDOS", defs);
        check(fs->open(), "MK-DOS on shared geometry");
    }
    // A single-sided MK-DOS HFE must retain its sides and cylinders, even though
    // the corresponding raw image cannot distinguish 1x80 from 2x40.
    write_all(raw_path, empty_disk(800));
    auto ss = prepare_image(raw_path, "FILE_RAW_MSB", "TYPE_RT11:MZ-400", defs);
    check(ss->load(), "load single-sided MK-DOS");
    BYTES hfe;
    auto writer = create_writer("FILE_HXC_HFE", 0, ss.get());
    check(writer->write(hfe), "write single-sided MK-DOS HFE");
    write_all(hfe_path, hfe);
    Disk mkdos_ss(hfe_path, defs);
    check(mkdos_ss.type == "TYPE_RT11:MZ-400" && mkdos_ss.image->get_heads() == 1
        && mkdos_ss.image->get_tracks() == 80, "detect single-sided MK-DOS geometry");

    // The same three geometries also mount RT-11 and preserve their HFE layout.
    for (const std::string type : {"TYPE_RT11:MZ-800", "TYPE_RT11:MZ-400", "TYPE_BK:BK-400"}) {
        const unsigned blocks = type == "TYPE_RT11:MZ-800" ? 1600 : 800;
        BYTES rt11(blocks * 512, 0);
        word(rt11, 512 + RT11_HB_DIR_BLOCK, 6);
        const unsigned segment = 6 * 512;
        word(rt11, segment, 1); word(rt11, segment + 4, 1); word(rt11, segment + 8, 8);
        word(rt11, segment + RT11_SEGMENT_HEADER, RT11_E_MPTY);
        word(rt11, segment + RT11_SEGMENT_HEADER + 8, blocks - 8);
        word(rt11, segment + RT11_SEGMENT_HEADER + RT11_ENTRY_LENGTH, RT11_E_EOS);
        write_all(raw_path, rt11);
        std::string format, detected, filesystem;
        check(detect_fdd_type(raw_path, format, detected, filesystem), "detect RT-11 raw");
        check(detected == (blocks == 1600 ? "TYPE_RT11:MZ-800" : "TYPE_RT11:MZ-400")
            && filesystem == "FILESYSTEM_RT11", "RT-11 raw canonical type");
        auto image = prepare_image(raw_path, format, type, defs);
        check(image->load(), "load RT-11 geometry");
        auto fs = prepare_filesystem(image.get(), filesystem, defs);
        check(fs->open(), "mount RT-11 geometry");
        writer = create_writer("FILE_HXC_HFE", 0, image.get());
        check(writer->write(hfe), "write RT-11 HFE");
        write_all(hfe_path, hfe);
        check(detect_fdd_type(hfe_path, format, detected, filesystem), "detect RT-11 HFE");
        check(detected == type && filesystem == "FILESYSTEM_RT11", "RT-11 HFE geometry independent of filesystem");
        auto back = prepare_image(hfe_path, format, detected, defs);
        check(back->load() && *back->get_buffer() == rt11, "RT-11 sectors preserved");
        auto back_fs = prepare_filesystem(back.get(), filesystem, defs);
        check(back_fs->open(), "mount RT-11 after HFE round trip");
    }
}

static void synthetic(const std::string & scratch, const DiskDefs & defs) {
    const std::string path = scratch + "/mkdos-synthetic.dsk";
    write_all(path, empty_disk());
    Disk d(path, defs);
    check(d.type == "TYPE_BK:BK-400", "400 KB type");
    check(d.fs->get_charmap() == "koi8_r_lf", "MK-DOS default text profile");
    ViewerText text;
    const std::string profile = d.fs->get_charmap();
    check(text.process_as_text({'A', 0x0A, 'B'}, profile) == "A\rB", "LF text lines");
    check(text.process_as_text({'A', 0x0D, 0x0A, 'B', 0x0A}, profile) == "A\rB\r", "CRLF and trailing LF");
    check(text.process_as_text({'A', 0x0A, 0x0A, 'B'}, profile) == "A\r\rB", "empty LF line");
    check(text.process_as_text({0xF0, 0xF2, 0xE9, 0xF7, 0xE5, 0xF4, 0x0A, 'O', 'K'}, profile)
          == std::string(u8"\u041F\u0420\u0418\u0412\u0415\u0422") + "\rOK", "KOI8 Cyrillic with LF");
    check(text.process_as_text({'A', 0x0A, 'B'}, "koi8_r") == "AB"
          && text.process_as_text({'A', 0x0D, 'B'}, "koi8_r") == "A\rB", "classic KOI8-R behavior preserved");
    Files files; check(d.fs->dir(files, false) && files.empty(), "empty root");
    const BYTES small(777, 0x35), large(73728, 0x69);
    check(d.fs->put_file(source("FIRST"), "", small, false), "add first");
    const auto first = find(*d.fs, "first");
    check(extract(*d.fs, first) == small, "first payload");
    check(word(*d.image->get_buffer(), 030) == 1 && word(*d.image->get_buffer(), 032) == 22, "header counters");
    check(d.fs->put_file(source("SECOND"), "", large, false), "long add");
    check(extract(*d.fs, find(*d.fs, "SECOND")) == large, "long length");
    check(d.fs->delete_file(first), "delete stale position after insert");
    check(d.fs->put_file(source("THIRD"), "", BYTES(512, 0x37), false), "reuse hole");
    check(word(find(*d.fs, "THIRD").metadata, 16) == 20, "first-fit allocation");
    check(d.fs->dir(files, true), "deleted listing");
    auto third = find(*d.fs, "THIRD");
    check(d.fs->file_set_metadata(third, {{"address", "40960"}, {"protected", "true"}}), "set protection/address");
    third = find(*d.fs, "THIRD");
    const BYTES protected_image = *d.image->get_buffer();
    check(!d.fs->delete_file(third) && !d.fs->rename_file(third, "NEW")
          && !d.fs->put_file(source("THIRD"), "", small, true), "protection enforced");
    check(*d.image->get_buffer() == protected_image, "protection failures unchanged");
    check(d.fs->file_set_metadata(third, {{"protected", "false"}}), "unprotect");
    third = find(*d.fs, "THIRD");
    check(d.fs->rename_file(third, "Third.New"), "rename");
    const auto renamed = find(*d.fs, "third.new");
    check(word(renamed.metadata, 20) == 40960, "address preserved on rename");
    check(d.fs->put_file(source("Third.New"), "", small, true), "replace");
    check(word(find(*d.fs, "Third.New").metadata, 20) == 40960, "address preserved on replace");
    const BYTES before = *d.image->get_buffer();
    check(!d.fs->put_file(source("Third.New"), "", BYTES(800 * 512, 0), true), "failed replacement");
    check(!d.fs->put_file(source("SECOND"), "", small, false), "duplicate");
    check(!d.fs->put_file(source("NAME-TOO-LONG-123"), "", small, false), "name length");
    check(!d.fs->put_file(source("bad\x01name"), "", small, false), "invalid name");
    check(!d.fs->put_file(source("wrong"), "FILE_FIL", small, false), "invalid exchange format");
    check(!d.fs->file_set_metadata(find(*d.fs, "SECOND"), {{"filename", "Changed"}, {"address", "65536"}}), "invalid metadata");
    check(*d.image->get_buffer() == before, "all rejected changes are atomic");
    check(std::equal(before.begin() + 5120, before.begin() + 10240, empty_disk().begin() + 5120), "reserved blocks preserved");
    UniversalFile folder{}, child{};
    check(d.fs->mkdir("FOLDER", folder), "mkdir");
    check(!d.fs->mkdir("FOLDER", child), "duplicate directory");
    bool up = false;
    d.fs->cd(folder, up); check(!d.fs->is_root(), "cd");
    // UTF-8 byte escapes keep this test independent of the compiler source codepage.
    const std::string russian = "\xD0\x9F\xD0\x98\xD0\xA8\xD0\x9C\xD0\x90\xD0\xA8.BKF";
    check(d.fs->put_file(source(russian), "", small, false), "Cyrillic add");
    check(find(*d.fs, russian).name == russian, "KOI8 UTF-8 round trip");
    check(d.fs->mkdir("NESTED", child), "nested mkdir");
    d.fs->cd_up();
    check(!d.fs->delete_file(find(*d.fs, "FOLDER")), "nonempty directory");
    d.fs->cd("FOLDER", up);
    check(extract(*d.fs, find(*d.fs, russian)) == small, "nested file");
    check(d.fs->delete_file(find(*d.fs, russian)) && d.fs->delete_file(find(*d.fs, "NESTED")), "delete children");
    d.fs->cd_up();
    check(d.fs->delete_file(find(*d.fs, "FOLDER")), "delete empty directory");
    check(d.fs->put_file(source("EMPTY"), "", {}, false), "empty file");
    check(extract(*d.fs, find(*d.fs, "EMPTY")).empty(), "empty read");
    check(d.fs->file_set_metadata(find(*d.fs, "SECOND"), {{"address", "24576"}, {"protected", "true"}}), "copy source metadata");
    const auto copy_source = find(*d.fs, "SECOND");
    const std::string copy_path = scratch + "/mkdos-copy.dsk";
    write_all(copy_path, empty_disk());
    Disk copy(copy_path, defs);
    check(copy.fs->put_file(copy_source, "", extract(*d.fs, copy_source), false), "MK-DOS disk-to-disk copy");
    const auto copied = find(*copy.fs, "SECOND");
    check(copied.is_protected && copied.original_name == copy_source.original_name
          && word(copied.metadata, 20) == 24576 && extract(*copy.fs, copied) == large, "copy preserves metadata");
    save_raw(d, path);
    Disk reopened(path, defs);
    check(extract(*reopened.fs, find(*reopened.fs, "Third.New")) == small, "save/reopen");
    check(extract(*reopened.fs, find(*reopened.fs, "SECOND")) == large, "long save/reopen");
    check(reopened.fs->get_sector_type_map().size() == 800, "sector map");
    BYTES small_hfe;
    auto hfe_writer = create_writer("FILE_HXC_HFE", 0, reopened.image.get());
    check(hfe_writer->write(small_hfe), "400 KB HFE write");
    const std::string small_hfe_path = scratch + "/mkdos-400.hfe";
    write_all(small_hfe_path, small_hfe);
    Disk hfe400(small_hfe_path, defs);
    check(hfe400.type == "TYPE_BK:BK-400" && *hfe400.image->get_buffer() == *reopened.image->get_buffer(), "400 KB HFE round trip");

    // A full catalog: neither allocation splitting nor mkdir may destroy an entry.
    BYTES full = empty_disk();
    for (unsigned i = 0; i < 199; i++) entry(full, i, "F" + std::to_string(i), 0, 0, 20 + i, 1, 512);
    entry(full, 199, std::string(1, char(0177)), 0377, 0377, 219, 581, 0);
    word(full, 030, 199); word(full, 032, 219);
    write_all(path, full);
    Disk crowded(path, defs);
    const BYTES crowded_before = *crowded.image->get_buffer();
    check(!crowded.fs->mkdir("DIR", folder) && !crowded.fs->put_file(source("NO-SLOT"), "", small, false), "catalog full");
    check(*crowded.image->get_buffer() == crowded_before, "full catalog unchanged");
    // Fragmented free space cannot hold a file larger than any one hole.
    BYTES fragmented = empty_disk();
    entry(fragmented, 0, "KEEP", 0, 0, 30, 760, 0);
    entry(fragmented, 1, "DELETED", 0377, 0377, 20, 10, 512);
    entry(fragmented, 2, std::string(1, char(0177)), 0377, 0377, 790, 10, 0);
    write_all(path, fragmented);
    Disk frag(path, defs);
    const BYTES frag_before = *frag.image->get_buffer();
    check(!frag.fs->put_file(source("BIG"), "", BYTES(11 * 512), false), "fragmentation");
    check(*frag.image->get_buffer() == frag_before, "fragmentation unchanged");
    check(frag.fs->delete_file(find(*frag.fs, "KEEP")), "free middle allocation");
    check(frag.fs->put_file(source("MERGED"), "", BYTES(780 * 512), false), "merge holes in either order");
    check(frag.fs->put_file(source("ZERO"), "", {}, false), "empty file on full disk");
    save_raw(frag, path);
    Disk merged(path, defs);
    check(extract(*merged.fs, find(*merged.fs, "MERGED")).size() == 780 * 512, "merged file reopen");
    check(merged.fs->get_stats().int_values.at("free_space") == 0, "full-disk stats");

    // Logical disks are opaque block images; BAD areas are never allocated or edited.
    BYTES special = empty_disk();
    entry(special, 0, "VOLUME", 2, 0, 20, 2, 3);
    entry(special, 1, "BAD", 0200, 0, 22, 1, 0);
    word(special, 320 + 2 * 24 + 16, 23); word(special, 320 + 2 * 24 + 18, 777);
    write_all(path, special);
    Disk sp(path, defs);
    check(extract(*sp.fs, find(*sp.fs, "VOLUME")).size() == 1024, "logical disk full blocks");
    check(sp.fs->put_file(source("VOLUME"), "", BYTES(1024, 0x2A), true), "replace logical disk");
    check(find(*sp.fs, "VOLUME").attributes == 2, "logical status preserved on replace");
    check(!sp.fs->delete_file(find(*sp.fs, "BAD")), "BAD is reserved");
    check(sp.fs->put_file(source("AFTER"), "", BYTES(512), false), "allocate after BAD");
    check(word(find(*sp.fs, "AFTER").metadata, 16) == 23, "BAD not reused");

    // Invalid signatures, parent loops and overlapping live allocations must fail mounting.
    BYTES corrupt = empty_disk();
    entry(corrupt, 0, std::string(1, char(0177)) + "LOOP", 1, 1, 20, 0, 0);
    std::fill(corrupt.begin() + 344, corrupt.begin() + 368, 0);
    write_all(path, corrupt);
    auto image = prepare_image(path, "FILE_RAW_MSB", "TYPE_BK:BK-400", defs);
    check(image->load(), "load corrupt");
    auto fs = prepare_filesystem(image.get(), "FILESYSTEM_MKDOS", defs);
    check(!fs->open(), "reject parent loop");
    corrupt = empty_disk();
    entry(corrupt, 0, "ONE", 0, 0, 20, 2, 1024);
    entry(corrupt, 1, "TWO", 0, 0, 21, 2, 1024);
    std::fill(corrupt.begin() + 368, corrupt.begin() + 392, 0);
    write_all(path, corrupt);
    check(image->load() && !fs->open(), "reject overlapping live allocations");
    corrupt = empty_disk();
    entry(corrupt, 0, "ONE", 0, 0, 20, 2, 1024);
    entry(corrupt, 1, "HOLE", 0377, 0377, 21, 779, 0);
    std::fill(corrupt.begin() + 368, corrupt.begin() + 392, 0);
    write_all(path, corrupt);
    check(image->load() && !fs->open(), "reject overlapping free allocation");
    corrupt = empty_disk(); corrupt[0400] = 0;
    check(!fsMKDOS::header_is_valid(corrupt), "reject wrong signature");
}

static unsigned visit(fileSystem & fs, const BYTES & raw, std::set<std::string> & names) {
    Files files; check(fs.dir(files, false), "list sample directory");
    unsigned count = 0;
    for (const auto & f : files) if (f.name != "..") {
        count++; names.insert(f.name);
        if (f.is_dir) {
            bool up = false; fs.cd(f, up); count += visit(fs, raw, names); fs.cd_up();
        } else {
            const BYTES data = extract(fs, f);
            const unsigned start = word(f.metadata, 16) * 512;
            check(start + data.size() <= raw.size(), "sample file within raw data");
            check(std::equal(data.begin(), data.end(), raw.begin() + start), "sample bytes " + f.name);
            if (f.name == "MKDOC.VXT") check(data.size() == 73728, "sample long file");
            if (f.name == "MONITOR") check(data.size() == 8192, "sample MONITOR clamp");
            if (f.name == "M82.TXT") {
                ViewerText text;
                const std::string rendered = text.process_as_text(data, fs.get_charmap());
                check(std::count(rendered.begin(), rendered.end(), '\r') == std::count(data.begin(), data.end(), 0x0A),
                      "real MK-DOS text retains LF line breaks");
            }
        }
    }
    return count;
}
static void sample(const std::string & scratch, const std::string & path, unsigned expected, const DiskDefs & defs) {
    std::printf("Sample: %s\n", path.c_str());
    Disk d(path, defs);
    const BYTES raw = read_all(path);
    std::set<std::string> names;
    check(visit(*d.fs, raw, names) == expected, "sample active entry count");
    check(d.type == "TYPE_RT11:MZ-800", "sample 800 KB");
    if (expected == 117) {
        Files deleted; check(d.fs->dir(deleted, true), "sample deleted listing");
        unsigned count = 0;
        for (const auto & f : deleted) if (f.is_deleted) {
            count++; check(!extract(*d.fs, f).empty(), "extract preserved deleted entry");
        }
        check(count == 3, "deleted files shown; merged directory holes hidden");
    }
    if (expected != 10) check(names.count("\xD0\x9F\xD0\x98\xD0\xA8\xD0\x9C\xD0\x90\xD0\xA8.BKF") || expected == 163, "sample Cyrillic name");
    const BYTES original = *d.image->get_buffer();
    auto writer = create_writer("FILE_HXC_HFE", 0, d.image.get());
    BYTES hfe; check(writer->write(hfe), "sample HFE write");
    const std::string hfe_path = scratch + "/mkdos-roundtrip.hfe";
    write_all(hfe_path, hfe);
    Disk back(hfe_path, defs);
    check(*back.image->get_buffer() == original, "sample HFE sector round trip");
    std::set<std::string> back_names;
    check(visit(*back.fs, raw, back_names) == expected && names == back_names, "sample HFE files");
    check(d.fs->put_file(source("NEWFILE.TEST"), "", BYTES(777, 0xAB), false), "write sample copy");
    const std::string out = scratch + "/mkdos-edited.dsk";
    save_raw(d, out);
    Disk edited(out, defs);
    check(extract(*edited.fs, find(*edited.fs, "NEWFILE.TEST")) == BYTES(777, 0xAB), "sample write/reopen");
    check(word(*edited.image->get_buffer(), 0466) == word(raw, 0466), "declared capacity preserved");
    std::set<std::string> edited_names;
    check(visit(*edited.fs, *edited.image->get_buffer(), edited_names) == expected + 1, "sample original files retained");
}

int main(int argc, char ** argv) {
    try {
        check(argc >= 2, "usage: test_mkdos <scratch> [samples]");
        const DiskDefs defs = definitions();
        geometries(argv[1], defs);
        synthetic(argv[1], defs);
        if (argc > 2) {
            const std::string root = std::string(argv[2]) + "/BK/MK-DOS/";
            sample(argv[1], root + "BK011m_MKDOS.drMFM.PC.dsk", 10, defs);
            sample(argv[1], root + "MKDOS 3.15.bkd", 117, defs);
            sample(argv[1], root + "MKDOS210.IMG", 111, defs);
            sample(argv[1], root + "MKDOS317.IMG", 163, defs);
        }
        std::puts("MK-DOS tests passed"); return 0;
    } catch (const std::exception & e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what()); return 1;
    }
}
