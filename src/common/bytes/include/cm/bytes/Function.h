// SPDX-License-Identifier: MIT
// cm::move_only_function: that of C++23, or ours where the standard library does not have it yet (that of Apple).
#pragma once

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <version>

namespace cm
{

namespace detail
{

// What our code uses of it: a function that is owned, moved and called; calling an empty one is an error.
template <class Signature>
class MoveOnlyFunction;

template <class R, class... Args>
class MoveOnlyFunction<R(Args...)>
{
public:
    MoveOnlyFunction() noexcept = default;
    MoveOnlyFunction(std::nullptr_t) noexcept {} // NOLINT(google-explicit-constructor): as the standard one

    template <class F>
        requires(!std::is_same_v<std::remove_cvref_t<F>, MoveOnlyFunction> && std::is_invocable_r_v<R, std::decay_t<F>&, Args...>)
    MoveOnlyFunction(F&& function) // NOLINT(google-explicit-constructor,bugprone-forwarding-reference-overload): the same
    {
        // An empty function makes an empty one.
        if constexpr (requires { function == nullptr; })
            if (function == nullptr)
                return;
        m_held = std::make_unique<Held<std::decay_t<F>>>(std::in_place, std::forward<F>(function));
    }

    R operator()(Args... args) { return m_held->call(std::forward<Args>(args)...); }
    explicit operator bool() const noexcept { return m_held != nullptr; }
    friend bool operator==(MoveOnlyFunction const& function, std::nullptr_t) noexcept { return !function; }

private:
    struct Base
    {
        Base() = default;
        Base(Base const&) = delete;
        Base& operator=(Base const&) = delete;
        virtual ~Base() = default;
        virtual R call(Args... args) = 0;
    };
    template <class F>
    struct Held final : Base
    {
        template <class G>
        Held(std::in_place_t /*make*/, G&& from) : function(std::forward<G>(from))
        {
        }
        R call(Args... args) override { return std::invoke_r<R>(function, std::forward<Args>(args)...); }
        F function;
    };
    std::unique_ptr<Base> m_held;
};

} // namespace detail

#if defined(__cpp_lib_move_only_function) && __cpp_lib_move_only_function >= 202110L
using std::move_only_function;
#else
template <class Signature>
using move_only_function = detail::MoveOnlyFunction<Signature>;
#endif

} // namespace cm
