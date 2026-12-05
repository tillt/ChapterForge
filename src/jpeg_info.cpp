//
//  jpeg_info.cpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//

#include "jpeg_info.hpp"

std::optional<JpegFrameInfo> inspect_jpeg_frame(std::span<const uint8_t> data) {
    if (data.size() < 4 || data[0] != 0xff || data[1] != 0xd8) return std::nullopt;
    size_t i = 2;
    while (i + 3 < data.size()) {
        if (data[i] != 0xff || data[i + 1] == 0xff) {
            ++i;
            continue;
        }
        uint8_t marker = data[i + 1];
        if (marker == 0xd9 || marker == 0xda) break;  // EOI or SOS
        uint16_t length = (uint16_t(data[i + 2]) << 8) | data[i + 3];
        if (length < 2 || length > data.size() - i - 2) break;
        bool is_sof = marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 &&
                      marker != 0xc8 && marker != 0xcc;
        if (is_sof) {
            if (length < 8) break;
            uint8_t components = data[i + 9];
            if (components == 0 || length != 8 + 3 * components) break;
            uint16_t height = (uint16_t(data[i + 5]) << 8) | data[i + 6];
            uint16_t width = (uint16_t(data[i + 7]) << 8) | data[i + 8];
            if (width == 0 || height == 0) break;
            bool yuv420 = components == 3 && data[i + 11] == 0x22 &&
                          data[i + 14] == 0x11 && data[i + 17] == 0x11;
            return JpegFrameInfo{width, height, marker, data[i + 4], yuv420};
        }
        i += 2 + length;
    }
    return std::nullopt;
}

std::string chapter_jpeg_problem(const std::optional<JpegFrameInfo> &frame) {
    if (!frame) return "invalid JPEG frame header or dimensions";
    if (frame->is_baseline_420()) return {};
    std::string mode;
    if (frame->sof_marker == 0xc2) mode = "progressive JPEG (SOF2)";
    else if (frame->sof_marker == 0xc0) mode = "baseline JPEG (SOF0)";
    else mode = "JPEG SOF" + std::to_string(frame->sof_marker - 0xc0);
    return mode + ", " + std::to_string(frame->precision) + "-bit, " +
           (frame->is_yuv420 ? "4:2:0" : "other than three-component 4:2:0");
}

bool parse_jpeg_info(const std::vector<uint8_t> &data, uint16_t &width, uint16_t &height,
                     bool &is_yuv420) {
    auto frame = inspect_jpeg_frame(data);
    if (!frame) return false;
    width = frame->width;
    height = frame->height;
    is_yuv420 = frame->is_yuv420;
    return true;
}
