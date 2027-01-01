// SPDX-License-Identifier: MIT
// The cases of a long program, in several parts that run at the same time: CM_TEST_PART="2/5" keeps the second case of each five, in
// their order. ctest starts them all (cm_add_test, PARTS): together, they are the whole program. Without the variable, every case runs.
//
// To include in the file that defines BOOST_TEST_MODULE, after Boost.Test. Each case stands alone: its directory, its ports, its services.
#pragma once

#include <boost/test/framework.hpp>
#include <boost/test/tree/observer.hpp>
#include <boost/test/tree/test_case_counter.hpp>
#include <boost/test/tree/test_unit.hpp>
#include <boost/test/tree/traverse.hpp>
#include <boost/test/tree/visitor.hpp>
#include <boost/test/unit_test_suite.hpp>

#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>

namespace cm::test
{

struct Part
{
    std::size_t number = 1; // from 1
    std::size_t of = 1;
};

// Anything else than a part is an error: a program that would quietly run nothing is worse than one that fails.
inline Part read_part(std::string_view text)
{
    Part out;
    auto const slash = text.find('/');
    auto const read = [](std::string_view digits, std::size_t& to) {
        auto const [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), to);
        return error == std::errc{} && end == digits.data() + digits.size();
    };
    if (slash == std::string_view::npos || !read(text.substr(0, slash), out.number) || !read(text.substr(slash + 1), out.of) || out.number < 1 || out.number > out.of)
        throw std::invalid_argument{"CM_TEST_PART is no part, as 2/5: " + std::string{text}};
    return out;
}

// Before the first case, once Boost.Test knows which ones were asked for.
class KeepsItsPart
{
public:
    KeepsItsPart()
    {
        auto const* const given = std::getenv("CM_TEST_PART");
        if (given == nullptr)
            return;
        Keeper keeper{read_part(given)};
        boost::unit_test::traverse_test_tree(boost::unit_test::framework::master_test_suite().p_id, keeper);
        if (keeper.kept == 0)
            throw std::invalid_argument{"no case in this part: more parts than cases"};
    }

private:
    struct Keeper : boost::unit_test::test_tree_visitor
    {
        explicit Keeper(Part const& its) : part(its) {}
        void visit(boost::unit_test::test_case const& one) override
        {
            if (seen++ % part.of == part.number - 1)
                ++kept;
            else
                boost::unit_test::framework::get(one.p_id, boost::unit_test::TUT_CASE).p_run_status.value = boost::unit_test::test_unit::RS_DISABLED;
        }
        Part part;
        std::size_t seen = 0;
        std::size_t kept = 0;
    };
};

BOOST_TEST_GLOBAL_FIXTURE(KeepsItsPart);

} // namespace cm::test
