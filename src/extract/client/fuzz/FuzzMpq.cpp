// SPDX-License-Identifier: MIT
#include "extract/client/Mpq.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

// Any bytes; and the same as an archive whose header is right and whose tables are the input's, ciphered as the archives'
// are, so that the files are reached.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace cm::extract;
    Bytes const any(data, data + size);
    static_cast<void>(Mpq::parse(any));
    constexpr std::size_t slots = 4;
    constexpr std::size_t blocks = 4;
    constexpr std::size_t tables = (slots + blocks) * 16;
    if (size < tables)
        return 0;
    Bytes archive{'M', 'P', 'Q', 0x1A, 32, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0, 0, 96, 0, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0};
    archive.insert(archive.end(), any.begin(), any.end());
    auto const at = [&](std::size_t from) { return std::span{archive}.subspan(from, slots * 16); };
    mpq_crypt::encrypt(at(32), mpq_crypt::hash("(hash table)", mpq_crypt::Hash::key));
    mpq_crypt::encrypt(at(96), mpq_crypt::hash("(block table)", mpq_crypt::Hash::key));
    if (auto const mpq = Mpq::parse(archive))
    {
        static_cast<void>(mpq->names());
        for (std::uint32_t block = 0; block < blocks; ++block)
            static_cast<void>(mpq->read(block, "World\\a.adt"));
    }
    return 0;
}
