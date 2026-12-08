// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: BK MK-DOS filesystem

#pragma once

#include "filesystem.h"

namespace dsk_tools {

    constexpr unsigned MKDOS_BLOCK_SIZE = 512;
    constexpr unsigned MKDOS_CATALOG_SIZE = 5120;
    constexpr unsigned MKDOS_ENTRY_OFFSET = 0500; // octal = 320 bytes
    constexpr unsigned MKDOS_ENTRY_SIZE = 24;
    constexpr unsigned MKDOS_MAX_ENTRIES = 200;

    struct MKDOS_Entry {
        uint8_t status = 0, parent = 0;
        std::array<uint8_t, 14> name{};
        uint16_t start = 0, blocks = 0, address = 0, length = 0;
    };

    class fsMKDOS: public fileSystem {
        BYTES catalog;
        std::vector<MKDOS_Entry> entries;
        std::vector<unsigned> path;
        unsigned disk_blocks = 0, first_data = 0, available_blocks = 0;

        uint8_t * block(unsigned number) const;
        unsigned current_dir() const { return path.back(); }
        UniversalFile universal(const MKDOS_Entry & e, unsigned slot) const;
        int locate(const UniversalFile & uf) const;
        static int find_name(const std::vector<MKDOS_Entry> & list, unsigned parent,
                             const std::array<uint8_t, 14> & name, int except = -1);
        static Result make_name(const std::string & name, bool directory, std::array<uint8_t, 14> & out);
        static void consolidate(std::vector<MKDOS_Entry> & list);
        Result commit(const std::vector<MKDOS_Entry> & list, unsigned data_start = 0,
                      unsigned data_blocks = 0, const BYTES * data = nullptr);

    public:
        explicit fsMKDOS(diskImage * image);
        static bool header_is_valid(const BYTES & header);
        Result open() override;
        FS get_fs() const override { return FS::MKDOS; }
        FSCaps get_caps() override;
        std::string get_charmap() const override { return "koi8_r_lf"; }
        std::vector<std::string> get_save_file_formats() override { return {"FILE_BINARY"}; }
        std::vector<std::string> get_add_file_formats() override { return {"FILE_BINARY"}; }
        Result dir(Files & files, bool show_deleted) override;
        Result find_file(const std::string & name, UniversalFile & uf) override;
        void cd(const UniversalFile & dir, bool & updir) override;
        void cd(const std::string & name, bool & updir) override;
        void cd_up() override;
        bool is_root() override { return path.size() <= 1; }
        Result mkdir(const std::string & name, UniversalFile & new_dir) override;
        Result mkdir(const UniversalFile & uf, UniversalFile & new_dir) override;
        Result get_file(const UniversalFile & uf, const std::string & format, BYTES & data) const override;
        Result put_file(const UniversalFile & uf, const std::string & format, const BYTES & data, bool force_replace) override;
        Result delete_file(const UniversalFile & uf) override;
        Result rename_file(const UniversalFile & uf, const std::string & name) override;
        std::vector<ParameterDescription> file_get_metadata(const UniversalFile & uf) override;
        Result file_set_metadata(const UniversalFile & uf, const std::map<std::string, std::string> & metadata) override;
        std::string file_info(const UniversalFile & uf) override;
        std::string information() override;
        void update_stats() override;
        SectorTypeMap get_sector_type_map() override;
    };
}
