// SPDX-License-Identifier: MIT
#include <cm/supervise/Process.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <string_view>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __linux__
#include <sys/syscall.h>
#endif

namespace cm::supervise
{

namespace
{

class Descriptor
{
public:
    explicit Descriptor(int fd = -1) noexcept : m_fd(fd) {}
    Descriptor(Descriptor const&) = delete;
    Descriptor& operator=(Descriptor const&) = delete;
    ~Descriptor() { reset(); }
    [[nodiscard]] int get() const noexcept { return m_fd; }
    void reset(int fd = -1) noexcept
    {
        if (m_fd >= 0)
            ::close(m_fd);
        m_fd = fd;
    }
    void move_to(Descriptor& other) noexcept { other.reset(std::exchange(m_fd, -1)); }

private:
    int m_fd;
};

std::string reason(int error)
{
    return std::system_category().message(error);
}

// Above the standard ones, whatever ours have become: dup2 must not write over one that is still to be copied.
bool make_pipe(Descriptor& read, Descriptor& write)
{
    std::array<int, 2> ends{};
    if (::pipe(ends.data()) != 0)
        return false;
    Descriptor const low_read{ends[0]};
    Descriptor const low_write{ends[1]};
    read.reset(::fcntl(ends[0], F_DUPFD_CLOEXEC, 3));
    write.reset(::fcntl(ends[1], F_DUPFD_CLOEXEC, 3));
    return read.get() >= 0 && write.get() >= 0;
}

constexpr std::chrono::seconds longest_input{10};

// What the pipe takes at once goes; false: an error, in errno.
bool write_some(int pipe, std::string_view& left) noexcept
{
    while (!left.empty())
    {
        auto const written = ::write(pipe, left.data(), left.size());
        if (written > 0)
            left.remove_prefix(static_cast<std::size_t>(written));
        else if (written < 0 && errno != EINTR)
            return errno == EAGAIN || errno == EWOULDBLOCK;
    }
    return true;
}

// The rest, as the child reads it. Its own end is not an error here: it is told by whoever watches it. We keep the other end of
// the pipe open meanwhile, so that no signal comes when the child is gone.
bool write_rest(int pipe, std::string_view left, pid_t child) noexcept
{
    auto const until = std::chrono::steady_clock::now() + longest_input;
    while (!left.empty())
    {
        siginfo_t end{};
        auto const looked = ::waitid(P_PID, static_cast<id_t>(child), &end, WEXITED | WNOHANG | WNOWAIT);
        if ((looked == 0 && end.si_pid == child) || (looked != 0 && errno == ECHILD)) // its end was seen already
            return true;
        if (std::chrono::steady_clock::now() >= until)
        {
            errno = ETIMEDOUT;
            return false;
        }
        pollfd room{pipe, POLLOUT, 0};
        (void)::poll(&room, 1, 50);
        if (!write_some(pipe, left))
            return false;
    }
    return true;
}

class HeldPipe final : public HeldInput
{
public:
    HeldPipe(Descriptor& read, Descriptor& write, std::string text, pid_t child) : m_text(std::move(text)), m_child(child)
    {
        read.move_to(m_read);
        write.move_to(m_write);
    }
    cm::expected<void, std::string> give() override
    {
        std::string_view left{m_text};
        bool const given = write_some(m_write.get(), left) && write_rest(m_write.get(), left, m_child);
        auto const why = given ? std::string{} : reason(errno);
        m_write.reset();
        m_read.reset();
        if (!given)
            return cm::unexpected(why);
        return {};
    }

private:
    Descriptor m_read; // ours, open until then: no signal comes when the child is gone
    Descriptor m_write;
    std::string m_text;
    pid_t m_child;
};

// --- In the child, between fork and exec: nothing that allocates or locks. ---

void close_all_but(int kept, int most) noexcept
{
#if defined(__linux__) && defined(SYS_close_range)
    if ((kept == 3 || ::syscall(SYS_close_range, 3U, static_cast<unsigned>(kept - 1), 0U) == 0) &&
        ::syscall(SYS_close_range, static_cast<unsigned>(kept + 1), UINT_MAX, 0U) == 0)
        return;
#endif
    for (int fd = 3; fd < most; ++fd)
        if (fd != kept)
            ::close(fd);
}

// Its end: the parent reads why.
[[noreturn]] void give_up(int report) noexcept
{
    int const error = errno;
    (void)!::write(report, &error, sizeof error);
    ::_exit(127);
}

[[noreturn]] void become(char const* program, char* const* arguments, char const* directory, int input, int output, int report,
    int most) noexcept
{
    // Signals as in a new program: what ours ignores or blocks is ours.
    sigset_t none;
    (void)sigemptyset(&none); // a macro on macOS: no "::"
    ::pthread_sigmask(SIG_SETMASK, &none, nullptr);
    for (int const signal : {SIGPIPE, SIGINT, SIGTERM, SIGHUP, SIGCHLD})
        (void)::signal(signal, SIG_DFL);
    if (::setsid() < 0 || ::dup2(input, STDIN_FILENO) < 0)
        give_up(report);
    if (output >= 0 && (::dup2(output, STDOUT_FILENO) < 0 || ::dup2(output, STDERR_FILENO) < 0))
        give_up(report);
    if (::chdir(directory) != 0)
        give_up(report);
    close_all_but(report, most); // `report` closes by itself with exec: the end of the file is the success
    ::execv(program, arguments);
    give_up(report);
}

} // namespace

cm::expected<Launched, std::string> launch(LaunchSpec const& spec)
{
    auto const failed = [&](std::string const& why) { return cm::unexpected("cannot start " + spec.program.string() + ": " + why); };
    if (spec.input.size() > max_launch_input)
        return failed("too much to write on its standard input");

    Descriptor input;
    Descriptor input_end;
    Descriptor report;
    Descriptor report_end;
    if (!make_pipe(input, input_end) || !make_pipe(report, report_end))
        return failed(reason(errno));
    // Written before the child exists: a pipe holds it all, unless this user has so many that the system makes small ones (Linux,
    // /proc/sys/fs/pipe-user-pages-soft). The rest goes once the child reads.
    std::string_view left{spec.input};
    if (::fcntl(input_end.get(), F_SETFL, O_NONBLOCK) != 0 || (!spec.hold_input && !write_some(input_end.get(), left)))
        return failed(reason(errno));
    if (left.empty() && !spec.hold_input)
        input_end.reset();
    Descriptor output;
    if (!spec.output.empty())
    {
        Descriptor const file{::open(spec.output.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600)};
        if (file.get() >= 0)
            output.reset(::fcntl(file.get(), F_DUPFD_CLOEXEC, 3));
        if (output.get() < 0)
            return cm::unexpected("cannot open " + spec.output.string() + ": " + reason(errno));
    }

    auto const program = spec.program.string();
    auto const directory = spec.working_dir.empty() ? std::string{"."} : spec.working_dir.string();
    std::vector<std::string> words{program};
    words.insert(words.end(), spec.arguments.begin(), spec.arguments.end());
    std::vector<char*> arguments;
    arguments.reserve(words.size() + 1);
    for (auto& word : words)
        arguments.push_back(word.data());
    arguments.push_back(nullptr);
    auto const open_max = ::sysconf(_SC_OPEN_MAX);
    int const most = open_max > 0 && open_max < 65536 ? static_cast<int>(open_max) : 65536;

    pid_t const child = ::fork();
    if (child < 0)
        return failed(reason(errno));
    if (child == 0)
        become(program.c_str(), arguments.data(), directory.c_str(), input.get(), output.get(), report_end.get(), most);

    report_end.reset();
    int error = 0;
    ssize_t got = 0;
    while ((got = ::read(report.get(), &error, sizeof error)) < 0 && errno == EINTR)
    {
    }
    if (got == static_cast<ssize_t>(sizeof error))
    {
        while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR)
        {
        }
        return failed(reason(error));
    }
    auto const pid = static_cast<platform::Pid>(child);
    if (spec.hold_input)
    {
        return Launched{pid, platform::process_tag(pid).value_or(0), std::make_shared<HeldPipe>(input, input_end, spec.input, child)};
    }
    if (!write_rest(input_end.get(), left, child))
    {
        auto const why = reason(errno);
        (void)::kill(child, SIGKILL);
        while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR)
        {
        }
        return failed("it does not read its standard input: " + why);
    }
    return Launched{pid, platform::process_tag(pid).value_or(0)};
}

} // namespace cm::supervise
