// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: FDD image conversion utility command-line tool

#include <iostream>
#include <algorithm>
#include <cstdio>

#include "cxxopts/cxxopts.hpp"
#include "bail.hpp"
#include "cli_helpers.h"
#include "console.h"

#include "fs_host.h"
#include "host_helpers.h"
#include "dsk_tools/dsk_tools.h"
#include "diskdefs_embed.h"

using namespace dsk_tools;




int main(int argc, char** argv)
{
    setupConsole();

    CLICommand command = CLICommand::none;
    std::vector<std::string> add_values;
    std::vector<std::string> delete_values;
    std::vector<std::string> extract_values;
    bool output_expected = true;
    bool verbose = false;
    bool is_bin = false;
    std::string input_file;
    std::string output_file;
    uint8_t volume_id = 254;
    std::string format_id;
    std::string type_id;
    std::string filesystem_id;
    std::string type_str;
    std::string fs_str;


    // Parsing parameters ----------------------------------------------------

    try {
        cxxopts::Options opts("fddconv", "FDD images conversion utility v1.1. https://github.com/Ptr314/dsk_tools");

        opts.add_options()
            ("v,verbose", "Print detailed information", cxxopts::value<bool>()->default_value("false"))
            ("input", "Input file", cxxopts::value<std::string>())
            ("o,output", "Output file", cxxopts::value<std::string>())
            ("l,ls", "List files", cxxopts::value<bool>()->default_value("false"))
            ("a,add", "File to add", cxxopts::value<std::vector<std::string>>())
            ("e,extract", "File to extract from the disk", cxxopts::value<std::vector<std::string>>())
            ("b,binary", "Save extracted files as binary, not FIL (For Apple DOS)", cxxopts::value<bool>()->default_value("false"))
            ("d,delete", "File to delete", cxxopts::value<std::vector<std::string>>())
            ("m,volume", "Volume id - decimal (i.e. 254) or hex (i.e. $FE)", cxxopts::value<std::string>())
            ("type", "Disk type (same as DDD in --input_format)", cxxopts::value<std::string>())
            ("fs", "Filesystem (same as FFF in --input_format)", cxxopts::value<std::string>())
            ("f,input_format", "Input file format DDD:FFF or DDD \n"
                                        "DDD: a140 (Apple/Agat 140k)\n"
                                        "     a840 (Agat 840k)\n"
                                        "     a880 (Agat 880k, Nippel OS)\n"
                                        "     prodos800 (Apple 3.5\" 800k ProDOS)\n"
                                        "     i360i, i360s (Irisha 360k sides\n"
                                        "                   interleaved / sequential)\n"
                                        "     korvet (Korvet 800k CP/M)\n"
                                        "     orion (Orion-128/PK8000 800k CP/M)\n"
                                        "     vector (Vector-06C 800+k CP/M)\n"
                                        "     pc360, pc720, pc1200, pc1440\n"
                                        "                   (IBM PC 360-1.44 floppies)\n"
                                        "     rx50 (DEC RX50 / DZ 400k)\n"
                                        "     rt11dx (DVK DX, RX01 8\" 250k RT-11)\n"
                                        "     mx220, mx440 (DVK MX 220k / 440k RT-11)\n"
                                        "     mz400 (400k, 1 side / 80 tracks)\n"
                                        "     bk400 (400k, 2 sides / 40 tracks)\n"
                                        "     mz800 (DVK/BK/UKNC 800k, shared geometry)\n"
                                        "     my800, bk800 (aliases for mz800)\n"
                                        "FFF: dos33 (Apple DOS)\n"
                                        "     sos (Sprite OS)\n"
                                        "     prodos (ProDOS / Nippel OS)\n"
                                        "     onix (Onix OS)\n"
                                        "     cpm, cpm-do, cpm-po (CP/M raw,\n"
                                        "                          DOS sectors,\n"
                                        "                          ProDOS sectors)\n"
                                        "     fat (MS-DOS FAT)\n"
                                        "     rt11 (DEC RT-11)\n"
                                        "     files11 (Files-11 ODS-1, read only)\n"
                                        "     mkdos (BK MK-DOS)",
                                        cxxopts::value<std::string>())
            ("h,help", "Help");

        opts.parse_positional({"input"});

        if (argc < 2) {
            std::cout << opts.help() << std::endl;
            return EXIT_SUCCESS;
        }

        const auto res = opts.parse(argc, argv);

        if (res["help"].as<bool>()) {
            std::cout << opts.help() << std::endl;
            return EXIT_SUCCESS;
        }

        verbose = res["verbose"].as<bool>();
        is_bin = res["binary"].as<bool>();

        if (res.count("input")) {
            input_file = res["input"].as<std::string>();
            if (verbose) std::cout << "Input: " << input_file << std::endl;
        } else
            return bail("No input file");

        if (res["ls"].as<bool>()) {
            command = CLICommand::ls;
            output_expected = false;
        }

        if (res.count("add")) {
            add_values = res["add"].as<std::vector<std::string>>();
            if (!add_values.empty()) {
                command = CLICommand::add;
            }
        }

        if (res.count("delete")) {
            delete_values = res["delete"].as<std::vector<std::string>>();
            if (!delete_values.empty()) {
                command = CLICommand::del;
            }
        }

        if (res.count("extract")) {
            extract_values = res["extract"].as<std::vector<std::string>>();
            if (!extract_values.empty()) {
                command = CLICommand::extract;
                output_expected = false;
            }
        }

        if (res.count("volume")) {
            const std::string vid_str = res["volume"].as<std::string>();
            volume_id = parse_number(vid_str) & 0xFF;
            if (verbose) std::cout << "Volume id: " << std::to_string(volume_id) << " ($" << int_to_hex(volume_id) << ")" <<std::endl;
        }

        if (res.count("input_format")) {
            const std::string format_str = res["input_format"].as<std::string>();
            size_t pos = format_str.find(':');
            if (pos != std::string::npos) {
                type_str = format_str.substr(0, pos);
                fs_str = format_str.substr(pos + 1);
                std::transform(type_str.begin(), type_str.end(), type_str.begin(), ::tolower);
                std::transform(fs_str.begin(), fs_str.end(), fs_str.begin(), ::tolower);
            } else {
                type_str = format_str;
                fs_str = "";
            }
        }

        if (res.count("type")) type_str = to_lower(res["type"].as<std::string>());
        if (res.count("fs")) fs_str = to_lower(res["fs"].as<std::string>());

        if (output_expected) {
            if (res.count("output")) {
                output_file = res["output"].as<std::string>();
                if (verbose) std::cout << "Output: " << output_file << std::endl;
            } else
                return bail("No output file");
        }


    }
    catch (const cxxopts::exceptions::exception& e) {
        return bail("Bad options: %s", e.what());
    }

    if (command == CLICommand::none) {
        if (verbose) std::cout << "No any command given, just converting" << std::endl;
        // return bail("No any command given");
    }

    // Loading input file ----------------------------------------------------

    if (type_str.empty() && fs_str.empty()) {
        const Result res = detect_fdd_type(input_file, format_id, type_id, filesystem_id, false);
        if (res) {
            if (verbose) {
                std::cout << "Format auto detection:" << std::endl;
                std::cout << "    Format = " << format_id << std::endl;
                std::cout << "    Type = " << type_id << std::endl;
                std::cout << "    Filesystem = " << filesystem_id << std::endl;
            }
        } else {
            return bail("Input file error : %s : %s", decode_error(res).c_str(), res.message.c_str());
        }
    } else {
        const Result res = detect_fdd_type(input_file, format_id, type_id, filesystem_id, true);
        if (res) {
            if (type_str == "a140") type_id = "TYPE_AGAT_140";
            if (type_str == "a840") type_id = "TYPE_AGAT_840";
            if (type_str == "a880") type_id = "TYPE_AGAT_880";
            if (type_str == "prodos800") type_id = "TYPE_OTHER:PRODOS-800";
            if (type_str == "i360i") type_id = "TYPE_CPM:IRISHA-360-INT";
            if (type_str == "i360s") type_id = "TYPE_CPM:IRISHA-360-SEQ";
            if (type_str == "korvet") type_id = "TYPE_CPM:KORVET";
            if (type_str == "orion") type_id = "TYPE_CPM:ORION";
            if (type_str == "vector") type_id = "TYPE_CPM:VECTOR";
            if (type_str == "pc360") type_id = "TYPE_FAT:PC-360";
            if (type_str == "pc720") type_id = "TYPE_FAT:PC-720";
            if (type_str == "pc1200") type_id = "TYPE_FAT:PC-1200";
            if (type_str == "pc1440") type_id = "TYPE_FAT:PC-1440";
            if (type_str == "rx50") type_id = "TYPE_DEC:RX50";
            if (type_str.empty()) {
                std::string detected_format;
                const auto detected = detect_fdd_type(input_file, detected_format, type_id, filesystem_id);
                if (!detected) return bail("Cannot detect disk type");
            }
            if (type_str == "rt11dx") type_id = "TYPE_RT11:DX";
            if (type_str == "mx220") type_id = "TYPE_RT11:MX-220";
            if (type_str == "mx440") type_id = "TYPE_RT11:MX-440";
            if (type_str == "my800") type_id = "TYPE_RT11:MY-800";
            if (type_str == "mz400") type_id = "TYPE_RT11:MZ-400";
            if (type_str == "mz800") type_id = "TYPE_RT11:MZ-800";
            if (type_str == "bk400") type_id = "TYPE_BK:BK-400";
            if (type_str == "bk800") type_id = "TYPE_BK:BK-800";

            if (type_id.empty()) return bail("Incorrect disk format");

            if (type_id == "TYPE_OTHER:PRODOS-800") fs_str = "prodos";
            if (type_id.rfind("TYPE_CPM:", 0) == 0) fs_str = "cpm";
            if (type_id.rfind("TYPE_FAT:", 0) == 0) fs_str = "fat";
            if (type_id.rfind("TYPE_RT11:", 0) == 0 && fs_str.empty()) fs_str = "rt11";
            if (type_id.rfind("TYPE_BK:", 0) == 0 && fs_str.empty()) fs_str = "mkdos";
            type_id = canonical_disk_type_id(type_id);

            if (fs_str == "dos33") filesystem_id = "FILESYSTEM_DOS33";
            if (fs_str == "sos") filesystem_id = "FILESYSTEM_SPRITE_OS";
            if (fs_str == "prodos") filesystem_id = "FILESYSTEM_PRODOS";
            if (fs_str == "onix") filesystem_id = "FILESYSTEM_ONIX";
            if (fs_str == "cpm") filesystem_id = "FILESYSTEM_CPM_RAW";
            if (fs_str == "cpm-do") filesystem_id = "FILESYSTEM_CPM_DOS";
            if (fs_str == "cpm-po") filesystem_id = "FILESYSTEM_CPM_PRODOS";
            if (fs_str == "fat") filesystem_id = "FILESYSTEM_FAT";
            if (fs_str == "files11") filesystem_id = "FILESYSTEM_FILES11";
            if (fs_str == "rt11") filesystem_id = "FILESYSTEM_RT11";
            if (fs_str == "mkdos") filesystem_id = "FILESYSTEM_MKDOS";

            if (filesystem_id.empty() && (type_id != "TYPE_DEC:RX50" || !fs_str.empty())) return bail("Incorrect type of filesystem");
            if (verbose) {
                std::cout << "Input file parameters:" << std::endl;
                std::cout << "    Format = " << format_id << std::endl;
                std::cout << "    Type = " << type_id << std::endl;
                std::cout << "    Filesystem = " << filesystem_id << std::endl;
            }
        } else {
            return bail("Input file error : %s : %s", decode_error(res).c_str(), res.message.c_str());
        }
    }
    const DiskDefs diskdefs = parse_diskdefs(embedded_diskdefs());

    auto image = prepare_image(input_file, format_id, type_id, diskdefs);
    if (!image) return bail("Can't open image");

    auto load_res = image->load();
    if (!load_res) return bail("Can't load image : %s : %s", decode_error(load_res).c_str(), load_res.message.c_str());

    if (type_id == "TYPE_DEC:RX50" && filesystem_id.empty()) {
        const FS fs = rx50_filesystem(*image->get_buffer());
        if (fs == FS::Files11) filesystem_id = "FILESYSTEM_FILES11";
        else if (fs == FS::RT11) filesystem_id = "FILESYSTEM_RT11";
        else return bail("Cannot detect RX50 filesystem; use --fs rt11 or --fs files11");
    }
    auto filesystem = prepare_filesystem(image.get(), filesystem_id, diskdefs);
    if (!filesystem) return bail("Can't prepare filesystem");

    auto open_res = filesystem->open();
    if (!open_res) return bail("Can't open filesystem : %s : %s", decode_error(open_res).c_str(), open_res.message.c_str());

    // Performing commands ----------------------------------------------------

    // LS

    if (command == CLICommand::ls) {
        if (verbose) {
            std::cout << "Command: ls" << std::endl;
            std::cout << ">>>>>>>>--------------------------" << std::endl;
        }
        Files files;
        auto dir_res = filesystem->dir(files, true);
        if (!dir_res) {
            return bail("Can't list directory : %s : %s", decode_error(dir_res).c_str(), dir_res.message.c_str());
        }
        for (const auto& f : files) {
            std::cout << f.type_label << "\t" << f.size << "\t" << f.name;
            if (f.date.valid()) {
                char date[16];
                std::snprintf(date, sizeof(date), "%02u.%02u.%04u", f.date.day, f.date.month, f.date.year);
                std::cout << "\t" << date;
            }
            std::cout << std::endl;
        }
        if (verbose) {
            std::cout << "<<<<<<<<--------------------------" << std::endl;
        }
    }

    // ADD

    if (command == CLICommand::add) {
        if (verbose) {
            std::cout << "Command: add" << std::endl;
            std::cout << "adding: ";
        }
        auto host_fs = make_unique<fsHost>(nullptr);
        for (const auto& file_to_add : add_values) {
            if (verbose) {
                std::cout << "  " << file_to_add;
            }
            UniversalFile f;
            f.fs = FS::Host;
            f.name = file_to_add;
            f.metadata = strToBytes(file_to_add);
            BYTES data;
            auto get_res = host_fs->get_file(f, "", data);
            if (!get_res) bail("Can't read file %s", input_file.c_str());
            auto put_res = filesystem->put_file(f, "", data, true);
            if (!put_res) bail("Can't add file %s", input_file.c_str());
        }
        if (verbose) {
            std::cout  << std::endl;
        }
    }

    // DELETE

    if (command == CLICommand::del) {
        if (verbose) {
            std::cout << "Command: delete" << std::endl;
            std::cout << "deleting: ";
        }
        for (const auto& file_to_delete : delete_values) {
            if (verbose) {
                std::cout << "  " << file_to_delete;
            }
            UniversalFile f;
            auto find_res = filesystem->find_file(to_upper(file_to_delete), f);
            if (!find_res) {return bail("Can't find file: %s", file_to_delete.c_str());}
            auto del_res = filesystem->delete_file(f);
            if (!del_res) {return bail("Can't delete file: %s", file_to_delete.c_str());}
        }
        if (verbose) {
            std::cout  << std::endl;
        }
    }

    if (command == CLICommand::extract) {
        if (verbose) {
            std::cout << "Command: extract" << std::endl;
            std::cout << "extracting: ";
        }
        auto host_fs = make_unique<fsHost>(nullptr);
        for (const auto& file_to_extract : extract_values) {
            if (verbose) std::cout << "  " << file_to_extract;
            UniversalFile f;
            const auto find_res = filesystem->find_file(to_upper(file_to_extract), f);
            if (!find_res) {return bail("Can't find file '%s': %s : %s", file_to_extract.c_str(), decode_error(find_res).c_str(), find_res.message.c_str());}
            BYTES buffer;
            std::string out_format;
            if (filesystem_id == "FILESYSTEM_DOS33") out_format = is_bin ? "FILE_BINARY" : "FILE_FIL";
            const auto get_res = filesystem->get_file(f, out_format, buffer);
            if (!get_res) {return bail("Can't read file '%s': %s : %s", file_to_extract.c_str(), decode_error(get_res).c_str(), get_res.message.c_str());}
            if (out_format == "FILE_FIL") f.name += ".fil";
            if (verbose) std::cout << " -> " << f.name;
            const auto put_res = host_fs->put_file(f, "", buffer, true);
            if (!put_res) {return bail("Can't write file '%s': %s : %s", file_to_extract.c_str(), decode_error(put_res).c_str(), put_res.message.c_str());}
        }
        if (verbose) {
            std::cout  << std::endl;
        }
    }

    // Writing results ----------------------------------------------------

    if (output_expected) {
        Result write_res = write_output_file(output_file, format_id, volume_id, image.get(), verbose);
        if (!write_res) return bail("Can't write output file : %s : %s", decode_error(write_res).c_str(), write_res.message.c_str());
    }

    return EXIT_SUCCESS;
}
