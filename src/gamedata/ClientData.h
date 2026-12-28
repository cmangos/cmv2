// SPDX-License-Identifier: MIT
// client.db, as the server reads it: once, at its start, one version of the game. What is read is then in memory
// (Table.h); no question is ever put to the database while people play.
//
//     auto client = gamedata::ClientData::open("data/client", link::Expansion::wotlk, "frFR");
//     if (!client)
//         return cm::unexpected(client.error());       // what lacks, and the command that makes it
//     auto races = client->read<gamedata::ChrRace>();   // a Table<ChrRace>
//
// Each service reads the tables it needs, and no other. The database is made by cm_extract, run by the user: never by the
// server, which only reads it.
#pragma once

#include "gamedata/Description.h"
#include "gamedata/Table.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::gamedata
{

class ClientData
{
public:
    // `root`: where cm_extract writes. The texts are in `language` ("frFR") where the database has them, else in English,
    // else in any language it has. An error says what is wrong and what to type.
    [[nodiscard]] static cm::expected<ClientData, std::string> open(std::filesystem::path const& root, link::Expansion version,
                                                                    std::string_view language = "enUS");

    ClientData(ClientData&&) noexcept;
    ClientData& operator=(ClientData&&) noexcept;
    ClientData(ClientData const&) = delete;
    ClientData& operator=(ClientData const&) = delete;
    ~ClientData(); // the tables read stay

    [[nodiscard]] link::Expansion version() const noexcept;
    // Those of its texts, the first looked at first.
    [[nodiscard]] std::span<const std::string> languages() const noexcept;

    // The rows of this version; none when it has not the table. All the tables are read as at the moment of open(), even if
    // cm_extract writes meanwhile. What would change the client's rows before anyone sees them has its place here, once they
    // are read and before the Table is made.
    template <Described Row>
    [[nodiscard]] cm::expected<Table<Row>, std::string> read()
    {
        static constexpr auto table = Row::table();
        std::vector<Row> rows;
        Strings strings;
        Rows const into{.all = &rows,
                        .reserve = [](void* all, std::size_t count) { static_cast<std::vector<Row>*>(all)->reserve(count); },
                        .add = [](void* all, std::uint32_t id) -> void* {
                            auto& row = static_cast<std::vector<Row>*>(all)->emplace_back();
                            row.id = id;
                            return &row;
                        },
                        .at = [](void* all, std::size_t row) -> void* { return &(*static_cast<std::vector<Row>*>(all))[row]; }};
        if (auto const done = read(table.name, table.columns, into, strings); !done)
            return cm::unexpected(done.error());
        return Table<Row>{std::move(rows), std::move(strings)};
    }

private:
    struct Open;
    // A std::vector of rows whose type is not told.
    struct Rows
    {
        void* all = nullptr;
        void (*reserve)(void* all, std::size_t count) = nullptr;
        void* (*add)(void* all, std::uint32_t id) = nullptr;
        void* (*at)(void* all, std::size_t row) = nullptr;
    };

    explicit ClientData(std::unique_ptr<Open> open) noexcept;
    [[nodiscard]] cm::expected<void, std::string> read(std::string_view table, std::span<const Column> columns, Rows const& into,
                                                       Strings& strings);

    std::unique_ptr<Open> m_open;
};

} // namespace cm::gamedata
