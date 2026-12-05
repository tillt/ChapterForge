//
//  chapterforge.hpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//

#pragma once
#include <cstdint>
#include <stdint.h>
#include <string>
#include <vector>

#include "chapter_image_sample.hpp"
#include "chapter_text_sample.hpp"
#include "metadata_set.hpp"

namespace chapterforge {

/// @defgroup api ChapterForge Public API
/// Public, supported C++ interfaces for muxing chapters into M4A files.
/// @{

/**
 * @brief Result object with success flag and optional error message.
 *
 * When `ok == true`, `message` is empty. On failure, `message` contains a short description of
 * what went wrong (e.g., failure to parse input, open files, or validate images).
 */
struct Status {
    bool ok{false};
    std::string message;
};

/**
 * @brief Return the ChapterForge library version string.
 *
 * Follows the same formatting as the CLI banner (e.g. `v0.12` or `v0.12+abcd123`).
 */
std::string version_string();  ///< @ingroup api

/// Mux AAC input + chapter/text/image metadata into an M4A file (JSON driven).
Status mux_file_to_m4a(const std::string &input_audio_path,
                          const std::string &chapter_json_path, const std::string &output_path,
                          bool fast_start = true);  ///< @ingroup api

/// Mux AAC input + in-memory chapter data (titles + images + metadata).
Status mux_file_to_m4a(const std::string &input_audio_path,
                          const std::vector<ChapterTextSample> &text_chapters,
                          const std::vector<ChapterImageSample> &image_chapters,
                          const MetadataSet &metadata, const std::string &output_path,
                          bool fast_start = true);  ///< @ingroup api

/// @overload status-returning without images.
Status mux_file_to_m4a(const std::string &input_audio_path,
                          const std::vector<ChapterTextSample> &text_chapters,
                          const MetadataSet &metadata, const std::string &output_path,
                          bool fast_start = true);  ///< @ingroup api

/// @overload status-returning without metadata (reuses source ilst if any).
Status mux_file_to_m4a(const std::string &input_audio_path,
                          const std::vector<ChapterTextSample> &text_chapters,
                          const std::vector<ChapterImageSample> &image_chapters,
                          const std::string &output_path,
                          bool fast_start = true);  ///< @ingroup api

/**
 * @brief Mux AAC input + in-memory chapter data (with optional URL track).
 *
 * @param input_audio_path Path to AAC (ADTS) or MP4/M4A containing AAC.
 * @param text_chapters Chapter titles (text/start_ms; href unused here).
 * @param url_chapters Optional URL track; set href per sample; text (or url_text in JSON) is
 *        optional and defaults to empty to match Apple-authored files. Leave empty to skip the URL track.
 * @param image_chapters Optional JPEG data per chapter; leave empty to omit the image track.
 * @param output_path Destination .m4a file.
 * @param fast_start When true, places moov ahead of mdat.
 */
Status mux_file_to_m4a(const std::string &input_audio_path,
                          const std::vector<ChapterTextSample> &text_chapters,
                          const std::vector<ChapterTextSample> &url_chapters,
                          const std::vector<ChapterImageSample> &image_chapters,
                          const std::string &output_path,
                          bool fast_start = true);  ///< @ingroup api

/**
 * @brief Variant with explicit metadata; otherwise identical to the overload above.
 *
 * @param input_audio_path Path to AAC (ADTS) or MP4/M4A containing AAC.
 * @param text_chapters Chapter titles (text/start_ms; href optional).
 * @param url_chapters Optional URL track (href/text per sample); leave empty to omit.
 * @param image_chapters Optional 8-bit baseline sequential 4:2:0 JPEGs. Invalid samples are identified by image number and start time in Status.message.
 * @param metadata Top-level metadata; reused from input ilst if empty.
 * @param output_path Destination .m4a file.
 * @param fast_start When true, places moov ahead of mdat.
 */
Status mux_file_to_m4a(const std::string &input_audio_path,
                          const std::vector<ChapterTextSample> &text_chapters,
                          const std::vector<ChapterTextSample> &url_chapters,
                          const std::vector<ChapterImageSample> &image_chapters,
                          const MetadataSet &metadata, const std::string &output_path,
                          bool fast_start = true);  ///< @ingroup api

/**
 * @brief Parse an existing M4A/MP4 file and return its chapter data.
 *
 * Extracts chapter titles, optional URL samples (tx3g + href), chapter images (MJPEG samples),
 * and top-level metadata (ilst if present). Does not decode audio.
 *
 * On success `status.ok == true` and the vectors are filled; on failure `status.ok == false` and
 * `status.message` contains a short description.
 */
struct ReadResult {
    Status status;
    std::vector<ChapterTextSample> titles;
    std::vector<ChapterTextSample> urls;
    std::vector<ChapterImageSample> images;
    MetadataSet metadata;
};

ReadResult read_m4a(const std::string &path);  ///< @ingroup api

/// @}

}  // namespace chapterforge
