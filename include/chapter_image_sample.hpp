//
//  chapter_image_sample.hpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//

#pragma once

#include <cstdint>
#include <vector>

/// @ingroup api
/// Represents a chapter image sample (JPEG payload and start time).
struct ChapterImageSample {
    std::vector<uint8_t> data;  ///< 8-bit baseline sequential 4:2:0 JPEG bytes
    uint32_t start_ms = 0;      ///< Absolute start time in ms
    /// Allow a byte-for-byte copy of an existing progressive chapter on a metadata-only edit.
    /// The writer reports a compatibility warning. Newly authored artwork uses the default.
    bool preserve_embedded_encoding = false;
};
