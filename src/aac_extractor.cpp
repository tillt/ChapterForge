//
//  aac_extractor.cpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//

#include "aac_extractor.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <limits>
#include <optional>
#include <cstring>

#include "logging.hpp"
#include "mp4_atoms.hpp"
#include "mp4a_builder.hpp"
#include "parser.hpp"

namespace {

constexpr uint8_t kAdtsSyncByte = 0xFF;
constexpr uint8_t kAdtsSyncMask = 0xF0;
constexpr uint8_t kAdtsSyncPattern = 0xF0;
constexpr size_t kAdtsHeaderNoCrc = 7;
constexpr size_t kAdtsHeaderWithCrc = 9;
constexpr size_t kEsdsVersionFlagsSize = 4;
constexpr size_t kStszHeaderSize = 12;
constexpr size_t kStscHeaderSize = 8;
constexpr size_t kStscEntrySize = 12;
constexpr size_t kEsdsTagLengthFieldMaxBytes = 4;

}  // namespace

AacExtractResult extract_adts_frames(const std::vector<uint8_t> &data) {
    AacExtractResult out;

    size_t i = 0;
    while (i + 7 < data.size()) {
        if (data[i] == kAdtsSyncByte && (data[i + 1] & kAdtsSyncMask) == kAdtsSyncPattern) {
            uint32_t len =
                ((data[i + 3] & 0x03) << 11) | (data[i + 4] << 3) | ((data[i + 5] & 0xE0) >> 5);

            if (len < 7 || i + len > data.size()) {
                i++;
                continue;
            }

            // Parse header for config on first frame.
            if (out.frames.empty()) {
                uint8_t profile = (data[i + 2] >> 6) & 0x03;
                out.audio_object_type = profile + 1;  // 1=MAIN,2=LC,...
                out.sampling_index = (data[i + 2] >> 2) & 0x0F;
                out.channel_config = ((data[i + 2] & 0x01) << 2) | ((data[i + 3] >> 6) & 0x03);

                static const uint32_t sf_table[16] = {96000, 88200, 64000, 48000, 44100, 32000,
                                                      24000, 22050, 16000, 12000, 11025, 8000,
                                                      7350,  0,     0,     0};
                out.sample_rate = out.sampling_index < 16 ? sf_table[out.sampling_index] : 0;
            }

            // strip ADTS header (7 or 9 bytes depending on CRC)
            bool protection_absent = (data[i + 1] & 0x01);
            size_t header_size = protection_absent ? kAdtsHeaderNoCrc : kAdtsHeaderWithCrc;
            if (len <= header_size) {
                i++;
                continue;
            }

            size_t payload_len = len - header_size;
            std::vector<uint8_t> frame(payload_len);
            std::copy_n(data.begin() + i + header_size, payload_len, frame.begin());

            out.frames.emplace_back(std::move(frame));
            out.sizes.push_back(static_cast<uint32_t>(payload_len));

            i += len;
        } else {
            i++;
        }
    }

    return out;
}
// Helpers for MP4 extraction (from container)
static std::optional<std::vector<uint32_t>> parse_stsz_sizes(
    const std::vector<uint8_t> &stsz_payload) {
    if (stsz_payload.size() < kStszHeaderSize) {
        return std::nullopt;
    }
    const uint8_t *p = stsz_payload.data();
    uint32_t sample_size = (p[4] << 24) | (p[5] << 16) | (p[6] << 8) | p[7];
    uint32_t sample_count = (p[8] << 24) | (p[9] << 16) | (p[10] << 8) | p[11];
    std::vector<uint32_t> sizes;
    if (sample_size != 0) {
        sizes.assign(sample_count, sample_size);
        return sizes;
    }
    if (stsz_payload.size() < kStszHeaderSize + sample_count * 4) {
        return std::nullopt;
    }
    sizes.reserve(sample_count);
    size_t pos = kStszHeaderSize;
    for (uint32_t i = 0; i < sample_count; ++i) {
        uint32_t s = (p[pos] << 24) | (p[pos + 1] << 16) | (p[pos + 2] << 8) | p[pos + 3];
        sizes.push_back(s);
        pos += 4;
    }
    return sizes;
}

static void parse_esds_audio_cfg(const std::vector<uint8_t> &stsd_payload, Mp4aConfig &cfg) {
    for (size_t i = 0; i + 8 <= stsd_payload.size();) {
        uint32_t size = (stsd_payload[i] << 24) | (stsd_payload[i + 1] << 16) |
                        (stsd_payload[i + 2] << 8) | stsd_payload[i + 3];
        uint32_t type = (stsd_payload[i + 4] << 24) | (stsd_payload[i + 5] << 16) |
                        (stsd_payload[i + 6] << 8) | stsd_payload[i + 7];
        if (size < 8) {
            break;
        }
        if (type == fourcc("esds")) {
            size_t pos = i + 8 + kEsdsVersionFlagsSize;  // skip version/flags
            while (pos + 2 < stsd_payload.size()) {
                uint8_t tag = stsd_payload[pos++];
                uint32_t len = 0;
                for (int j = 0; j < static_cast<int>(kEsdsTagLengthFieldMaxBytes) &&
                                pos < stsd_payload.size();
                     ++j) {
                    uint8_t b = stsd_payload[pos++];
                    len = (len << 7) | (b & 0x7F);
                    if ((b & 0x80) == 0) {
                        break;
                    }
                }
                if (tag == 0x05 && pos + len <= stsd_payload.size() && len >= 2) {
                    uint8_t b0 = stsd_payload[pos];
                    uint8_t b1 = stsd_payload[pos + 1];
                    uint8_t aot = (b0 >> 3) & 0x1F;
                    uint8_t sf_idx = ((b0 & 0x07) << 1) | ((b1 >> 7) & 0x01);
                    uint8_t ch_cfg = (b1 >> 3) & 0x0F;
                    cfg.audio_object_type = aot;
                    cfg.sampling_index = sf_idx;
                    cfg.channel_config = ch_cfg;
                    static const uint32_t sf_table[16] = {96000, 88200, 64000, 48000, 44100, 32000,
                                                          24000, 22050, 16000, 12000, 11025, 8000,
                                                          7350,  0,     0,     0};
                    if (sf_idx < 16) {
                        cfg.sample_rate = sf_table[sf_idx];
                    }
                    break;
                }
                pos += len;
            }
            break;
        }
        i += size;
    }
}

static std::vector<uint32_t> derive_chunk_plan(const std::vector<uint8_t> &stsc_payload,
                                               uint32_t chunk_count) {
    std::vector<uint32_t> plan;
    if (stsc_payload.size() < kStscHeaderSize + kStscEntrySize) {
        return plan;
    }
    uint32_t entry_count = (stsc_payload[4] << 24) | (stsc_payload[5] << 16) |
                           (stsc_payload[6] << 8) | stsc_payload[7];
    size_t pos = kStscHeaderSize;
    for (uint32_t i = 0; i < entry_count; ++i) {
        if (pos + kStscEntrySize > stsc_payload.size()) {
            break;
        }
        uint32_t first_chunk = (stsc_payload[pos] << 24) | (stsc_payload[pos + 1] << 16) |
                               (stsc_payload[pos + 2] << 8) | stsc_payload[pos + 3];
        uint32_t samples_per_chunk = (stsc_payload[pos + 4] << 24) | (stsc_payload[pos + 5] << 16) |
                                     (stsc_payload[pos + 6] << 8) | stsc_payload[pos + 7];
        uint32_t next_first = 0;
        if (i + 1 < entry_count && pos + kStscEntrySize <= stsc_payload.size() - 4) {
            next_first = (stsc_payload[pos + 12] << 24) | (stsc_payload[pos + 13] << 16) |
                         (stsc_payload[pos + 14] << 8) | (stsc_payload[pos + 15]);
        }
        if (first_chunk == 0 || first_chunk > chunk_count || samples_per_chunk == 0) {
            return {};
        }
        const uint32_t run_end = next_first > 0 ? next_first - 1 : chunk_count;
        if (run_end < first_chunk || run_end > chunk_count) {
            return {};
        }
        for (uint32_t chunk = first_chunk; chunk <= run_end; ++chunk) {
            plan.push_back(samples_per_chunk);
        }
        pos += 12;
    }
    return plan.size() == chunk_count ? plan : std::vector<uint32_t>{};
}

static uint32_t stts_sample_count(const std::vector<uint8_t> &stts_payload) {
    if (stts_payload.size() < 8) {
        return 0;
    }
    const uint32_t entry_count = (stts_payload[4] << 24) | (stts_payload[5] << 16) |
                                 (stts_payload[6] << 8) | stts_payload[7];
    if (entry_count > (stts_payload.size() - 8) / 8) {
        return 0;
    }
    uint64_t count = 0;
    for (uint32_t i = 0; i < entry_count; ++i) {
        const size_t pos = 8 + static_cast<size_t>(i) * 8;
        const uint32_t run_count = (stts_payload[pos] << 24) | (stts_payload[pos + 1] << 16) |
                                   (stts_payload[pos + 2] << 8) | stts_payload[pos + 3];
        count += run_count;
        if (count > std::numeric_limits<uint32_t>::max()) {
            return 0;
        }
    }
    return static_cast<uint32_t>(count);
}

static bool normalize_stsz(std::vector<uint8_t> &payload, uint32_t sample_count) {
    if (payload.size() < kStszHeaderSize) {
        return false;
    }
    payload[8] = static_cast<uint8_t>((sample_count >> 24) & 0xFF);
    payload[9] = static_cast<uint8_t>((sample_count >> 16) & 0xFF);
    payload[10] = static_cast<uint8_t>((sample_count >> 8) & 0xFF);
    payload[11] = static_cast<uint8_t>(sample_count & 0xFF);
    const uint32_t fixed_size = (payload[4] << 24) | (payload[5] << 16) | (payload[6] << 8) |
                                payload[7];
    if (fixed_size == 0) {
        payload.resize(kStszHeaderSize + static_cast<size_t>(sample_count) * 4);
    }
    return true;
}

std::optional<AacExtractResult> extract_from_mp4(const std::string &path) {
    const auto t0 = std::chrono::steady_clock::now();
    CH_LOG("debug", "mp4 reuse start: " << path);
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        CH_LOG("debug", "Failed to open MP4: " << path << " (errno=" << errno
                                               << " msg=" << std::strerror(errno) << ")");
        return std::nullopt;
    }

    // Measure file size for safety bounds.
    f.seekg(0, std::ios::end);
    const auto file_size = static_cast<uint64_t>(f.tellg());
    f.seekg(0, std::ios::beg);
    if (file_size == 0) {
        CH_LOG("error", "Empty or unreadable MP4: " << path);
        return std::nullopt;
    }
    const auto t_open = std::chrono::steady_clock::now();
    CH_LOG("debug", "calling parse_mp4 size=" << file_size << " path=" << path);
    auto parsed_opt = parse_mp4(path);
    if (!parsed_opt) {
        CH_LOG("error", "Failed to parse MP4 (required moov/stbl atoms not found): " << path);
        return std::nullopt;
    }
    CH_LOG("debug", "mp4 parsed optional has value for " << path);
    ParsedMp4 &parsed = *parsed_opt;
    CH_LOG("debug", "mp4 parsed: stco=" << parsed.stco.size() << " co64=" << parsed.co64.size()
                                        << " stsc=" << parsed.stsc.size()
                                        << " stsz=" << parsed.stsz.size()
                                        << " stsd=" << parsed.stsd.size());
    if ((parsed.stco.empty() && parsed.co64.empty()) || parsed.stsc.empty() ||
        parsed.stsz.empty() || parsed.stsd.empty() || parsed.stts.empty()) {
        CH_LOG("error", "Missing required stbl atoms (stco/co64/stsc/stsz/stsd/stts) in "
                            << path);
        return std::nullopt;
    }

    auto sizes_opt = parse_stsz_sizes(parsed.stsz);
    if (!sizes_opt) {
        return std::nullopt;
    }
    auto sizes = std::move(*sizes_opt);
    if (sizes.empty()) {
        return std::nullopt;
    }
    // Sanity: bound sample count to reasonable size relative to file.
    if (sizes.size() > file_size / 8) {  // heuristic: avg sample >= 8 bytes
        CH_LOG("error", "Unreasonable sample count (" << sizes.size()
                                                      << "); aborting parse for " << path);
        return std::nullopt;
    }

    const auto read_be32 = [](const std::vector<uint8_t> &payload, size_t pos) {
        return (static_cast<uint32_t>(payload[pos]) << 24) |
               (static_cast<uint32_t>(payload[pos + 1]) << 16) |
               (static_cast<uint32_t>(payload[pos + 2]) << 8) | payload[pos + 3];
    };
    const auto read_be64 = [&](const std::vector<uint8_t> &payload, size_t pos) {
        return (static_cast<uint64_t>(read_be32(payload, pos)) << 32) |
               read_be32(payload, pos + 4);
    };

    const bool uses_co64 = !parsed.co64.empty();
    const auto &offset_payload = uses_co64 ? parsed.co64 : parsed.stco;
    if (offset_payload.size() < 8) {
        return std::nullopt;
    }
    const uint32_t chunk_count = read_be32(offset_payload, 4);
    const uint64_t offset_width = uses_co64 ? 8 : 4;
    const uint64_t offsets_expected = 8ull + offset_width * chunk_count;
    if (offsets_expected > offset_payload.size()) {
        CH_LOG("error", (uses_co64 ? "co64" : "stco")
                            << " table truncated: size=" << offset_payload.size()
                            << " expected>=" << offsets_expected);
        return std::nullopt;
    }
    std::vector<uint64_t> chunk_offsets;
    chunk_offsets.reserve(chunk_count);
    for (uint32_t i = 0; i < chunk_count; ++i) {
        const size_t pos = 8 + static_cast<size_t>(i) * offset_width;
        chunk_offsets.push_back(uses_co64 ? read_be64(offset_payload, pos)
                                         : read_be32(offset_payload, pos));
    }

    std::vector<uint32_t> chunk_plan = derive_chunk_plan(parsed.stsc, chunk_count);
    if (chunk_plan.empty()) {
        return std::nullopt;
    }
    uint64_t mapped_samples = 0;
    for (const uint32_t samples_per_chunk : chunk_plan) {
        mapped_samples += samples_per_chunk;
    }
    const uint32_t timed_samples = stts_sample_count(parsed.stts);
    if (mapped_samples == 0 || mapped_samples > std::numeric_limits<uint32_t>::max() ||
        sizes.size() < mapped_samples || timed_samples != mapped_samples) {
        CH_LOG("error", "inconsistent audio sample tables: stsz=" << sizes.size()
                                                                    << " mapped=" << mapped_samples
                                                                    << " timed=" << timed_samples);
        return std::nullopt;
    }
    if (sizes.size() > mapped_samples) {
        CH_LOG("debug", "normalizing " << (sizes.size() - mapped_samples)
                                         << " unaddressed stsz entries");
        sizes.resize(static_cast<size_t>(mapped_samples));
        if (!normalize_stsz(parsed.stsz, static_cast<uint32_t>(mapped_samples))) {
            return std::nullopt;
        }
    }

    CH_LOG("debug", "mp4 reuse: sizes=" << sizes.size() << " chunks=" << chunk_count
                                        << " offsets=" << (uses_co64 ? "co64" : "stco")
                                        << " stsc_bytes=" << parsed.stsc.size()
                                        << " file_size=" << file_size);

    // Validate stsc table size matches entry count (12 bytes each after header).
    if (parsed.stsc.size() < 8) {
        return std::nullopt;
    }
    uint32_t stsc_entries =
        (parsed.stsc[4] << 24) | (parsed.stsc[5] << 16) | (parsed.stsc[6] << 8) | parsed.stsc[7];
    uint64_t stsc_expected = 8ull + 12ull * stsc_entries;
    if (parsed.stsc.size() < stsc_expected || stsc_expected > file_size) {
        CH_LOG("error", "stsc table truncated: size=" << parsed.stsc.size()
                                                      << " expected>=" << stsc_expected);
        return std::nullopt;
    }
    CH_LOG("debug", "mp4 reuse: chunk_count=" << chunk_count << " stsc_entries=" << stsc_entries
                                             << " chunk_plan=" << chunk_plan.size());

    const auto t_parse = std::chrono::steady_clock::now();

    std::vector<std::vector<uint8_t>> frames;
    frames.reserve(sizes.size());
    size_t sample_idx = 0;
    for (uint32_t chunk_idx = 0; chunk_idx < chunk_count; ++chunk_idx) {
        const uint64_t chunk_offset = chunk_offsets[chunk_idx];
        uint32_t samples_in_chunk = chunk_plan[chunk_idx];
        uint64_t chunk_size = 0;
        for (uint32_t i = 0; i < samples_in_chunk; ++i) {
            chunk_size += sizes[sample_idx + i];
        }
        if (chunk_size == 0) {
            break;
        }

        // Bounds guard: chunk must fit in file.
        if (chunk_offset > file_size || chunk_size > file_size - chunk_offset) {
            CH_LOG("error", "Chunk exceeds file size: offset=" << chunk_offset
                                                               << " size=" << chunk_size
                                                               << " file_size=" << file_size);
            break;
        }

        std::vector<uint8_t> chunk(static_cast<size_t>(chunk_size));
        f.seekg(static_cast<std::streamoff>(chunk_offset), std::ios::beg);
        f.read(reinterpret_cast<char *>(chunk.data()), static_cast<std::streamsize>(chunk_size));
        if (f.gcount() != static_cast<std::streamsize>(chunk_size)) {
            break;
        }
        size_t offset = 0;
        for (uint32_t i = 0; i < samples_in_chunk && sample_idx < sizes.size(); ++i, ++sample_idx) {
            uint32_t s = sizes[sample_idx];
            if (offset + s > chunk.size()) {
                CH_LOG("error", "sample range exceeds chunk: offset=" << offset
                                                                      << " size=" << s
                                                                      << " chunk=" << chunk.size());
                break;
            }
            frames.emplace_back(chunk.begin() + offset, chunk.begin() + offset + s);
            offset += s;
        }
    }

    const auto t_samples = std::chrono::steady_clock::now();

    if (frames.size() != sizes.size()) {
        return std::nullopt;
    }

    AacExtractResult out;
    out.frames = std::move(frames);
    out.sizes = sizes;
    out.chunk_sizes = chunk_plan;
    out.sample_rate = parsed.audio_timescale;
    Mp4aConfig cfg;
    cfg.sample_rate = parsed.audio_timescale;
    parse_esds_audio_cfg(parsed.stsd, cfg);
    if (cfg.sample_rate) {
        out.sample_rate = cfg.sample_rate;
    }
    out.channel_config = cfg.channel_count;
    out.sampling_index = cfg.sampling_index;
    out.audio_object_type = cfg.audio_object_type;
    out.stsd_payload = parsed.stsd;
    out.stts_payload = parsed.stts;
    out.stsc_payload = parsed.stsc;
    out.stsz_payload = parsed.stsz;
    out.stco_payload = parsed.stco;
    out.co64_payload = parsed.co64;
    out.meta_payload = parsed.meta_payload;
    out.ilst_payload = parsed.ilst_payload;
    const auto t_done = std::chrono::steady_clock::now();
    const auto open_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(t_open - t0).count();
    const auto parse_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(t_parse - t_open).count();
    const auto samples_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(t_samples - t_parse).count();
    const auto total_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(t_done - t0).count();
    CH_LOG("debug", "mp4 reuse timings ms: open=" << open_ms << " parse=" << parse_ms
                                                  << " samples=" << samples_ms
                                                  << " total=" << total_ms);
    return out;
}
