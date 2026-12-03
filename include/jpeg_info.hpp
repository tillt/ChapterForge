//
//  jpeg_info.hpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <span>
#include <vector>

struct JpegFrameInfo {
    uint16_t width;
    uint16_t height;
    uint8_t sof_marker;
    uint8_t precision;
    bool is_yuv420;

    bool is_baseline_420() const { return sof_marker == 0xc0 && precision == 8 && is_yuv420; }
    bool is_progressive_420() const { return sof_marker == 0xc2 && precision == 8 && is_yuv420; }
};

std::optional<JpegFrameInfo> inspect_jpeg_frame(std::span<const uint8_t> data);

// Empty on success. Describes the actual JPEG profile when unsuitable for timed playback.
std::string chapter_jpeg_problem(const std::optional<JpegFrameInfo> &frame);

// Minimal JPEG header inspection helper used to obtain dimensions and subsampling.
// Returns true when width/height were found; sets is_yuv420 when sampling factors match 4:2:0.
bool parse_jpeg_info(const std::vector<uint8_t> &data, uint16_t &width, uint16_t &height,
                     bool &is_yuv420);

