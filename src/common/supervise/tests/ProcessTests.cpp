// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_supervise
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>

#include <cm/paths/Paths.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/Process.h>
#include <cm/test/TempDir.h>

#include <array>
#include <chrono>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace cm::supervise;
using namespace std::chrono_literals;
using cm::test::TempDir;
using platform::Liveness;

namespace
{

std::filesystem::path child_program()
{
    auto path = cm::paths::executable_dir() / "cm_supervise_child";
    path += cm::paths::executable().extension();
    return path;
}

LaunchSpec child(std::vector<std::string> arguments, std::filesystem::path output = {})
{
    return {.program = child_program(), .arguments = std::move(arguments), .working_dir = {}, .input = {}, .output = std::move(output)};
}

Launched started(LaunchSpec const& spec)
{
    auto const launched = launch(spec);
    BOOST_REQUIRE_MESSAGE(launched.has_value(), (launched ? std::string{} : launched.error()));
    BOOST_TEST(launched->pid != 0U);
    return *launched;
}

// How it ended.
platform::ProcessCheck wait_for(Launched const& process)
{
    platform::ProcessCheck check;
    auto const end = std::chrono::steady_clock::now() + 20s;
    while ((check = platform::check_process(process.pid, process.tag)).liveness == Liveness::running)
    {
        BOOST_REQUIRE(std::chrono::steady_clock::now() < end);
        std::this_thread::sleep_for(5ms);
    }
    return check;
}

std::string text_of(std::filesystem::path const& path)
{
    std::ifstream in{path}; // as text: the ends of lines are the same everywhere
    return {std::istreambuf_iterator<char>{in}, {}};
}

} // namespace

BOOST_AUTO_TEST_CASE(the_machine)
{
    BOOST_TEST(platform::cpu_threads() >= 1U);
    BOOST_TEST(!platform::host_name().empty());
    auto const system = platform::os_description();
    BOOST_TEST((system.starts_with("Linux ") || system.starts_with("Darwin ") || system.starts_with("Windows ")), system);
    auto const memory = platform::machine_memory();
    BOOST_TEST(memory.total_mb > 100U);
    BOOST_TEST(memory.available_mb > 0U);
    BOOST_TEST(memory.available_mb <= memory.total_mb);
    auto const ports = platform::ephemeral_ports();
    BOOST_TEST(ports.first >= 1024);
    BOOST_TEST(ports.last > ports.first);
    // What the system gives is in what we say.
    boost::asio::io_context io;
    for (int i = 0; i < 50; ++i)
    {
        boost::asio::ip::tcp::acceptor const given{io, {boost::asio::ip::address_v4::loopback(), 0}};
        BOOST_TEST(ports.contains(given.local_endpoint().port()), given.local_endpoint().port() << " is not in " << ports.first << "-" << ports.last);
    }
}

BOOST_AUTO_TEST_CASE(our_own_process)
{
    auto const self = platform::own_pid();
    auto const tag = platform::process_tag(self);
    BOOST_REQUIRE(tag.has_value());
    BOOST_TEST((platform::process_tag(self) == tag)); // always the same
    BOOST_TEST((platform::check_process(self, *tag).liveness == Liveness::running));
    BOOST_TEST((platform::check_process(self, *tag + 1).liveness == Liveness::gone)); // another one had this pid
    BOOST_TEST((platform::check_process(0, 0).liveness == Liveness::gone));
    BOOST_TEST(!platform::memory_use(0).has_value());
}

BOOST_AUTO_TEST_CASE(the_memory_is_what_a_process_takes)
{
    auto const self = platform::own_pid();
    auto const before = platform::memory_use(self).value_or(0);
    BOOST_TEST(before > 100'000U);
    std::vector<char> const more(std::size_t{64} << 20U, 'x'); // written: in RAM
    BOOST_TEST(platform::memory_use(self).value_or(0) >= before + (std::uint64_t{60} << 20U), more.back());
#ifdef __linux__
    // Not all that it has in RAM: the C library is there for others too.
    std::ifstream status{"/proc/self/status"};
    std::uint64_t all_kib = 0;
    for (std::string line; std::getline(status, line);)
        if (line.starts_with("VmRSS:"))
            all_kib = std::stoull(line.substr(6));
    BOOST_TEST(platform::memory_use(self).value_or(0) < all_kib * 1024);
#endif
    BOOST_TEST(platform::to_mb(0) == 0U);
    BOOST_TEST(platform::to_mb(1) == 1U);
    BOOST_TEST(platform::to_mb(std::uint64_t{3} << 20U) == 3U);
}

BOOST_AUTO_TEST_CASE(it_gets_its_input_its_words_and_its_folder)
{
    TempDir const dir;
    auto const output = dir / "out.log";
    std::ofstream{output} << "before\n";
    std::filesystem::create_directory(dir / "work");
    // What a command line may spoil.
    auto spec = child({"tell", "plain", "", "two words", R"(a "quoted" one)", R"(C:\folder\)", R"(back\\"slashes\)", "$HOME %PATH% *"}, output);
    spec.input = "secret line";
    spec.working_dir = dir / "work";
    auto const process = started(spec);
    auto const end = wait_for(process);
    BOOST_TEST((end.liveness == Liveness::exited));
    BOOST_TEST(end.exit_code.value_or(-1) == 0);
    auto const text = text_of(output);
    BOOST_TEST(text.starts_with("before\ninput=secret line\ndir=work\n"), text);
    for (auto i = spec.arguments.begin() + 1; i != spec.arguments.end(); ++i)
        BOOST_TEST(text.find("arg=[" + *i + "]\n") != std::string::npos, *i << " in " << text);
    BOOST_TEST(text.find("to the errors") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(a_big_input_arrives_whole)
{
    TempDir const dir;
    auto spec = child({"tell"}, dir / "out.log");
    spec.input = std::string(max_launch_input, 'x');
    BOOST_TEST(wait_for(started(spec)).exit_code.value_or(-1) == 0);
    BOOST_TEST(text_of(dir / "out.log").find("input=" + spec.input + "\n") == 0U);
    spec.input += 'x';
    BOOST_TEST(!launch(spec).has_value());
}

#ifdef __linux__
// A user who has many pipes gets small ones, of one or two pages: the start neither waits for ever nor loses anything.
BOOST_AUTO_TEST_CASE(a_big_input_arrives_whole_through_a_small_pipe)
{
    std::vector<std::array<int, 2>> many;
    int size = 0;
    while (many.size() < 400)
    {
        std::array<int, 2> ends{};
        if (::pipe2(ends.data(), O_CLOEXEC) != 0)
            break;
        many.push_back(ends);
        size = ::fcntl(ends[0], F_GETPIPE_SZ);
        if (size < 32768)
            break;
        (void)::fcntl(ends[0], F_SETPIPE_SZ, 1 << 20); // as large as may be: the share of this user goes sooner
    }
    BOOST_TEST_MESSAGE("pipes of " << size << " bytes after " << many.size());
    TempDir const dir;
    auto spec = child({"tell"}, dir / "out.log");
    spec.input = std::string(max_launch_input, 'x');
    auto const begun = std::chrono::steady_clock::now();
    auto const process = started(spec);
    auto const never_reads = launch([] { // it ends at once: nothing to wait for
        auto one = child({"exit", "3"});
        one.input = std::string(max_launch_input, 'y');
        return one;
    }());
    auto held = child({"tell"});
    held.input = std::string(max_launch_input, 'z');
    held.hold_input = true;
    auto const gone = started(held); // over, and its end seen, before its input is given
    platform::kill_process(gone.pid);
    static_cast<void>(wait_for(gone));
    BOOST_TEST_REQUIRE(gone.input != nullptr);
    BOOST_TEST(gone.input->give().has_value());
    for (auto const& ends : many)
        for (int const end : ends)
            ::close(end);
    BOOST_TEST(wait_for(process).exit_code.value_or(-1) == 0);
    BOOST_TEST(text_of(dir / "out.log").find("input=" + spec.input + "\n") == 0U);
    BOOST_TEST_REQUIRE(never_reads.has_value());
    BOOST_TEST(wait_for(*never_reads).exit_code.value_or(-1) == 3);
    BOOST_TEST((std::chrono::steady_clock::now() - begun < std::chrono::seconds{9}));
}
#endif

// Its input may come later: it waits for it. When it never comes, the program reads the end of the file, and nothing before it.
BOOST_AUTO_TEST_CASE(an_input_that_is_held_is_waited_for)
{
    TempDir const dir;
    auto spec = child({"tell"}, dir / "out.log");
    spec.input = std::string(max_launch_input, 'x');
    spec.hold_input = true;
    auto const process = started(spec);
    BOOST_TEST_REQUIRE(process.input != nullptr);
    std::this_thread::sleep_for(300ms);
    BOOST_TEST((platform::check_process(process.pid, process.tag).liveness == Liveness::running));
    BOOST_TEST(text_of(dir / "out.log").empty());
    BOOST_TEST(process.input->give().has_value());
    BOOST_TEST(wait_for(process).exit_code.value_or(-1) == 0);
    BOOST_TEST(text_of(dir / "out.log").find("input=" + spec.input + "\n") == 0U);

    spec.output = dir / "none.log";
    auto forgotten = started(spec);
    forgotten.input.reset();
    BOOST_TEST(wait_for(forgotten).exit_code.value_or(-1) == 0);
    BOOST_TEST(text_of(dir / "none.log").starts_with("input=\n"));

    auto gone = started(spec);
    platform::kill_process(gone.pid);
    static_cast<void>(wait_for(gone));
    BOOST_TEST(gone.input->give().has_value()); // whoever watches it sees its end
}

BOOST_AUTO_TEST_CASE(its_end_is_told_once)
{
    auto const process = started(child({"exit", "42"}));
    auto const end = wait_for(process);
    BOOST_TEST((end.liveness == Liveness::exited));
    BOOST_TEST(end.exit_code.value_or(-1) == 42);
    BOOST_TEST((platform::check_process(process.pid, process.tag).liveness == Liveness::gone));
}

BOOST_AUTO_TEST_CASE(a_crash_is_not_a_good_end)
{
    TempDir const dir;
    auto const end = wait_for(started(child({"crash"}, dir / "out.log")));
    BOOST_TEST((end.liveness == Liveness::exited));
    BOOST_REQUIRE(end.exit_code.has_value());
    BOOST_TEST(*end.exit_code != 0);
}

BOOST_AUTO_TEST_CASE(one_that_runs_is_seen_then_killed)
{
    auto const process = started(child({"wait"}));
    BOOST_TEST(process.tag != 0U);
    BOOST_TEST((platform::process_tag(process.pid) == process.tag));
    std::this_thread::sleep_for(50ms);
    BOOST_TEST((platform::check_process(process.pid, process.tag).liveness == Liveness::running));
    BOOST_TEST(platform::memory_use(process.pid).value_or(0) > 0U);
    platform::kill_process(process.pid);
    auto const end = wait_for(process);
    BOOST_TEST((end.liveness == Liveness::exited));
    BOOST_TEST(end.exit_code.value_or(0) == -9);
    BOOST_TEST(!platform::process_tag(process.pid).has_value());
}

BOOST_AUTO_TEST_CASE(what_cannot_start_says_so)
{
    TempDir const dir;
    auto spec = child({});
    spec.program = dir / "missing";
    auto const missing = launch(spec);
    BOOST_REQUIRE(!missing.has_value());
    BOOST_TEST(missing.error().starts_with("cannot start "), missing.error());
    std::ofstream{dir / "text"} << "not a program";
    spec.program = dir / "text";
    BOOST_TEST(!launch(spec).has_value());
    BOOST_TEST(!launch(child({"exit", "0"}, dir / "no folder" / "out.log")).has_value());
    auto nowhere = child({"exit", "0"});
    nowhere.working_dir = dir / "no folder";
    BOOST_TEST(!launch(nowhere).has_value());
}
