//
//  stbl_image_builder.hpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//

#pragma once
#include <memory>
#include <string>
#include <vector>

#include "chapter_image_sample.hpp"
#include "mp4_atoms.hpp"

struct ImageSampleTable {
    uint16_t display_width = 0;
    uint16_t display_height = 0;
    std::unique_ptr<Atom> atom;
};

ImageSampleTable build_image_stbl(const std::vector<ChapterImageSample> &samples,
                                  uint32_t track_timescale, uint32_t total_ms,
                                  std::string *failure_reason = nullptr);
