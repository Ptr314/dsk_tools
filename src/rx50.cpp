// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: RX50 logical blocks and physical sector order

#include "dsk_tools/core.h"
#include <algorithm>

namespace dsk_tools {
    void rx50_sector(unsigned block, unsigned & track, unsigned & sector)
    {
        const unsigned t = block / 10, s = block % 10;
        track = (t + 1) % 80;
        sector = (2 * s + (s >= 5 ? 1 : 0) + 2 * t) % 10;
    }

    bool rx50_reorder(BYTES & bytes, bool to_physical)
    {
        if (bytes.size() != RX50_SIZE) return false;
        BYTES result(RX50_SIZE);
        for (unsigned block = 0; block < RX50_BLOCKS; ++block) {
            unsigned track, sector;
            rx50_sector(block, track, sector);
            const unsigned physical = (track * 10 + sector) * 512;
            const unsigned from = to_physical ? block * 512 : physical;
            const unsigned to = to_physical ? physical : block * 512;
            std::copy(bytes.begin() + from, bytes.begin() + from + 512, result.begin() + to);
        }
        bytes.swap(result);
        return true;
    }
}
