// SPDX-License-Identifier: MIT
// Small clients made by the tests, in the three versions: their program and their archives. Nothing of
// Blizzard's in them.
#pragma once

#include "extract/client/Mpq.h"

#include <cm/bytes/Writer.h>
#include <cm/link/Expansion.h>

#include <bzlib.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::extract::test
{

struct Stored
{
    Bytes bytes;
    std::uint32_t flags = 0; // compressed, encrypted, fixed_key, single_unit, deleted
    std::uint32_t language = 0; // Windows's number; 0: the neutral one
    bool bzip2 = false; // compressed with it, not with zlib
};

// An archive (version 1, sectors of 1 KiB), with its (listfile).
inline Bytes make_mpq(std::map<std::string, Stored> files, bool list = true)
{
    using namespace mpq_crypt;
    constexpr std::size_t sector = 1024;
    if (list)
    {
        Bytes names;
        for (auto const& [name, file] : files)
            for (char const c : name + "\r\n")
                names.push_back(static_cast<std::uint8_t>(c));
        files["(listfile)"] = {names, mpq_flag::compressed, 0, false};
    }
    std::size_t slots = 4;
    while (slots < files.size() * 2)
        slots *= 2;
    Bytes out(32);
    auto const u32 = [](Bytes& to, std::uint64_t value) {
        for (int b = 0; b < 4; ++b)
            to.push_back(static_cast<std::uint8_t>(value >> (8 * b)));
    };
    auto const deflated = [](std::span<const std::uint8_t> in, bool bzip2) {
        if (bzip2)
        {
            Bytes made(in.size() + in.size() / 100 + 601);
            made[0] = 0x10;
            Bytes source{in.begin(), in.end()};
            auto packed = static_cast<unsigned>(made.size() - 1);
            BZ2_bzBuffToBuffCompress(reinterpret_cast<char*>(made.data() + 1), &packed, reinterpret_cast<char*>(source.data()),
                                     static_cast<unsigned>(source.size()), 1, 0, 0);
            made.resize(packed + 1);
            return made.size() < in.size() ? made : source;
        }
        auto size = compressBound(static_cast<uLong>(in.size()));
        Bytes made(size + 1);
        made[0] = 2;
        compress(made.data() + 1, &size, in.data(), static_cast<uLong>(in.size()));
        made.resize(size + 1);
        return made.size() < in.size() ? made : Bytes(in.begin(), in.end());
    };
    std::vector<std::array<std::uint32_t, 4>> table(slots, {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF});
    Bytes blocks;
    std::uint32_t block = 0;
    for (auto const& [name, file] : files)
    {
        auto place = hash(name, Hash::place) & (slots - 1);
        while (table[place][3] != 0xFFFFFFFF)
            place = (place + 1) & (slots - 1);
        table[place] = {hash(name, Hash::name_a), hash(name, Hash::name_b), file.language, block++};

        auto const at = out.size();
        auto key = hash(std::string_view{name}.substr(name.find_last_of('\\') + 1), Hash::key);
        if ((file.flags & mpq_flag::fixed_key) != 0)
            key = (key + static_cast<std::uint32_t>(at)) ^ static_cast<std::uint32_t>(file.bytes.size());
        bool const encrypted = (file.flags & mpq_flag::encrypted) != 0;
        bool const packed = (file.flags & mpq_flag::compressed) != 0;
        Bytes body;
        if ((file.flags & mpq_flag::single_unit) != 0)
        {
            body = packed ? deflated(file.bytes, file.bzip2) : file.bytes;
            if (encrypted)
                encrypt(body, key);
        }
        else
        {
            Bytes starts;
            Bytes sectors;
            auto const count = (file.bytes.size() + sector - 1) / sector;
            auto const head = packed ? (count + 1) * 4 : 0;
            for (std::size_t i = 0; i < count; ++i)
            {
                auto const in = std::span{file.bytes}.subspan(i * sector,
                                                              std::min(sector, file.bytes.size() - i * sector));
                auto piece = packed ? deflated(in, file.bzip2) : Bytes(in.begin(), in.end());
                if (encrypted)
                    encrypt(piece, key + static_cast<std::uint32_t>(i));
                if (packed)
                    u32(starts, head + sectors.size());
                sectors.insert(sectors.end(), piece.begin(), piece.end());
            }
            if (packed)
                u32(starts, head + sectors.size());
            if (encrypted)
                encrypt(starts, key - 1);
            body = starts;
            body.insert(body.end(), sectors.begin(), sectors.end());
        }
        out.insert(out.end(), body.begin(), body.end());
        u32(blocks, at);
        u32(blocks, body.size());
        u32(blocks, file.bytes.size());
        u32(blocks, file.flags | mpq_flag::exists);
    }
    Bytes names;
    for (auto const& slot : table)
        for (auto const word : slot)
            u32(names, word);
    encrypt(names, hash("(hash table)", Hash::key));
    encrypt(blocks, hash("(block table)", Hash::key));
    Bytes head{'M', 'P', 'Q', 0x1A};
    u32(head, 32);
    u32(head, out.size() + names.size() + blocks.size());
    u32(head, 1U << 16); // version 1; sectors of 512 << 1
    u32(head, out.size());
    u32(head, out.size() + names.size());
    u32(head, slots);
    u32(head, block);
    std::ranges::copy(head, out.begin());
    out.insert(out.end(), names.begin(), names.end());
    out.insert(out.end(), blocks.begin(), blocks.end());
    return out;
}

inline Bytes make_program(std::uint16_t major, std::uint16_t minor, std::uint16_t patch, std::uint16_t build)
{
    Bytes out(500, 0x90);
    bytes::Writer w{16};
    w.u32(0xFEEF04BD);
    w.u32(0x10000);
    w.u16(minor), w.u16(major), w.u16(build), w.u16(patch);
    auto const mark = std::move(w).take();
    std::ranges::copy(mark, out.begin() + 333);
    return out;
}

inline void write_file(std::filesystem::path const& path, Bytes const& bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary}.write(reinterpret_cast<char const*>(bytes.data()),
                                                static_cast<std::streamsize>(bytes.size()));
}

// A client: every archive it always has, empty but for what is put in them.
struct Client
{
    link::Expansion expansion;
    std::map<std::string, std::map<std::string, Stored>> archives; // by name in Data

    // The archives that hold them, from the first read, by what a test wants to do with them.
    std::string patch = "patch-2.MPQ";
    std::string old_patch = "patch.MPQ";
    std::string world;  // where the terrain is
    std::string tables; // and the tables

    static constexpr std::uint32_t flags = mpq_flag::compressed;

    explicit Client(link::Expansion e) : expansion{e}
    {
        std::vector<std::string> names;
        switch (expansion)
        {
        case link::Expansion::classic:
            names = {"patch-2.MPQ", "patch.MPQ", "terrain.MPQ", "wmo.MPQ", "dbc.MPQ"};
            world = "terrain.MPQ";
            tables = "dbc.MPQ";
            break;
        case link::Expansion::tbc:
            names = {"patch-2.MPQ", "patch.MPQ", "expansion.MPQ", "common.MPQ", "enUS/patch-enUS-2.MPQ",
                     "enUS/patch-enUS.MPQ", "enUS/locale-enUS.MPQ", "enUS/expansion-locale-enUS.MPQ"};
            world = "common.MPQ";
            tables = "enUS/locale-enUS.MPQ";
            break;
        case link::Expansion::wotlk:
            names = {"patch-3.MPQ", "patch-2.MPQ", "patch.MPQ", "expansion.MPQ", "lichking.MPQ", "common.MPQ",
                     "common-2.MPQ", "enUS/patch-enUS-3.MPQ", "enUS/patch-enUS-2.MPQ", "enUS/patch-enUS.MPQ",
                     "enUS/locale-enUS.MPQ", "enUS/expansion-locale-enUS.MPQ", "enUS/lichking-locale-enUS.MPQ"};
            world = "lichking.MPQ";
            tables = "enUS/locale-enUS.MPQ";
            break;
        }
        for (auto const& name : names)
            archives[name];
    }

    void put(std::string const& archive, std::string const& name, Bytes bytes, std::uint32_t with = flags)
    {
        archives[archive][name] = {std::move(bytes), with, 0, false};
    }
    void table(std::string const& name, Bytes bytes)
    {
        put(tables, "DBFilesClient\\" + name + ".dbc", std::move(bytes), flags | mpq_flag::encrypted);
    }

    void write(std::filesystem::path const& dir) const
    {
        switch (expansion)
        {
        case link::Expansion::classic: write_file(dir / "WoW.exe", make_program(1, 12, 1, 5875)); break;
        case link::Expansion::tbc: write_file(dir / "Wow.exe", make_program(2, 4, 3, 8606)); break;
        case link::Expansion::wotlk: write_file(dir / "Wow.exe", make_program(3, 3, 5, 12340)); break;
        }
        for (auto const& [name, files] : archives)
            write_file(dir / "Data" / name, make_mpq(files));
    }
};

} // namespace cm::extract::test
