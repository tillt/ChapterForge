#include <cstdint>
#include <filesystem>
#include <iostream>
#include <vector>

#include "aac_extractor.hpp"
#include "parser_test_utils.hpp"

using namespace parser_test_utils;

namespace {

std::vector<uint8_t> make_alac_stsd() {
    std::vector<uint8_t> entry;
    write_u32_be(entry, 16);
    write_u32_be(entry, 'alac');
    write_u32_be(entry, 0);
    write_u32_be(entry, 0);

    std::vector<uint8_t> payload(4, 0);  // version/flags
    write_u32_be(payload, 1);            // entry_count
    payload.insert(payload.end(), entry.begin(), entry.end());
    return payload;
}

std::vector<uint8_t> make_stsc(uint32_t samples_per_chunk) {
    std::vector<uint8_t> payload(4, 0);  // version/flags
    write_u32_be(payload, 1);            // entry_count
    write_u32_be(payload, 1);            // first_chunk
    write_u32_be(payload, samples_per_chunk);
    write_u32_be(payload, 1);  // sample_description_index
    return payload;
}

std::vector<uint8_t> make_stsz(const std::vector<uint32_t> &sizes) {
    std::vector<uint8_t> payload(4, 0);  // version/flags
    write_u32_be(payload, 0);            // variable sample sizes
    write_u32_be(payload, static_cast<uint32_t>(sizes.size()));
    for (const uint32_t size : sizes) {
        write_u32_be(payload, size);
    }
    return payload;
}

std::vector<uint8_t> make_stco(uint32_t offset) {
    std::vector<uint8_t> payload(4, 0);  // version/flags
    write_u32_be(payload, 1);            // entry_count
    write_u32_be(payload, offset);
    return payload;
}

std::vector<uint8_t> make_co64(uint64_t offset) {
    std::vector<uint8_t> payload(4, 0);  // version/flags
    write_u32_be(payload, 1);            // entry_count
    write_u64_be(payload, offset);
    return payload;
}

std::vector<uint8_t> make_file(uint64_t chunk_offset, bool use_co64) {
    std::vector<uint8_t> stbl;
    append_atom(stbl, 'stsd', make_alac_stsd());
    append_atom(stbl, 'stts', make_stts(2, 4096));
    append_atom(stbl, 'stsc', make_stsc(2));
    append_atom(stbl, 'stsz', make_stsz({3, 4, 8}));
    if (use_co64) {
        append_atom(stbl, 'co64', make_co64(chunk_offset));
    } else {
        append_atom(stbl, 'stco', make_stco(static_cast<uint32_t>(chunk_offset)));
    }

    const auto mdia = make_mdia(44100, 8192, stbl, 'soun');
    std::vector<uint8_t> file;
    append_atom(file, 'moov', make_moov(make_trak(mdia)));
    const std::vector<uint8_t> media = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    append_atom(file, 'mdat', media);
    return file;
}

}  // namespace

int main() {
    for (const bool use_co64 : {false, true}) {
        auto provisional = make_file(0, use_co64);
        const uint64_t mdat_payload_offset = provisional.size() - 15;
        const auto fixture = write_temp_file(make_file(mdat_payload_offset, use_co64),
                                             use_co64 ? "alac_extractor_co64_unit.m4a"
                                                      : "alac_extractor_stco_unit.m4a");

        const auto extracted = extract_from_mp4(fixture.string());
        std::filesystem::remove(fixture);
        if (!extracted) {
            std::cerr << "[aac_extractor_unit] extraction failed\n";
            return 1;
        }
        if (extracted->frames.size() != 2 || extracted->sizes != std::vector<uint32_t>({3, 4}) ||
            extracted->stsz_payload.size() != 20) {
            std::cerr << "[aac_extractor_unit] unaddressed stsz entry was not normalized\n";
            return 2;
        }
        if (extracted->frames[0] != std::vector<uint8_t>({1, 2, 3}) ||
            extracted->frames[1] != std::vector<uint8_t>({4, 5, 6, 7})) {
            std::cerr << "[aac_extractor_unit] addressable sample data mismatch\n";
            return 3;
        }
    }
    return 0;
}
