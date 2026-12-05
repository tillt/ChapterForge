//
//  stbl_image_builder.cpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//

#include "stbl_image_builder.hpp"

#include <map>

#include "chapter_timing.hpp"
#include "jpeg_info.hpp"
#include "logging.hpp"
#include "jpeg_entry_builder.hpp"

// stts (same logic as text track)
static std::unique_ptr<Atom> build_stts_img(const std::vector<ChapterImageSample> &samples,
                                            uint32_t timescale, uint32_t total_ms) {
    auto stts = Atom::create("stts");
    auto &p = stts->payload;

    write_u8(p, 0);
    write_u24(p, 0);
    auto durations = derive_durations_ms_from_starts(samples, total_ms);
    // Emit one entry per sample (avoids RLE collapsing; closer to golden files).
    write_u32(p, durations.size());
    for (auto dur_ms : durations) {
        uint32_t dur = (uint64_t)dur_ms * timescale / 1000;
        write_u32(p, 1);    // sample count
        write_u32(p, dur);  // sample duration
    }

    return stts;
}

// stss: mark every sample as sync (key) sample.
static std::unique_ptr<Atom> build_stss_img(uint32_t sample_count) {
    auto stss = Atom::create("stss");
    auto &p = stss->payload;

    write_u8(p, 0);
    write_u24(p, 0);
    write_u32(p, sample_count);
    for (uint32_t i = 0; i < sample_count; ++i) {
        write_u32(p, i + 1);  // 1-based sample numbers
    }
    return stss;
}

// One image per chunk. A new run selects the description for the next dimensions.
using ImageSize = std::pair<uint16_t, uint16_t>;
using DescriptionIndices = std::map<ImageSize, uint32_t, std::greater<>>;

static std::unique_ptr<Atom> build_stsc_img(const std::vector<ImageSize> &sizes,
                                            const DescriptionIndices &indices) {
    auto stsc = Atom::create("stsc");
    write_u32(stsc->payload, 0);
    uint32_t count = 0;
    for (size_t i = 0; i < sizes.size(); ++i) {
        if (i == 0 || sizes[i] != sizes[i - 1]) ++count;
    }
    write_u32(stsc->payload, count);
    for (size_t i = 0; i < sizes.size(); ++i) {
        if (i != 0 && sizes[i] == sizes[i - 1]) continue;
        write_u32(stsc->payload, static_cast<uint32_t>(i + 1));
        write_u32(stsc->payload, 1);
        write_u32(stsc->payload, indices.at(sizes[i]));
    }
    return stsc;
}

// stsz: JPEG sizes.
static std::unique_ptr<Atom> build_stsz_img(const std::vector<ChapterImageSample> &samples) {
    auto stsz = Atom::create("stsz");
    auto &p = stsz->payload;

    write_u8(p, 0);
    write_u24(p, 0);

    write_u32(p, 0);  // variable size
    write_u32(p, samples.size());

    for (auto &s : samples) {
        write_u32(p, s.data.size());
    }

    return stsz;
}

// stco: patched later.
static std::unique_ptr<Atom> build_stco_img(uint32_t count) {
    auto stco = Atom::create("stco");
    auto &p = stco->payload;

    write_u8(p, 0);
    write_u24(p, 0);
    write_u32(p, count);

    for (uint32_t i = 0; i < count; ++i) {
        write_u32(p, 0);
    }

    return stco;
}

ImageSampleTable build_image_stbl(const std::vector<ChapterImageSample> &samples,
                                  uint32_t track_timescale, uint32_t total_ms, std::string *failure_reason) {
    if (samples.empty()) return {};
    std::vector<ImageSize> sizes;
    DescriptionIndices indices;
    for (size_t i = 0; i < samples.size(); ++i) {
        const auto &image = samples[i];
        auto frame = inspect_jpeg_frame(image.data);
        std::string problem = chapter_jpeg_problem(frame);
        if (!problem.empty()) {
            std::string message = "Chapter image " + std::to_string(i + 1) + " at " +
                std::to_string(image.start_ms) + " ms uses " + problem +
                ". Timed artwork requires an 8-bit baseline sequential JPEG (SOF0), 4:2:0.";
            if (image.preserve_embedded_encoding && frame && frame->is_progressive_420()) {
                CH_LOG("warn", message << " Preserving the existing chapter image.");
            } else {
                if (failure_reason) *failure_reason = message;
                CH_LOG("error", message);
                return {};
            }
        }
        sizes.emplace_back(frame->width, frame->height);
        indices.try_emplace(sizes.back(), 0);
    }
    auto stsd = Atom::create("stsd");
    write_u32(stsd->payload, 0);
    write_u32(stsd->payload, static_cast<uint32_t>(indices.size()));
    uint32_t next_index = 1;
    for (auto &[size, index] : indices) {
        index = next_index++;
        stsd->add(build_jpeg_sample_entry(size.first, size.second));
    }
    auto stbl = Atom::create("stbl");
    stbl->add(std::move(stsd));
    stbl->add(build_stts_img(samples, track_timescale, total_ms));
    stbl->add(build_stss_img(static_cast<uint32_t>(samples.size())));
    stbl->add(build_stsc_img(sizes, indices));
    stbl->add(build_stsz_img(samples));
    stbl->add(build_stco_img(static_cast<uint32_t>(samples.size())));
    return {sizes.front().first, sizes.front().second, std::move(stbl)};
}
