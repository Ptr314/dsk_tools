// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: Filesystem probes for physical and logical RX50 images
#pragma once
#include "definitions.h"
namespace dsk_tools {
    FS rx50_filesystem(const BYTES & bytes, bool logical_order = false);
}
