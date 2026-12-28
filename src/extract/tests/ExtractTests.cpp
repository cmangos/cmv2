// SPDX-License-Identifier: MIT
// The files of small clients of the three versions, copied by a part of the tests (Bench.h): what is made, the patches' order, what a patch deletes, what lacks,
// what is damaged, a run cut then taken up again, what was there before.
#define BOOST_TEST_MODULE cm_extract
#include <boost/test/included/unit_test.hpp>

#include "Bench.h"

#include <cm/store/Database.h>

#include <cstdlib>
#include <functional>
#include <sstream>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

BOOST_AUTO_TEST_SUITE(extraction)

BOOST_AUTO_TEST_CASE(what_it_makes)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(to_string(e))
        {
            Bench b;
            b.write(whole_client(e));
            auto const done = b.good();
            BOOST_TEST((done.version == e));
            BOOST_TEST(!done.up_to_date);
            BOOST_TEST(done.notes.empty());
            auto const dir = b.made(e);
            BOOST_TEST(done.place == fs::canonical(dir / "copies"));
            BOOST_TEST(text_of(dir / "copies/Unknown.dbc").size() == 21U);
            BOOST_TEST(text_of(dir / "copies/AreaTable.dbc") == text_of(areas(e, 12)));
            BOOST_TEST(std::distance(fs::directory_iterator{dir / "copies"}, {}) == static_cast<std::ptrdiff_t>(done.files) + 1);
            BOOST_TEST(std::distance(fs::directory_iterator{dir}, {}) == 1); // nothing left of the work
            auto const manifest = text_of(dir / "copies/manifest.txt");
            says(manifest, "\nversion " + std::string{to_string(e)} + "\n");
            says(manifest, "\nend " + std::to_string(done.files) + "\n");

            // Again: nothing to do, and nothing written.
            auto const when = fs::last_write_time(dir / "copies/manifest.txt");
            auto const before = picture(b.dir / "out");
            auto const again = b.good();
            BOOST_TEST(again.up_to_date);
            BOOST_TEST(again.files == done.files);
            BOOST_TEST(again.bytes == done.bytes);
            BOOST_TEST(again.notes == done.notes);
            BOOST_TEST((fs::last_write_time(dir / "copies/manifest.txt") == when));
            BOOST_TEST((picture(b.dir / "out") == before));
        }
}

BOOST_AUTO_TEST_CASE(the_patches)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(to_string(e))
        {
            Bench b;
            auto client = whole_client(e);
            // The last patch wins; one deletes a file the patch before had; and a deletion below a newer file is nothing.
            client.put(client.old_patch, "DBFilesClient\\AreaTable.dbc", areas(e, 14));
            client.put(client.patch, "DBFilesClient\\AreaTable.dbc", areas(e, 87));
            client.put(client.old_patch, "DBFilesClient\\Unknown.dbc", make_table({2, 8}, 3));
            client.put(client.patch, "DBFilesClient\\Unknown.dbc", {}, mpq_flag::deleted);
            client.put(client.old_patch, "DBFilesClient\\Emotes.dbc", {}, mpq_flag::deleted);
            client.put(client.patch, "DBFilesClient\\Emotes.dbc", make_table(shape_of("Emotes", e), 5));
            // A private server's, that would change everything.
            client.archives["patch-w.mpq"]["DBFilesClient\\AreaTable.dbc"] = {areas(e, 1), 0, 0, false};
            b.write(client);
            auto const done = b.good();
            BOOST_TEST(text_of(b.made(e) / "copies/AreaTable.dbc") == text_of(areas(e, 87)));
            BOOST_TEST(!fs::exists(b.made(e) / "copies/Unknown.dbc"));
            BOOST_TEST(text_of(b.made(e) / "copies/Emotes.dbc") == text_of(make_table(shape_of("Emotes", e), 5)));
            says(joined(done.notes), "Data/patch-w.mpq is not of this version's client");
            says(text_of(b.made(e) / "copies/manifest.txt"), "note Data/patch-w.mpq");
            auto const again = b.good();
            BOOST_TEST(again.up_to_date);
            BOOST_TEST((again.notes == done.notes)); // said again
        }
}

BOOST_AUTO_TEST_CASE(what_lacks_is_said)
{
    Bench b;
    BOOST_TEST_CONTEXT("nothing there") says(b.bad(), "not a client's directory");

    auto const whole = whole_client(Expansion::wotlk);
    auto client = whole;
    client.archives.erase("lichking.MPQ");
    b.write(client);
    says(b.bad(), "it lacks Data/lichking.MPQ");

    b.write(whole);
    write_file(b.dir / "client/Wow.exe", make_program(4, 3, 4, 15595));
    says(b.bad(), "version 4.3.4 (build 15595)");
    write_file(b.dir / "client/Wow.exe", Bytes(100));
    says(b.bad(), "does not say its version");

    client = whole;
    client.archives["deDE/locale-deDE.MPQ"];
    b.write(client);
    says(b.bad(), "several languages, choose one (--locale): deDE, enUS");
    b.options.locale = "frFR";
    says(b.bad(), "no language frFR");
    BOOST_TEST(!fs::exists(b.dir / "out")); // nothing begun
    b.options.locale = "enus"; // whatever the case
    BOOST_TEST(b.good().notes.size() == 1U);
    b.options.locale.clear();
    fs::remove_all(b.dir / "out");

    // Nothing of all this took the place of a good one.
    BOOST_TEST(!fs::exists(b.made(Expansion::wotlk) / "copies"));

    b.write(whole);
    b.options.out = b.dir / "client/server";
    says(b.bad(), "nothing is written");
    BOOST_TEST(!fs::exists(b.dir / "client/server"));
}

BOOST_AUTO_TEST_CASE(what_is_damaged_is_said)
{
    Bench b;
    auto const whole = whole_client(Expansion::tbc);
    // Its archive cut: its tables are at its end.
    b.write(whole);
    auto const archive = b.dir / "client/Data/enUS/locale-enUS.MPQ";
    fs::resize_file(archive, fs::file_size(archive) - 50);
    says(b.bad(), "locale-enUS.MPQ: its table of files");
    fs::resize_file(archive, 0);
    says(b.bad(), "locale-enUS.MPQ: not an MPQ archive");

    // The bytes of its files: the last ones, just before its tables, whose place is in its header.
    auto client = whole;
    client.table("zoneMusic", make_table({2, 8}, 2000)); // the last in the archive, and compressed
    auto const spoil = [&](std::uint32_t from) {
        b.write(client);
        std::fstream f{archive, std::ios::binary | std::ios::in | std::ios::out};
        if (from == 0)
        {
            std::array<unsigned char, 4> at{};
            f.seekg(16);
            f.read(reinterpret_cast<char*>(at.data()), 4);
            from = (at[0] | static_cast<std::uint32_t>(at[1]) << 8 | static_cast<std::uint32_t>(at[2]) << 16) - 100;
        }
        f.seekp(from);
        f << std::string(100, '\xAA');
    };
    // The list of its names, which is the first: tables would lack without a word.
    spoil(32);
    says(b.bad(), "Data/enUS/locale-enUS.MPQ: (listfile)");
    spoil(0);
    auto const said = b.bad();
    says(said, "Data/enUS/locale-enUS.MPQ: DBFilesClient\\zoneMusic.dbc");
    says(said, "damaged");
    BOOST_TEST(!fs::exists(b.made(Expansion::tbc) / "copies"));
}

BOOST_AUTO_TEST_CASE(cut_then_taken_up_again)
{
    Bench b;
    auto const e = Expansion::tbc;
    b.write(whole_client(e));
    b.stop_after(10);
    says(b.bad(), "the next run goes on");
    auto const stage = b.made(e) / "copies.new";
    BOOST_TEST(!fs::exists(b.made(e) / "copies"));
    // One of its files damaged meanwhile, one half made, and its last line cut.
    auto const text = text_of(stage / "progress.txt");
    fs::path first;
    {
        std::istringstream lines{text};
        std::string line;
        while (first.empty() && std::getline(lines, line))
            if (line.starts_with("file "))
                first = stage / line.substr(line.rfind(' ') + 1);
    }
    std::ofstream{first, std::ios::app} << "more";
    std::ofstream{stage / "copies/Nothing.dbc"} << "half";
    fs::resize_file(stage / "progress.txt", text.size() - 5);
    std::size_t asked = 0; // before each file read
    b.options.stop = [&] {
        ++asked;
        return false;
    };
    auto const done = b.good();
    b.options.stop = {};
    BOOST_TEST(done.taken_back == 8U); // of 10
    BOOST_TEST(asked == done.files - 8 + 1); // and once at the end
    BOOST_TEST(!fs::exists(stage));
    BOOST_TEST(b.good().up_to_date);

    // The same bytes as at once.
    Bench once;
    once.write(whole_client(e));
    static_cast<void>(once.good());
    std::map<std::string, std::string> at_once;
    std::map<std::string, std::string> in_two;
    for (auto const& [from, to] : {std::pair{&once, &at_once}, std::pair{&b, &in_two}})
        for (auto const& entry : fs::directory_iterator{from->made(e) / "copies"})
            (*to)[entry.path().filename().string()] = text_of(entry.path());
    BOOST_TEST((at_once == in_two));

    // A cut one of another client is not taken up.
    fs::remove_all(b.dir / "out");
    b.stop_after(10);
    static_cast<void>(b.bad());
    auto other = whole_client(e);
    other.put(other.patch, "DBFilesClient\\AreaTable.dbc", areas(e, 14));
    b.write(other);
    b.options.stop = {};
    BOOST_TEST(b.good().taken_back == 0U);
    BOOST_TEST(text_of(b.made(e) / "copies/AreaTable.dbc") == text_of(areas(e, 14)));
}

// Archives of the same names and sizes, but for two files that changed places: another client.
BOOST_AUTO_TEST_CASE(a_client_that_looks_the_same)
{
    Bench b;
    auto const e = Expansion::tbc;
    auto client = whole_client(e);
    client.table("One", make_table({2, 8}, 1));
    client.table("Two", make_table({2, 8}, 2));
    b.write(client);
    auto const archive = b.dir / "client/Data/enUS/locale-enUS.MPQ";
    auto const size = fs::file_size(archive);
    static_cast<void>(b.good());
    client.table("One", make_table({2, 8}, 2));
    client.table("Two", make_table({2, 8}, 1));
    b.write(client);
    BOOST_TEST_REQUIRE(fs::file_size(archive) == size);
    BOOST_TEST(!b.good().up_to_date);
    BOOST_TEST(text_of(b.made(e) / "copies/One.dbc") == text_of(make_table({2, 8}, 2)));
}

BOOST_AUTO_TEST_CASE(what_was_there)
{
    Bench b;
    auto const e = Expansion::classic;
    auto const dir = b.made(e);
    b.write(whole_client(e));
    // Made by hand: kept whole, aside. What is beside it is not touched.
    write_file(dir / "copies/Mine.dbc", {1, 2, 3});
    write_file(dir / "photo.jpg", {4});
    auto done = b.good();
    BOOST_TEST(done.notes.size() == 1U);
    BOOST_TEST(fs::exists(dir / "copies.old/Mine.dbc"));
    BOOST_TEST(!fs::exists(dir / "copies/Mine.dbc"));
    BOOST_TEST(text_of(dir / "photo.jpg") == "\4");

    // One of ours, from another client: replaced, and gone; the first is not touched.
    auto other = whole_client(e);
    other.put(other.patch, "DBFilesClient\\AreaTable.dbc", areas(e, 14));
    b.write(other);
    done = b.good();
    BOOST_TEST(done.notes.empty());
    BOOST_TEST(text_of(dir / "copies/AreaTable.dbc") == text_of(areas(e, 14)));
    BOOST_TEST(fs::exists(dir / "copies.old/Mine.dbc"));
    BOOST_TEST(!fs::exists(dir / "copies.old2"));

    // A file of ours damaged: all made again. One the user added: not lost. What the system adds is nobody's.
    std::ofstream{dir / "copies/Emotes.dbc", std::ios::app} << "more";
    write_file(dir / "copies/mine.txt", {1});
    write_file(dir / "copies/.DS_Store", {1});
    done = b.good();
    BOOST_TEST(!done.up_to_date);
    BOOST_TEST(fs::exists(dir / "copies.old2/mine.txt"));
    BOOST_TEST(fs::exists(dir / "copies.old2/Emotes.dbc")); // changed: kept; the others went
    BOOST_TEST(!fs::exists(dir / "copies.old2/AreaTable.dbc"));
    BOOST_TEST(b.good().up_to_date);
    write_file(dir / "copies/.DS_Store", {1});
    b.write(whole_client(e));
    BOOST_TEST(b.good().notes.empty());
    BOOST_TEST(!fs::exists(dir / "copies.old3"));

    // A directory of that name that is not ours is not touched.
    fs::remove(dir / "copies/manifest.txt");
    write_file(dir / "copies.new/mine.txt", {1});
    says(b.bad(), "is not cm_extract's");
    BOOST_TEST(fs::exists(dir / "copies.new/mine.txt"));
}

// Never the client: whatever the disposition, it is refused, and nothing has changed, in it or beside it.
BOOST_AUTO_TEST_CASE(the_client_is_never_touched)
{
    auto const e = Expansion::tbc;
    struct Case
    {
        std::string name;
        // Puts the client somewhere under the root; the options.
        std::function<void(fs::path const& root, ExtractOptions& options)> put;
        std::string says;
        bool links = false;
    };
    auto const client_at = [&](fs::path const& dir) { whole_client(e).write(dir); };
    std::vector<Case> const cases{
        {"it is <out>/tbc",
         [&](auto const& root, auto& o) {
             client_at(root / "games/tbc");
             o.clients = {root / "games/tbc"};
             o.out = root / "games";
         },
         "the client is there"},
        {"<out>/tbc is a link to it",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             fs::create_directories(root / "out");
             fs::create_directory_symlink(root / "wow", root / "out/tbc");
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "the client is there", true},
        {"given by a link, the real one in <out>/tbc",
         [&](auto const& root, auto& o) {
             client_at(root / "out/tbc");
             fs::create_directory_symlink(root / "out/tbc", root / "wow");
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "the client is there", true},
        {"<out>/tbc holds it deeper",
         [&](auto const& root, auto& o) {
             client_at(root / "out/tbc/copies/wow");
             o.clients = {root / "out/tbc/copies/wow"};
             o.out = root / "out";
         },
         "the client is there"},
        {"<out>/tbc is a link into it",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             fs::create_directories(root / "out");
             fs::create_directories(root / "wow/server");
             fs::create_directory_symlink(root / "wow/server", root / "out/tbc");
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "the client is there", true},
        {"<out>/tbc/copies is a link into it",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             fs::create_directories(root / "out/tbc");
             fs::create_directory_symlink(root / "wow/Data", root / "out/tbc/copies");
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "the client is there", true},
        {"<out> is it",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             o.clients = {root / "wow"};
             o.out = root / "wow";
         },
         "in the client's directory"},
        {"<out> in it, by a link, not there yet",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             fs::create_directory_symlink(root / "wow", root / "link");
             o.clients = {root / "wow"};
             o.out = root / "link/a/b";
         },
         "in the client's directory", true},
        {"it is <out>/tbc/copies.old",
         [&](auto const& root, auto& o) {
             client_at(root / "out/tbc/copies.old");
             o.clients = {root / "out/tbc/copies.old"};
             o.out = root / "out";
         },
         "the client is there"},
        {"it is <out>/tbc/copies.new",
         [&](auto const& root, auto& o) {
             client_at(root / "out/tbc/copies.new");
             o.clients = {root / "out/tbc/copies.new"};
             o.out = root / "out";
         },
         "the client is there"},
        {"its archives alone are in <out>/tbc",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             fs::create_directories(root / "out/tbc/copies");
             fs::rename(root / "wow/Data", root / "out/tbc/copies/Data");
             fs::create_directory_symlink(root / "out/tbc/copies/Data", root / "wow/Data");
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "the client is there", true},
        {"another one given is in <out>/tbc",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             whole_client(Expansion::classic).write(root / "out/tbc");
             o.clients = {root / "wow", root / "out/tbc"};
             o.out = root / "out";
         },
         "the client is there"},
        {"another client is in <out>/tbc",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             client_at(root / "out/tbc");
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "is not cm_extract's"},
        {"another client is in <out>/tbc/copies, with a manifest of ours in it",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             client_at(root / "out/tbc/copies");
             std::ofstream{root / "out/tbc/copies/manifest.txt"} << "cm_extract manifest 1\n";
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "is not cm_extract's (it has "},
        {"a file there",
         [&](auto const& root, auto& o) {
             client_at(root / "wow");
             write_file(root / "out/tbc", {1});
             o.clients = {root / "wow"};
             o.out = root / "out";
         },
         "is not cm_extract's (not a directory)"},
    };
    bool const links = links_allowed();
    for (auto const& one : cases)
        BOOST_TEST_CONTEXT(one.name)
        {
            if (one.links && !links)
                continue;
            Bench b;
            auto const root = b.dir / "root";
            one.put(root, b.options);
            auto const before = picture(root);
            says(b.bad(), one.says);
            BOOST_TEST((picture(root) == before));
        }

    // Beside it, by a name that only looks like its own: made.
    Bench b;
    auto const root = b.dir / "root";
    client_at(root / "tbc-client");
    b.options.clients = {root / "tbc-client"};
    b.options.out = root;
    auto const before = picture(root / "tbc-client");
    static_cast<void>(b.good());
    BOOST_TEST((picture(root / "tbc-client") == before));
    BOOST_TEST(fs::exists(root / "tbc/copies/manifest.txt"));
}

// The same, from the client's own directory, with paths relative to it that are not there yet.
BOOST_AUTO_TEST_CASE(a_relative_out_in_the_client)
{
    struct From
    {
        fs::path before = fs::current_path();
        explicit From(fs::path const& dir) { fs::current_path(dir); }
        ~From()
        {
            std::error_code ignored;
            fs::current_path(before, ignored);
        }
    };
    for (auto const* const out : {"server", "server/sub", "./server", "absent/../server"})
        BOOST_TEST_CONTEXT(out)
        {
            Bench b;
            b.write(whole_client(Expansion::tbc));
            auto const before = picture(b.dir);
            From const from{b.dir / "client"};
            b.options.clients = {"."};
            b.options.out = out;
            says(b.bad(), "in the client's directory");
            BOOST_TEST((picture(b.dir) == before));
        }

    // Beside it: made.
    Bench b;
    b.write(whole_client(Expansion::tbc));
    auto const before = picture(b.dir / "client");
    From const from{b.dir / "client"};
    b.options.clients = {"."};
    b.options.out = "../out";
    static_cast<void>(b.good());
    BOOST_TEST((picture(b.dir / "client") == before));
    BOOST_TEST(fs::exists(b.made(Expansion::tbc) / "copies/manifest.txt"));
}

BOOST_AUTO_TEST_CASE(a_file_changed_by_hand_is_not_lost)
{
    Bench b;
    auto const e = Expansion::tbc;
    b.write(whole_client(e));
    static_cast<void>(b.good());
    auto const table = b.made(e) / "copies/AreaTable.dbc";
    auto const made = text_of(table);
    auto mine = made;
    mine.back() = 'x';
    std::ofstream{table, std::ios::binary} << mine;
    auto const done = b.good();
    says(joined(done.notes), "copies/AreaTable.dbc had been changed since it was made");
    BOOST_TEST(text_of(table) == made);
    auto const kept = b.made(e) / "copies.old";
    BOOST_TEST(text_of(kept / "AreaTable.dbc") == mine);
    BOOST_TEST(std::distance(fs::directory_iterator{kept}, {}) == 2); // with its manifest; the others went
    BOOST_TEST(b.good().up_to_date);
    // Again: the first is not touched.
    std::ofstream{table, std::ios::binary} << mine + "y";
    static_cast<void>(b.good());
    BOOST_TEST(text_of(kept / "AreaTable.dbc") == mine);
    BOOST_TEST(text_of(b.made(e) / "copies.old2/AreaTable.dbc") == mine + "y");

    // Its directory replaced by a link to the user's own: what it leads to stays, though the same.
    if (!links_allowed())
        return;
    fs::rename(b.made(e) / "copies", b.dir / "mine");
    fs::create_directory_symlink(b.dir / "mine", b.made(e) / "copies");
    fs::remove(b.dir / "mine/Emotes.dbc");
    static_cast<void>(b.good());
    BOOST_TEST(text_of(b.dir / "mine/AreaTable.dbc") == made);
    BOOST_TEST(!fs::exists(b.dir / "mine/Emotes.dbc"));
    BOOST_TEST(!fs::is_symlink(b.made(e) / "copies"));
}

// A client of another language, whose archives mark its files with it.
BOOST_AUTO_TEST_CASE(a_client_of_another_language)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(to_string(e))
        {
            Bench b;
            auto client = whole_client(e);
            std::map<std::string, std::map<std::string, Stored>> german;
            for (auto [archive, files] : client.archives)
            {
                auto name = archive;
                for (auto at = name.find("enUS"); at != std::string::npos; at = name.find("enUS"))
                    name.replace(at, 4, "deDE");
                for (auto& [file, stored] : files)
                    stored.language = 0x407;
                german[name] = files;
            }
            client.archives = std::move(german);
            b.write(client);
            static_cast<void>(b.good());
            says(text_of(b.made(e) / "copies/manifest.txt"), e == Expansion::classic ? "\nlocale -\n" : "\nlocale deDE\n");
            BOOST_TEST(text_of(b.made(e) / "copies/AreaTable.dbc") == text_of(areas(e, 12)));
        }
}

// Cut between the two renames: the old one is back, then replaced or good.
BOOST_AUTO_TEST_CASE(cut_at_the_change)
{
    Bench b;
    auto const e = Expansion::classic;
    b.write(whole_client(e));
    static_cast<void>(b.good());
    fs::rename(b.made(e) / "copies", b.made(e) / "copies.old");
    BOOST_TEST(b.good().up_to_date);
    BOOST_TEST(!fs::exists(b.made(e) / "copies.old"));

    // Cut just after them: only the list of the run is left.
    auto const manifest = read_manifest(b.made(e) / "copies/manifest.txt");
    BOOST_TEST_REQUIRE(manifest.has_value());
    fs::create_directory(b.made(e) / "copies.new");
    std::ofstream{b.made(e) / "copies.new/progress.txt", std::ios::binary} << progress_head(manifest->client);
    BOOST_TEST(b.good().up_to_date);
    BOOST_TEST(!fs::exists(b.made(e) / "copies.new"));
}

// The old one does not come back when it is only what a run kept for the user: a run that fails then leaves nothing.
BOOST_AUTO_TEST_CASE(an_old_one_not_whole_stays_aside)
{
    Bench b;
    auto const e = Expansion::tbc;
    std::string said;
    b.options.say = [&](std::string const& line) { said += line + "\n"; };
    b.write(whole_client(e));
    static_cast<void>(b.good());
    std::ofstream{b.made(e) / "copies/AreaTable.dbc", std::ios::app} << "mine";
    static_cast<void>(b.good());
    auto const old = b.made(e) / "copies.old";
    BOOST_TEST_REQUIRE(fs::exists(old / "manifest.txt"));
    auto const kept = picture(old);
    said.clear();
    BOOST_TEST(b.good().up_to_date);
    says(said, "copies.old is there: put aside by a run before");

    fs::remove_all(b.made(e) / "copies");
    said.clear();
    b.options.stop = [] { return true; };
    says(b.bad(), "stopped");
    says(said, "copies.old is not a whole directory of cm_extract's: it is left as it is");
    BOOST_TEST(!fs::exists(b.made(e) / "copies"));
    BOOST_TEST((picture(old) == kept));

    b.options.stop = {};
    BOOST_TEST(!b.good().up_to_date);
    BOOST_TEST((picture(old) == kept));
    BOOST_TEST(b.good().up_to_date);
}

BOOST_AUTO_TEST_CASE(an_old_one_that_is_another_client_stays_aside)
{
    auto const e = Expansion::tbc;
    for (bool const whole : {false, true}) // with a manifest of ours alone, or with all its files
        BOOST_TEST_CONTEXT("whole " << whole)
        {
            Bench b;
            std::string said;
            b.options.say = [&](std::string const& line) { said += line + "\n"; };
            b.write(whole_client(e));
            auto const old = b.made(e) / "copies.old";
            if (whole)
            {
                static_cast<void>(b.good());
                fs::rename(b.made(e) / "copies", old);
            }
            whole_client(e).write(old);
            if (!whole)
                std::ofstream{old / "manifest.txt"} << "cm_extract manifest 1\n";
            auto const before = picture(old);
            BOOST_TEST(!b.good().up_to_date);
            says(said, "it is left as it is");
            BOOST_TEST((picture(old) == before));
            BOOST_TEST(fs::exists(b.made(e) / "copies/manifest.txt"));
        }
}

// A directory of the one being made replaced by a link: nothing is written where it leads.
BOOST_AUTO_TEST_CASE(a_link_in_the_one_being_made)
{
    if (!links_allowed())
        return;
    for (auto const* const name : {"tbc/copies.new/copies", "tbc/copies.new"})
        BOOST_TEST_CONTEXT(name)
        {
            Bench b;
            b.write(whole_client(Expansion::tbc));
            b.stop_after(10);
            static_cast<void>(b.bad());
            b.options.stop = {};
            fs::rename(b.dir / "out" / name, b.dir / "elsewhere");
            fs::create_directory_symlink(b.dir / "elsewhere", b.dir / "out" / name);
            auto const before = picture(b.dir / "elsewhere");
            says(b.bad(), "is a link, not cm_extract's");
            BOOST_TEST((picture(b.dir / "elsewhere") == before));
        }
}

// Real clients, only read, where the environment says they are (the directories of their WoW.exe); one not given is passed
// over. Goldshire (87) is in Elwynn Forest (12) in the three versions.
BOOST_AUTO_TEST_CASE(real_clients)
{
    std::pair<Expansion, char const*> const all[] = {{Expansion::classic, std::getenv("CM_REAL_CLIENT_CLASSIC")},
                                                     {Expansion::tbc, std::getenv("CM_REAL_CLIENT_TBC")},
                                                     {Expansion::wotlk, std::getenv("CM_REAL_CLIENT_WOTLK")}};
    for (auto const& [e, dir] : all)
        BOOST_TEST_CONTEXT(to_string(e))
        {
            if (dir == nullptr)
            {
                BOOST_TEST_MESSAGE("no real client of " << to_string(e) << " given: passed over");
                continue;
            }
            Bench b;
            b.options.clients = {cm::paths::from_utf8(dir)};
            b.parts.assign(all_parts().begin(), all_parts().end());
            b.options.only = {"database"};
            static_cast<void>(b.good());
            auto db = store::Database::open(b.dir / "out/client.db", {.create = false});
            BOOST_TEST_REQUIRE(db.has_value());
            auto rows = db->query("SELECT ParentAreaID, AreaName_lang, locale FROM dbc_area_table JOIN dbc_area_table_locale "
                                  "USING (expansion_mask, ID) WHERE ID = 87");
            BOOST_TEST_REQUIRE((rows.has_value() && rows->next().value()));
            BOOST_TEST(rows->int64(0) == 12);
            if (rows->text(2) == "enUS")
                BOOST_TEST(rows->text(1) == "Goldshire");
        }
}

BOOST_AUTO_TEST_SUITE_END()
