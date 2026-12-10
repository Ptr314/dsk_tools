// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: Validate RX50 volumes without depending on a filename or signature alone
#include "dsk_tools/core.h"
#include "rx50_volume.h"
#include "fs_rt11.h"
#include "fs_files11.h"
#include <set>

namespace dsk_tools {
    FS rx50_filesystem(const BYTES & bytes, bool logical_order)
    {
        if (bytes.size() != RX50_SIZE) return FS::None;
        auto read = [&](unsigned block) {
            unsigned track, sector;
            rx50_sector(block, track, sector);
            const unsigned offset = (logical_order ? block : track * 10 + sector) * 512;
            return BYTES(bytes.begin() + offset, bytes.begin() + offset + 512);
        };
        const BYTES home = read(1);
        if (fsFiles11::home_is_valid(home)) {
            const unsigned bitmap = (unsigned(home[3]) << 24) | (unsigned(home[2]) << 16)
                                  | (unsigned(home[5]) << 8) | home[4];
            const unsigned blocks = home[0] | (unsigned(home[1]) << 8);
            if (bitmap + blocks < RX50_BLOCKS && fsFiles11::index_is_valid(read(bitmap + blocks)))
                return FS::Files11;
        }
        const unsigned dir = fsRT11::directory_block(home, RX50_BLOCKS);
        unsigned number = 1, total = 0;
        std::set<unsigned> visited;
        do {
            const unsigned block = dir + (number - 1) * 2;
            if (block + 1 >= RX50_BLOCKS || !visited.insert(number).second) return FS::None;
            BYTES segment = read(block), second = read(block + 1);
            segment.insert(segment.end(), second.begin(), second.end());
            const unsigned declared = segment[0] | (unsigned(segment[1]) << 8);
            if (!total) {
                if (!fsRT11::segment_is_valid(segment, dir, RX50_BLOCKS)) return FS::None;
                total = declared;
            } else if (declared != total || number > total
                || (segment[2] | (unsigned(segment[3]) << 8)) > total
                || !(segment[4] | (unsigned(segment[5]) << 8))
                || (segment[4] | (unsigned(segment[5]) << 8)) > total) return FS::None;
            const unsigned extra = segment[6] | (unsigned(segment[7]) << 8);
            unsigned start = segment[8] | (unsigned(segment[9]) << 8);
            if ((extra & 1) || extra > 998 || start < dir + total * 2 || start >= RX50_BLOCKS) return FS::None;
            bool end = false;
            for (unsigned p = 10; p + 2 <= 1024; p += 14 + extra) {
                const unsigned status = segment[p] | (unsigned(segment[p + 1]) << 8);
                if (status & RT11_E_EOS) { end = true; break; }
                if (!(status & (RT11_E_MPTY | RT11_E_PERM | RT11_E_TENT)) || p + 14 + extra > 1024)
                    return FS::None;
                start += segment[p + 8] | (unsigned(segment[p + 9]) << 8);
                if (start > RX50_BLOCKS) return FS::None;
                if (status & RT11_E_PERM)
                    for (unsigned n = 2; n < 8; n += 2)
                        if ((segment[p+n] | (unsigned(segment[p+n+1]) << 8)) >= 64000) return FS::None;
            }
            if (!end) return FS::None;
            number = segment[2] | (unsigned(segment[3]) << 8);
        } while (number);
        return FS::RT11;
    }
}
