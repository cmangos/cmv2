// SPDX-License-Identifier: MIT
// What the tests launch. Its first argument says what it does.
#include <cm/test/Process.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>

int main(int argc, char** argv)
{
    std::string_view const what = argc > 1 ? argv[1] : "";
    std::string const input{std::istreambuf_iterator<char>{std::cin}, {}}; // to the end of the file
    if (argc > 3 && std::string_view{argv[2]} == "--data") // launched by a supervisor, its kind first: never says a word
    {
        std::ofstream{std::filesystem::path{argv[3]} / "pids", std::ios::app} << cm::test::process_id() << '\n';
        std::this_thread::sleep_for(std::chrono::seconds{30});
        return 0;
    }
    if (what == "tell")
    {
        std::cout << "input=" << input << "\ndir=" << std::filesystem::current_path().filename().string() << '\n';
        for (int i = 2; i < argc; ++i)
            std::cout << "arg=[" << argv[i] << "]\n";
        std::cerr << "to the errors\n";
        return 0;
    }
    if (what == "exit")
        return std::atoi(argv[2]);
    if (what == "crash")
        std::abort();
    if (what == "wait")
        std::this_thread::sleep_for(std::chrono::seconds{60});
    return 99;
}
