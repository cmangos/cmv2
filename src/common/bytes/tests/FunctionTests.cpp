// SPDX-License-Identifier: MIT
// Ours is tested everywhere, also where the standard one is used.
#include <boost/test/unit_test.hpp>

#include <cm/bytes/Function.h>

#include <memory>
#include <string>
#include <tuple>

namespace
{
int twice(int value)
{
    return 2 * value;
}
template <class Signature>
struct Ours
{
    using Type = cm::detail::MoveOnlyFunction<Signature>;
};
template <class Signature>
struct Used
{
    using Type = cm::move_only_function<Signature>;
};
struct WithOurs
{
    template <class S>
    using Function = Ours<S>::Type;
};
struct WithUsed
{
    template <class S>
    using Function = Used<S>::Type;
};
using Both = std::tuple<WithOurs, WithUsed>;
} // namespace

BOOST_AUTO_TEST_SUITE(move_only_functions)

BOOST_AUTO_TEST_CASE_TEMPLATE(they_hold_what_cannot_be_copied, With, Both)
{
    using Function = With::template Function<int(int)>;
    Function function = [owned = std::make_unique<int>(40), calls = 0](int value) mutable { return *owned + value + calls++; };
    BOOST_TEST(function(2) == 42);
    BOOST_TEST(function(2) == 43); // it keeps its state
    Function moved = std::move(function);
    BOOST_TEST(moved(2) == 44);
    moved = &twice;
    BOOST_TEST(moved(4) == 8);
}

BOOST_AUTO_TEST_CASE_TEMPLATE(empty_ones_say_so, With, Both)
{
    using Function = With::template Function<void()>;
    BOOST_TEST(!Function{});
    BOOST_TEST(!Function{nullptr});
    BOOST_TEST(!Function{static_cast<void (*)()>(nullptr)});
    BOOST_TEST((Function{} == nullptr));
    Function function = [] {};
    BOOST_TEST(static_cast<bool>(function));
    function = nullptr;
    BOOST_TEST(!function);
}

BOOST_AUTO_TEST_CASE_TEMPLATE(arguments_travel_as_they_are, With, Both)
{
    using Taking = With::template Function<std::string(std::unique_ptr<int>, std::string&)>;
    std::string changed;
    Taking taking = [](std::unique_ptr<int> number, std::string& out) {
        out = "seen";
        return std::to_string(*number);
    };
    BOOST_TEST(taking(std::make_unique<int>(7), changed) == "7");
    BOOST_TEST(changed == "seen");
    using Ignoring = With::template Function<void(int)>; // what it returns is dropped
    Ignoring ignoring = &twice;
    ignoring(1);
}

BOOST_AUTO_TEST_SUITE_END()
