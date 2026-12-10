// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: A loader class for .IMD files (http://dunfield.classiccmp.org/img/)

#include <cstring>
#include <algorithm>
#include <set>
#include <sstream>

#include "host_helpers.h"

#include "loader_imd.h"
#include "dsk_tools/dsk_tools.h"
#include "utils.h"

namespace dsk_tools {

    LoaderIMD::LoaderIMD(const std::string &file_name, const std::string &format_id, const std::string &type_id):
        Loader(file_name, format_id, type_id)
    {}

    namespace {
        Result parse_imd(const std::string & path, StructDisk & result)
        {
            result = StructDisk{};
            const std::string contents = utf8_read_file(path);
            std::istringstream file(contents, std::ios::in | std::ios::binary);
            char signature[3];
            if (!file.read(signature, 3) || std::string(signature, 3) != "IMD")
                return Result::error(ErrorCode::LoadIncorrectFile);
            char c = 0;
            while (file.get(c) && c != 0x1A) {}
            if (c != 0x1A) return Result::error(ErrorCode::LoadDataCorrupt);
            while (file.peek() != std::char_traits<char>::eof()) {
                IMD_TRACK_HEADER header{};
                if (!file.read(reinterpret_cast<char *>(&header), sizeof(header)) || header.mode > 5
                    || (header.head & 0x3F) > 1 || header.sector_size > 6 || !header.sectors_count)
                    return Result::error(ErrorCode::LoadDataCorrupt);
                StructTrack track{};
                track.head = header.head & 0x3F;
                track.cylinder = header.cylinder;
                track.sector_size = 128u << header.sector_size;
                auto map = [&](BYTES & bytes) {
                    bytes.resize(header.sectors_count);
                    return bool(file.read(reinterpret_cast<char *>(bytes.data()), bytes.size()));
                };
                if (!map(track.sector_map) || ((header.head & 0x80) && !map(track.cylinder_map))
                    || ((header.head & 0x40) && !map(track.head_map)))
                    return Result::error(ErrorCode::LoadDataCorrupt);
                for (unsigned n = 0; n < header.sectors_count; ++n) {
                    uint8_t marker = 0;
                    if (!file.read(reinterpret_cast<char *>(&marker), 1) || marker > 8)
                        return Result::error(ErrorCode::LoadDataCorrupt);
                    StructSector sector{};
                    sector.is_bad = marker == 0 || marker >= 5;
                    sector.data.assign(track.sector_size, 0xE5);
                    if (marker && !(marker & 1)) {
                        uint8_t value;
                        if (!file.read(reinterpret_cast<char *>(&value), 1)) return Result::error(ErrorCode::LoadDataCorrupt);
                        std::fill(sector.data.begin(), sector.data.end(), value);
                    } else if (marker && !file.read(reinterpret_cast<char *>(sector.data.data()), sector.data.size()))
                        return Result::error(ErrorCode::LoadDataCorrupt);
                    track.sectors.push_back(std::move(sector));
                }
                result.heads = std::max<unsigned>(result.heads, track.head + 1);
                result.tracks.push_back(std::move(track));
            }
            return result.tracks.empty() ? Result::error(ErrorCode::LoadDataCorrupt) : Result::ok();
        }
    }

    Result LoaderIMD::load(BYTES & buffer, const DiskFormatParams & format)
    {
        loaded = false;
        m_bad_sectors.clear();
        StructDisk disk{};
        auto res = parse_imd(file_name, disk);
        if (!res) return res;
        if (!format.heads || !format.tracks || !format.sectors || !format.sector_size)
            return Result::error(ErrorCode::LoadParamsMismatch);
        buffer.assign(format.expected_size, 0xE5);
        for (unsigned h = 0; h < format.heads; ++h)
            for (unsigned t = 0; t < format.tracks; ++t)
                for (unsigned s = 0; s < format.sectors; ++s)
                    m_bad_sectors.insert(bad_sector_key(h, t, s + format.sector_base));
        std::set<std::pair<unsigned, unsigned>> seen;
        for (const auto & track : disk.tracks) {
            if (track.head >= format.heads || track.cylinder >= format.tracks
                || track.sector_size != format.sector_size || track.sectors.size() > format.sectors
                || !seen.insert(std::make_pair(track.head, track.cylinder)).second)
                return Result::error(ErrorCode::LoadParamsMismatch);
            std::set<unsigned> ids;
            for (unsigned n = 0; n < track.sectors.size(); ++n) {
                const unsigned id = track.sector_map[n];
                if (id < format.sector_base || id - format.sector_base >= format.sectors || !ids.insert(id).second)
                    return Result::error(ErrorCode::LoadDataCorrupt);
                unsigned track_index = track.cylinder * format.heads + track.head;
                const size_t offset = (static_cast<size_t>(track_index) * format.sectors + id - format.sector_base) * format.sector_size;
                if (offset + track.sector_size > buffer.size()) return Result::error(ErrorCode::LoadDataCorrupt);
                std::copy(track.sectors[n].data.begin(), track.sectors[n].data.end(), buffer.begin() + offset);
                if (!track.sectors[n].is_bad) m_bad_sectors.erase(bad_sector_key(track.head, track.cylinder, id));
            }
        }
        loaded = true;
        return Result::ok();
    }

    std::string LoaderIMD::file_info()
    {
        std::string result;
        std::string track_tbl;
        std::string bad_tbl;
        bool has_errors = false;

        UTF8_ifstream file(file_name, std::ios::binary);

        if (!file.good()) {
            result += "{$ERROR_OPENING}\n";
            return result;
        }

        file.seekg (0, std::ios::end);
        auto fsize = file.tellg();
        file.seekg (0, std::ios::beg);

        size_t pos = file_name.find_last_of("/\\");
        std::string file_short = (pos == std::string::npos) ? file_name : file_name.substr(pos + 1);
        result += "{$FILE_NAME}: " + file_short + "\n";
        result += "{$SIZE}: " + std::to_string(fsize) + " {$BYTES}\n";

        constexpr unsigned signature_length = 29;
        char header[signature_length];
        file.read(header, signature_length);

        if (std::string(header, 3) != "IMD") {
            result += "{$ERROR}: {$INVALID_SIGNATURE}\n";
            return result;
        }

        result += "{$SIGNATURE}: " + std::string(header, signature_length) + "\n";

        std::string comment;
        char c = 0;
        while (file.read(&c, 1) && c != 0x1A) {
            comment += c;
        }
        if (c != 0x1A) {
            result += "{$ERROR}: {$UNEXPECTED_EOF}\n";
            return result;
        }
        result += "{$COMMENT}: " + trim(comment) + "\n";
        result += "\n";

        while (file.good()) {
            // Track header
            IMD_TRACK_HEADER track_header{};
            file.read(reinterpret_cast<char*>(&track_header), sizeof(IMD_TRACK_HEADER));
            if (!file.good()) break;
            if (track_header.sector_size > 6 || track_header.mode > 5 || (track_header.head & 0x3F) > 1) {
                return result + "{$ERROR}: {$FILE_HAS_ERRORS}\n";
            }
            int sector_size = 1 << (track_header.sector_size+7);
            track_tbl += "{$SIDE}: " + std::to_string(track_header.head & 0x3F)
                        + ", {$TRACK}: " + std::to_string(track_header.cylinder)
                        + ", {$CPM_SECTORS}: " + std::to_string(track_header.sectors_count)
                        + ", {$CPM_SECTOR_SIZE}: " + std::to_string(sector_size)
                        +"\n";
            bad_tbl += "H" + std::to_string(track_header.head & 0x3F) + "T" + pad_number(track_header.cylinder, 2, '0') + ": ";
            // Sector map
            BYTES sector_map;
            sector_map.resize(track_header.sectors_count);
            file.read(reinterpret_cast<char*>(sector_map.data()), sector_map.size());
            if (!file.good()) {
                result += "{$UNEXPECTED_END_OF_FILE}\n";
                break;
            }
            track_tbl += "    {$SECTORS_MAP}: " + toHexList(sector_map.data(), sector_map.size()) + "\n";

            //Cylinder map
            const bool cm_presents = (track_header.head & 0x80) != 0;
            if (cm_presents) {
                BYTES cylinder_map;
                cylinder_map.resize(track_header.sectors_count);
                file.read(reinterpret_cast<char*>(cylinder_map.data()), cylinder_map.size());
                if (!file.good()) {
                    result += "{$UNEXPECTED_END_OF_FILE}\n";
                    break;
                }
                track_tbl += "    {$CYLINDERS_MAP}: " + toHexList(cylinder_map.data(), cylinder_map.size()) + "\n";
            }

            //Head map
            const bool hm_presents = (track_header.head & 0x40) != 0;
            if (hm_presents) {
                BYTES head_map;
                head_map.resize(track_header.sectors_count);
                file.read(reinterpret_cast<char*>(head_map.data()), head_map.size());
                if (!file.good()) {
                    result += "{$UNEXPECTED_END_OF_FILE}\n";
                    break;
                }
                track_tbl += "    {$HEAD_MAP}: " + toHexList(head_map.data(), head_map.size()) + "\n";
            }

            for (unsigned sector=0; sector<track_header.sectors_count; sector++) {
                track_tbl += "    " + int_to_hex(static_cast<uint8_t>(sector+1)) + " (" + int_to_hex(sector_map[sector]) + "): ";

                uint8_t data_marker = 0;

                file.read(reinterpret_cast<char*>(&data_marker), 1);
                if (!file.good()) return result + "{$ERROR}: {$UNEXPECTED_EOF}\n";

                int skip=-1;

                switch (data_marker) {
                    case 0x00:
                        track_tbl += "{$SECTOR_UNAVAILABLE}";
                        skip = 0;
                        bad_tbl += "U";
                        has_errors = true;
                        break;
                    case 0x01:
                        track_tbl += "{$NORMAL_DATA}";
                        skip = sector_size;
                        bad_tbl += ".";
                        break;
                    case 0x02:
                        track_tbl += "{$NORMAL_DATA}, {$DATA_COMPRESSED}";
                        skip = 1;
                        bad_tbl += ":";
                        break;
                    case 0x03:
                        track_tbl += "{$NORMAL_DATA}, {$DATA_DELETED}";
                        skip = sector_size;
                        bad_tbl += ".";
                        break;
                    case 0x04:
                        track_tbl += "{$NORMAL_DATA}, {$DATA_COMPRESSED}, {$DATA_DELETED}";
                        skip = 1;
                        bad_tbl += ":";
                        break;
                    case 0x05:
                        track_tbl += "{$NORMAL_DATA_WITH_ERROR}";
                        skip = sector_size;
                        bad_tbl += "B";
                        has_errors = true;
                        break;
                    case 0x06:
                        track_tbl += "{$NORMAL_DATA_WITH_ERROR}, {$DATA_COMPRESSED}";
                        skip = 1;
                        bad_tbl += "B";
                        has_errors = true;
                        break;
                    case 0x07:
                        track_tbl += "{$NORMAL_DATA_WITH_ERROR}, {$DATA_DELETED}";
                        skip = sector_size;
                        bad_tbl += "B";
                        has_errors = true;
                        break;
                    case 0x08:
                        track_tbl += "{$NORMAL_DATA_WITH_ERROR}, {$DATA_COMPRESSED}, {$DATA_DELETED}";
                        skip = 1;
                        bad_tbl += "B";
                        has_errors = true;
                        break;
                    default:
                        track_tbl += "{$UNKNOWN_DATA_MARKER}";
                        skip=-1;
                        has_errors = true;
                        break;
                }
                if (skip == 1) {
                    uint8_t data_value = 0;
                    file.read(reinterpret_cast<char*>(&data_value), 1);
                    track_tbl += " ($" + int_to_hex(data_value) + ")";
                } else
                if (skip > 0) {
                    file.seekg(skip, std::ios::cur);
                } else
                if (skip < 0) {
                    return result;
                }

                track_tbl += "\n";
            }
            bad_tbl += "\n";
        }
        result += has_errors ? "{$FILE_HAS_ERRORS}" : "{$FILE_HAS_NO_ERRORS}";
        result += "\n\n";
        result += bad_tbl + "\n\n" + track_tbl + "\n";
        return result;
    }

    Result LoaderIMD::load_structured(StructDisk & result, const DiskFormatParams &)
    {
        return parse_imd(file_name, result);
    }

}
