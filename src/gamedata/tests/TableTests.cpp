// SPDX-License-Identifier: MIT
#include "gamedata/Table.h"

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <cstdint>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace cm::gamedata;

namespace
{

struct Row
{
    std::uint32_t id = 0;
    std::uint32_t value = 0;
    std::string_view text;
};

} // namespace

BOOST_AUTO_TEST_SUITE(table)

BOOST_AUTO_TEST_CASE(nothing_in_it)
{
    Table<Row> const empty;
    BOOST_TEST(empty.find(0) == nullptr);
    BOOST_TEST(empty.rows().empty());
    BOOST_TEST(Table<Row>{std::vector<Row>{}}.find(1) == nullptr);
}

BOOST_AUTO_TEST_CASE(every_id_and_no_other)
{
    std::mt19937 random{7}; // NOLINT: the same each time
    for (std::size_t const count : {1U, 2U, 3U, 7U, 8U, 9U, 1000U, 5000U})
        for (std::uint32_t const spread : {1U, 2U, 1024U, 65536U, 0U}) // 0: anywhere
        {
            std::unordered_map<std::uint32_t, std::uint32_t> known;
            std::vector<Row> rows;
            while (rows.size() < count)
            {
                auto const id = spread == 0 ? static_cast<std::uint32_t>(random()) : static_cast<std::uint32_t>(rows.size()) * spread;
                if (known.emplace(id, static_cast<std::uint32_t>(rows.size())).second)
                    rows.push_back({id, static_cast<std::uint32_t>(rows.size()), {}});
            }
            Table<Row> const table{rows};
            BOOST_TEST(table.size() == count);
            std::size_t wrong = 0;
            for (auto const& [id, value] : known)
            {
                auto const* const row = table.find(id);
                wrong += row == nullptr || row->id != id || row->value != value ? 1 : 0;
                wrong += (table.find(id + 1) != nullptr) != known.contains(id + 1) ? 1 : 0;
            }
            for (std::uint32_t const id : {0U, 1U, 0xFFFFFFFFU, 0x80000000U})
                wrong += (table.find(id) != nullptr) != known.contains(id) ? 1 : 0;
            BOOST_TEST(wrong == 0U, count << " rows, " << spread);
        }
}

BOOST_AUTO_TEST_CASE(in_the_order_of_the_ids)
{
    Table<Row> const table{{{5, 1, {}}, {2, 2, {}}, {9, 3, {}}, {2, 4, {}}}};
    std::vector<std::uint32_t> ids;
    for (auto const& row : table.rows())
        ids.push_back(row.id);
    BOOST_TEST((ids == std::vector<std::uint32_t>{2, 2, 5, 9}));
    BOOST_TEST(table.find(2)->value == 2U); // the first given
}

BOOST_AUTO_TEST_CASE(its_texts_stay_where_they_are)
{
    Strings strings;
    std::vector<Row> rows;
    std::string const huge(200'000, 'h');
    std::size_t total = 0;
    for (std::uint32_t id = 0; id < 3000; ++id)
    {
        auto const text = id == 1500 ? huge : "text " + std::to_string(id);
        total += text.size();
        rows.push_back({id, 0, strings.keep(text)});
    }
    BOOST_TEST(strings.keep("").empty());
    BOOST_TEST(strings.memory() >= total);
    BOOST_TEST(strings.memory() < total + (1U << 17)); // little is lost
    Table<Row> first{std::move(rows), std::move(strings)};
    Table<Row> table;
    table = std::move(first);
    std::size_t wrong = 0;
    for (auto const& row : table.rows())
        wrong += row.text != (row.id == 1500 ? huge : "text " + std::to_string(row.id)) ? 1 : 0;
    BOOST_TEST(wrong == 0U);
    BOOST_TEST(table.memory() >= total + 3000 * sizeof(Row));
}

BOOST_AUTO_TEST_CASE(read_by_many_at_once)
{
    std::vector<Row> rows;
    for (std::uint32_t id = 0; id < 2000; ++id)
        rows.push_back({id * 3, id, {}});
    Table<Row> const table{std::move(rows)};
    std::atomic<std::uint32_t> wrong{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&] {
            for (std::uint32_t id = 0; id < 6000; ++id)
                if (auto const* const row = table.find(id); (row != nullptr) != (id % 3 == 0) || (row != nullptr && row->value != id / 3))
                    ++wrong;
        });
    for (auto& thread : threads)
        thread.join();
    BOOST_TEST(wrong == 0U);
}

BOOST_AUTO_TEST_SUITE_END()
