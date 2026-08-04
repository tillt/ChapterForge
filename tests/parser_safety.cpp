#include "parser.hpp"
#include "parser_test_utils.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace parser_test_utils;

namespace {

void write_u32(std::ofstream &out, uint32_t v) {
    uint8_t b[4] = {static_cast<uint8_t>((v >> 24) & 0xFF), static_cast<uint8_t>((v >> 16) & 0xFF),
                    static_cast<uint8_t>((v >> 8) & 0xFF), static_cast<uint8_t>(v & 0xFF)};
    out.write(reinterpret_cast<char *>(b), 4);
}

void write_u64(std::ofstream &out, uint64_t v) {
    write_u32(out, static_cast<uint32_t>(v >> 32));
    write_u32(out, static_cast<uint32_t>(v & 0xFFFFFFFF));
}
// Build a truncated file whose first atom claims a payload beyond the end of the file. The parser
// should reject it and still return without crashing.
bool make_huge_atom_file(const std::filesystem::path &p) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    const uint32_t huge_size = 0x20000010;
    write_u32(out, huge_size);
    out.write("mdat", 4);
    // No payload is written; the top-level file bound must reject the atom.
    return true;
}

// Build a valid sparse file with an mdat payload larger than 512 MB followed by a small moov.
// ChapterForge only seeks across mdat, so large lossless media must not trip the buffered-atom
// safety limit.
bool make_large_mdat_file(const std::filesystem::path &p) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    constexpr uint64_t payload_size = 512ull * 1024 * 1024 + 4096;
    write_u32(out, 1);  // extended-size atom
    out.write("mdat", 4);
    write_u64(out, payload_size + 16);
    out.seekp(static_cast<std::streamoff>(payload_size - 1), std::ios::cur);
    out.put(0);

    std::vector<uint8_t> stbl;
    append_atom(stbl, 'stsd', make_stsd());
    append_atom(stbl, 'stts', make_stts(1, 4096));
    append_atom(stbl, 'stsc', make_stsc_empty());
    append_atom(stbl, 'stsz', make_stsz(1, 1));
    append_atom(stbl, 'stco', make_stco_empty());
    const auto mdia = make_mdia(44100, 4096, stbl, 'soun');
    auto moov_payload = make_moov(make_trak(mdia));
    std::vector<uint8_t> meta(4, 0);  // version/flags
    append_atom(meta, 'ilst', std::vector<uint8_t>{0});
    std::vector<uint8_t> udta;
    append_atom(udta, 'meta', meta);
    append_atom(moov_payload, 'udta', udta);
    std::vector<uint8_t> moov;
    append_atom(moov, 'moov', moov_payload);
    out.write(reinterpret_cast<const char *>(moov.data()),
              static_cast<std::streamsize>(moov.size()));
    return static_cast<bool>(out);
}

bool make_zero_sized_moov_file(const std::filesystem::path &p) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    std::vector<uint8_t> stbl;
    append_atom(stbl, 'stsd', make_stsd());
    append_atom(stbl, 'stts', make_stts(1, 1024));
    append_atom(stbl, 'stsc', make_stsc_empty());
    append_atom(stbl, 'stsz', make_stsz(1, 1));
    append_atom(stbl, 'stco', make_stco_empty());
    const auto payload = make_moov(make_trak(make_mdia(44100, 1024, stbl, 'soun')));
    write_u32(out, 0);  // extends to end of file
    out.write("moov", 4);
    out.write(reinterpret_cast<const char *>(payload.data()),
              static_cast<std::streamsize>(payload.size()));
    return static_cast<bool>(out);
}

// Build a moov/trak hierarchy where the child overflows its parent. Parser should clamp and exit.
bool make_overflow_child_file(const std::filesystem::path &p) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    // moov size 32 bytes, child claims 40 -> will be clamped to fit.
    write_u32(out, 32);
    out.write("moov", 4);
    write_u32(out, 40);
    out.write("trak", 4);
    // Fill remaining bytes with zeros.
    char padding[32] = {};
    out.write(padding, sizeof(padding));
    return true;
}

int run_case(const std::filesystem::path &p, bool (*builder)(const std::filesystem::path &)) {
    if (!builder(p)) {
        std::cerr << "[parser_safety] failed to build fixture at " << p << "\n";
        return 2;
    }
    auto parsed = parse_mp4(p.string());
    std::filesystem::remove(p);
    if (!parsed) {
        std::cerr << "[parser_safety] parse_mp4 returned nullopt for " << p << "\n";
        return 3;
    }
    // We only care that parsing completed without blowing up. Sample tables may be empty.
    return 0;
}

}  // namespace

int main() {
    const auto tmp = std::filesystem::temp_directory_path();
    const auto huge_atom = tmp / "parser_huge_atom.mp4";
    const auto overflow = tmp / "parser_overflow_child.mp4";
    const auto large_mdat = tmp / "parser_large_mdat.mp4";
    const auto zero_sized_moov = tmp / "parser_zero_sized_moov.mp4";

    int rc = run_case(huge_atom, make_huge_atom_file);
    if (rc != 0) {
        return rc;
    }
    rc = run_case(overflow, make_overflow_child_file);
    if (rc != 0) {
        return rc;
    }

    if (!make_large_mdat_file(large_mdat)) {
        std::cerr << "[parser_safety] failed to build large-mdat fixture\n";
        return 4;
    }
    auto parsed = parse_mp4(large_mdat.string());
    std::filesystem::remove(large_mdat);
    if (!parsed || parsed->audio_timescale != 44100 || parsed->stsd.empty()) {
        std::cerr << "[parser_safety] failed to parse moov after large mdat\n";
        return 5;
    }
    if (!make_zero_sized_moov_file(zero_sized_moov)) {
        std::cerr << "[parser_safety] failed to build zero-sized moov fixture\n";
        return 6;
    }
    parsed = parse_mp4(zero_sized_moov.string());
    std::filesystem::remove(zero_sized_moov);
    if (!parsed || parsed->audio_timescale != 44100 || parsed->stsd.empty()) {
        std::cerr << "[parser_safety] failed to parse zero-sized moov\n";
        return 7;
    }
    return 0;
}
