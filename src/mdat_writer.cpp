//
//  mdat_writer.cpp
//  ChapterForge
//
//  Created by Till Toenshoff on 12/9/25.
//  Copyright © 2025 Till Toenshoff. All rights reserved.
//

#include "mdat_writer.hpp"

#include <limits>
#include <stdexcept>

uint64_t media_payload_size(
    const std::vector<std::vector<uint8_t>> &audio_samples,
    const std::vector<std::vector<std::vector<uint8_t>>> &text_tracks_samples,
    const std::vector<std::vector<uint8_t>> &image_samples) {
    uint64_t size = 0;
    auto add_samples = [&](const std::vector<std::vector<uint8_t>> &samples) {
        for (const auto &sample : samples) {
            if (sample.size() > std::numeric_limits<uint64_t>::max() - size) {
                throw std::runtime_error("media payload size overflow");
            }
            size += sample.size();
        }
    };
    add_samples(audio_samples);
    for (const auto &track : text_tracks_samples) {
        add_samples(track);
    }
    add_samples(image_samples);
    return size;
}

uint64_t mdat_header_size(uint64_t payload_size) {
    return payload_size <= std::numeric_limits<uint32_t>::max() - 8 ? 8 : 16;
}

// Write the mdat box and collect relative offsets for each track.
MdatOffsets write_mdat(
    std::ofstream &out, const std::vector<std::vector<uint8_t>> &audio_samples,
    const std::vector<std::vector<std::vector<uint8_t>>> &text_tracks_samples,
    const std::vector<std::vector<uint8_t>> &image_samples,
    const std::vector<uint32_t> &audio_chunk_sizes,
    const std::vector<std::vector<uint32_t>> &text_chunk_sizes,
    const std::vector<uint32_t> &image_chunk_sizes) {
    MdatOffsets result;

    // Start of mdat box.
    uint64_t mdat_header_pos = out.tellp();

    const uint64_t payload_size =
        media_payload_size(audio_samples, text_tracks_samples, image_samples);
    const uint64_t header_size = mdat_header_size(payload_size);
    if (header_size == 8) {
        uint8_t header[8] = {0, 0, 0, 0, 'm', 'd', 'a', 't'};
        out.write(reinterpret_cast<char *>(header), 8);
    } else {
        uint8_t header[16] = {0, 0, 0, 1, 'm', 'd', 'a', 't', 0, 0, 0, 0, 0, 0, 0, 0};
        out.write(reinterpret_cast<char *>(header), 16);
    }

    // Payload begins right after 'mdat'
    uint64_t payload_start = out.tellp();
    result.payload_start = payload_start;

    auto write_track = [&](const std::vector<std::vector<uint8_t>> &samples,
                           const std::vector<uint32_t> &chunk_sizes,
                           std::vector<uint64_t> &offsets) {
        if (samples.empty()) {
            return;
        }

        // default: one sample per chunk when no plan is provided.
        std::vector<uint32_t> plan =
            chunk_sizes.empty() ? std::vector<uint32_t>(samples.size(), 1) : chunk_sizes;

        size_t sample_index = 0;
        for (uint32_t chunk_size : plan) {
            if (sample_index >= samples.size()) {
                break;
            }
            uint64_t pos = out.tellp();
            uint64_t rel = static_cast<uint64_t>(pos) - payload_start;
            offsets.push_back(rel);

            for (uint32_t i = 0; i < chunk_size && sample_index < samples.size(); ++i) {
                const auto &sample = samples[sample_index++];
                out.write(reinterpret_cast<const char *>(sample.data()), sample.size());
            }
        }

        // Write any stragglers if plan was shorter than sample count.
        if (sample_index < samples.size()) {
            uint64_t pos = out.tellp();
            uint64_t rel = static_cast<uint64_t>(pos) - payload_start;
            offsets.push_back(rel);
            for (; sample_index < samples.size(); ++sample_index) {
                const auto &sample = samples[sample_index];
                out.write(reinterpret_cast<const char *>(sample.data()), sample.size());
            }
        }
    };

    // Apple convention: audio first, then text tracks, then image.
    write_track(audio_samples, audio_chunk_sizes, result.audio_offsets);
    for (size_t i = 0; i < text_tracks_samples.size(); ++i) {
        std::vector<uint64_t> offsets;
        const auto &samples = text_tracks_samples[i];
        const auto &plan =
            (i < text_chunk_sizes.size()) ? text_chunk_sizes[i] : std::vector<uint32_t>();
        write_track(samples, plan, offsets);
        result.text_offsets.push_back(std::move(offsets));
    }
    write_track(image_samples, image_chunk_sizes, result.image_offsets);

    // Patch mdat size field.
    uint64_t end_pos = out.tellp();
    uint64_t box_size = end_pos - mdat_header_pos;

    out.seekp(mdat_header_pos);
    if (header_size == 8) {
        uint32_t size32 = static_cast<uint32_t>(box_size);
        uint8_t size_bytes[4] = {
            static_cast<uint8_t>((size32 >> 24) & 0xFF),
            static_cast<uint8_t>((size32 >> 16) & 0xFF),
            static_cast<uint8_t>((size32 >> 8) & 0xFF), static_cast<uint8_t>(size32 & 0xFF)};
        out.write(reinterpret_cast<char *>(size_bytes), 4);
    } else {
        uint8_t size_bytes[8] = {
            static_cast<uint8_t>((box_size >> 56) & 0xFF),
            static_cast<uint8_t>((box_size >> 48) & 0xFF),
            static_cast<uint8_t>((box_size >> 40) & 0xFF),
            static_cast<uint8_t>((box_size >> 32) & 0xFF),
            static_cast<uint8_t>((box_size >> 24) & 0xFF),
            static_cast<uint8_t>((box_size >> 16) & 0xFF),
            static_cast<uint8_t>((box_size >> 8) & 0xFF), static_cast<uint8_t>(box_size & 0xFF)};
        out.seekp(mdat_header_pos + std::streamoff(8));
        out.write(reinterpret_cast<char *>(size_bytes), 8);
    }
    out.seekp(end_pos);

    return result;
}

namespace {

void collect_chunk_offset_atoms(Atom *atom, std::vector<Atom *> &out) {
    if (!atom) {
        return;
    }
    if (atom->type == fourcc("stco") || atom->type == fourcc("co64")) {
        out.push_back(atom);
    }
    for (auto &child : atom->children) {
        collect_chunk_offset_atoms(child.get(), out);
    }
}

uint32_t payload_u32(const std::vector<uint8_t> &payload, size_t pos) {
    return (static_cast<uint32_t>(payload[pos]) << 24) |
           (static_cast<uint32_t>(payload[pos + 1]) << 16) |
           (static_cast<uint32_t>(payload[pos + 2]) << 8) | payload[pos + 3];
}

void patch_chunk_offset_table(Atom *atom, const std::vector<uint64_t> &offsets,
                              uint64_t mdat_payload_start) {
    if (!atom) {
        return;
    }
    auto &p = atom->payload;

    if (p.size() < 8) {
        return;
    }

    const bool is_co64 = atom->type == fourcc("co64");
    const size_t width = is_co64 ? 8 : 4;
    const uint32_t declared_count = payload_u32(p, 4);
    if (declared_count > (p.size() - 8) / width || offsets.size() < declared_count) {
        throw std::runtime_error("chunk offset table/count mismatch");
    }

    size_t pos = 8;
    for (uint32_t i = 0; i < declared_count; ++i) {
        if (offsets[i] > std::numeric_limits<uint64_t>::max() - mdat_payload_start) {
            throw std::runtime_error("chunk offset overflow");
        }
        const uint64_t absolute = offsets[i] + mdat_payload_start;
        if (!is_co64 && absolute > std::numeric_limits<uint32_t>::max()) {
            throw std::runtime_error("stco offset exceeds 32 bits");
        }
        for (size_t byte = 0; byte < width; ++byte) {
            const unsigned shift = static_cast<unsigned>((width - byte - 1) * 8);
            p[pos + byte] = static_cast<uint8_t>((absolute >> shift) & 0xFF);
        }
        pos += width;
    }
}

}  // namespace

void promote_stco_to_co64(Atom *root) {
    std::vector<Atom *> atoms;
    collect_chunk_offset_atoms(root, atoms);
    for (Atom *atom : atoms) {
        if (atom->type != fourcc("stco") || atom->payload.size() < 8) {
            continue;
        }
        const uint32_t count = payload_u32(atom->payload, 4);
        if (count > (atom->payload.size() - 8) / 4) {
            throw std::runtime_error("invalid stco table");
        }
        std::vector<uint8_t> promoted;
        promoted.reserve(8 + static_cast<size_t>(count) * 8);
        promoted.insert(promoted.end(), atom->payload.begin(), atom->payload.begin() + 8);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t value = payload_u32(atom->payload, 8 + static_cast<size_t>(i) * 4);
            write_u64(promoted, value);
        }
        atom->type = fourcc("co64");
        atom->payload = std::move(promoted);
    }
}

// Patch all stco/co64 tables (audio, text tracks, images) found under moov.
void patch_all_stco(Atom *moov, const MdatOffsets &offs, bool patch_audio) {
    if (!moov) { return; }
    std::vector<Atom *> offset_atoms;
    collect_chunk_offset_atoms(moov, offset_atoms);
    size_t idx = 0;
    if (patch_audio && offset_atoms.size() > idx) {
        patch_chunk_offset_table(offset_atoms[idx], offs.audio_offsets, offs.payload_start);
    }
    idx += 1;
    for (size_t t = 0; t < offs.text_offsets.size() && idx < offset_atoms.size(); ++t, ++idx) {
        patch_chunk_offset_table(offset_atoms[idx], offs.text_offsets[t], offs.payload_start);
    }
    if (idx < offset_atoms.size() && !offs.image_offsets.empty()) {
        patch_chunk_offset_table(offset_atoms[idx], offs.image_offsets, offs.payload_start);
    }
}

// Compute offsets without writing an mdat (used for fast layout calculations).
MdatOffsets compute_mdat_offsets( uint64_t payload_start,
                                 const std::vector<std::vector<uint8_t>> &audio_samples,
                                 const std::vector<std::vector<std::vector<uint8_t>>> &text_tracks_samples,
                                 const std::vector<std::vector<uint8_t>> &image_samples,
                                 const std::vector<uint32_t> &audio_chunk_sizes,
                                 const std::vector<std::vector<uint32_t>> &text_chunk_sizes,
                                 const std::vector<uint32_t> &image_chunk_sizes) {
    MdatOffsets result;
    result.payload_start = payload_start;
    uint64_t cursor = payload_start;

    auto compute_track = [&](const std::vector<std::vector<uint8_t>> &samples,
                             const std::vector<uint32_t> &chunk_sizes,
                             std::vector<uint64_t> &offsets) {
        if (samples.empty()) { return; }
        std::vector<uint32_t> plan = chunk_sizes.empty() ? std::vector<uint32_t>(samples.size(), 1) : chunk_sizes;
        size_t sample_index = 0;
        for (uint32_t chunk_size : plan) {
            if (sample_index >= samples.size()) { break; }
            offsets.push_back(cursor - payload_start);
            for (uint32_t i = 0; i < chunk_size && sample_index < samples.size(); ++i, ++sample_index) {
                cursor += samples[sample_index].size();
            }
        }
        if (sample_index < samples.size()) {
            offsets.push_back(cursor - payload_start);
            for (; sample_index < samples.size(); ++sample_index) { cursor += samples[sample_index].size(); }
        }
    };

    compute_track(audio_samples, audio_chunk_sizes, result.audio_offsets);
    for (size_t i = 0; i < text_tracks_samples.size(); ++i) {
        std::vector<uint64_t> offsets;
        const auto &samples = text_tracks_samples[i];
        const auto &plan = (i < text_chunk_sizes.size()) ? text_chunk_sizes[i] : std::vector<uint32_t>();
        compute_track(samples, plan, offsets);
        result.text_offsets.push_back(std::move(offsets));
    }
    compute_track(image_samples, image_chunk_sizes, result.image_offsets);

    return result;
}
