// SPDX-License-Identifier: MIT
#include <cm/supervise/Process.h>

#include "WindowsHandles.h"

#include <algorithm>
#include <array>
#include <memory>
#include <system_error>

namespace cm::supervise
{

namespace
{

std::string last_error()
{
    return std::system_category().message(static_cast<int>(::GetLastError()));
}

std::wstring wide(std::string_view text)
{
    int const size = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(std::max(size, 0)), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

// A program gets one line of text and cuts it itself: written so that it finds the same words (the rules of
// CommandLineToArgvW: backslashes count only before a quote).
void add_word(std::wstring& line, std::wstring const& word)
{
    if (!line.empty())
        line += L' ';
    line += L'"';
    std::size_t backslashes = 0;
    for (wchar_t const c : word)
    {
        if (c == L'\\')
        {
            ++backslashes;
            continue;
        }
        line.append(c == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
        backslashes = 0;
        line += c;
    }
    line.append(2 * backslashes, L'\\');
    line += L'"';
}

// The same place as `ours`, for the child to inherit; nowhere when we have none (a service).
Handle inherited(DWORD ours)
{
    HANDLE copy = nullptr;
    auto const from = ::GetStdHandle(ours);
    if (from != nullptr && from != INVALID_HANDLE_VALUE &&
        ::DuplicateHandle(::GetCurrentProcess(), from, ::GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS))
        return Handle{copy};
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    return Handle{::CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr)};
}

// A pipe of max_launch_input holds it all: nothing waits.
class HeldPipe final : public HeldInput
{
public:
    HeldPipe(Handle write, std::string text) : m_write(std::move(write)), m_text(std::move(text)) {}
    cm::expected<void, std::string> give() override
    {
        DWORD written = 0;
        bool const given = m_text.empty() ||
            (::WriteFile(m_write.get(), m_text.data(), static_cast<DWORD>(m_text.size()), &written, nullptr) != 0 && written == m_text.size());
        auto const error = given ? DWORD{ERROR_SUCCESS} : ::GetLastError();
        m_write.reset();
        if (given || error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA) // the program is gone
            return {};
        return cm::unexpected(std::system_category().message(static_cast<int>(error)));
    }

private:
    Handle m_write;
    std::string m_text;
};

} // namespace

cm::expected<Launched, std::string> launch(LaunchSpec const& spec)
{
    auto const name = spec.program.u8string();
    auto const failed = [&](std::string const& why) {
        return cm::unexpected("cannot start " + std::string{name.begin(), name.end()} + ": " + why);
    };
    if (spec.input.size() > max_launch_input)
        return failed("too much to write on its standard input");

    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    Handle input;
    Handle held;
    {
        // Written before the child exists: a pipe of this size holds it.
        HANDLE read = nullptr;
        HANDLE write = nullptr;
        if (!::CreatePipe(&read, &write, &inherit, static_cast<DWORD>(max_launch_input)))
            return failed(last_error());
        input.reset(read);
        Handle ours{write};
        DWORD written = 0;
        if (spec.hold_input)
            held = std::move(ours);
        else if (!spec.input.empty() &&
            (!::WriteFile(write, spec.input.data(), static_cast<DWORD>(spec.input.size()), &written, nullptr) ||
                written != spec.input.size()))
            return failed(last_error());
    }
    Handle output;
    Handle errors;
    if (spec.output.empty())
    {
        output = inherited(STD_OUTPUT_HANDLE);
        errors = inherited(STD_ERROR_HANDLE);
    }
    else
    {
        // Only at its end, as others may write there too. Its folder says who may read it.
        output.reset(::CreateFileW(spec.output.c_str(), FILE_APPEND_DATA | SYNCHRONIZE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inherit, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (output.get() == INVALID_HANDLE_VALUE)
            return cm::unexpected("cannot open " + spec.output.string() + ": " + last_error());
    }

    // It inherits these three, and nothing else of ours: not a port we listen on, not a file.
    std::vector<HANDLE> handles{input.get(), output.get()};
    if (errors && errors.get() != INVALID_HANDLE_VALUE)
        handles.push_back(errors.get());
    SIZE_T size = 0;
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> memory(size);
    auto* const attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    if (!::InitializeProcThreadAttributeList(attributes, 1, 0, &size))
        return failed(last_error());
    struct Deleted
    {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        explicit Deleted(LPPROC_THREAD_ATTRIBUTE_LIST of) noexcept : list(of) {}
        Deleted(Deleted const&) = delete;
        Deleted& operator=(Deleted const&) = delete;
        ~Deleted() { ::DeleteProcThreadAttributeList(list); }
    } const deleted{attributes};
    if (!::UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(),
            handles.size() * sizeof(HANDLE), nullptr, nullptr))
        return failed(last_error());

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.get();
    startup.StartupInfo.hStdOutput = output.get();
    startup.StartupInfo.hStdError = handles.size() > 2 ? errors.get() : output.get();
    startup.lpAttributeList = attributes;

    std::wstring line;
    add_word(line, spec.program.wstring());
    for (auto const& argument : spec.arguments)
        add_word(line, wide(argument));
    auto const directory = spec.working_dir.wstring();

    // A console of its own, that nobody sees: the Ctrl-C and the closing of ours do not reach it.
    constexpr DWORD apart = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | EXTENDED_STARTUPINFO_PRESENT;
    PROCESS_INFORMATION made{};
    auto const start = [&](DWORD flags) {
        auto text = line; // may be written to
        return ::CreateProcessW(spec.program.c_str(), text.data(), nullptr, nullptr, TRUE, flags, nullptr,
                   directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo, &made) != 0;
    };
    // Who launched us may end all its processes when it ends (a job): out of it, when it lets us.
    if (!start(apart | CREATE_BREAKAWAY_FROM_JOB) && !start(apart))
        return failed(last_error());
    Handle const thread{made.hThread};
    Handle process{made.hProcess};
    auto const pid = platform::Pid{made.dwProcessId};
    auto const tag = platform::process_tag(pid).value_or(0);
    keep_child(pid, std::move(process));
    return Launched{pid, tag, held ? std::make_shared<HeldPipe>(std::move(held), spec.input) : nullptr};
}

} // namespace cm::supervise
