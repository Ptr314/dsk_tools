// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: Read-only Files-11 ODS-1 filesystem
#pragma once
#include "filesystem.h"
#include <set>

namespace dsk_tools {
    class fsFiles11 : public fileSystem {
        struct Extent { unsigned block, count; };
        struct Header {
            BYTES raw;
            unsigned number = 0, sequence = 0, version = 0, next = 0, next_sequence = 0, segment = 0;
            unsigned allocated = 0, eof = 0;
            std::string name;
            bool directory = false;
            std::vector<Extent> extents;
            FileDate date;
        };
        unsigned bitmap_blocks = 0, bitmap_lbn = 0, max_files = 0, blocks = 0;
        std::string volume_name;
        std::vector<unsigned> index_blocks;
        BYTES index_bitmap;
        std::vector<std::pair<unsigned, std::string>> path;
        Result read_block(unsigned block, BYTES & out) const;
        Result decode_header(const BYTES & raw, Header & header) const;
        Result read_header(unsigned number, unsigned sequence, Header & header) const;
        Result file_map(unsigned number, unsigned sequence, Header & header, std::vector<Extent> & extents) const;
        Result read_contents(unsigned number, unsigned sequence, BYTES & out, bool allocated = false) const;
        Result directory(Files & files) const;
        static FileDate header_date(const BYTES & raw, unsigned offset);
    public:
        explicit fsFiles11(diskImage * image) : fileSystem(image) {}
        static bool home_is_valid(const BYTES & home);
        static bool index_is_valid(const BYTES & header);
        Result open() override;
        FSCaps get_caps() override;
        FS get_fs() const override { return FS::Files11; }
        std::string get_charmap() const override { return "koi7_n0_n1"; }
        std::vector<std::string> get_save_file_formats() override { return {"FILE_BINARY"}; }
        Result dir(Files & files, bool show_deleted) override;
        Result find_file(const std::string & name, UniversalFile & file) override;
        Result get_file(const UniversalFile & file, const std::string & format, BYTES & out) const override;
        void cd(const UniversalFile & dir, bool & updir) override;
        void cd(const std::string & path, bool & updir) override;
        void cd_up() override;
        bool is_root() override { return path.size() <= 1; }
        std::string file_info(const UniversalFile & file) override;
        std::string information() override;
        void update_stats() override;
        SectorTypeMap get_sector_type_map() override;
    };
}
