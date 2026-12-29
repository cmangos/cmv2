// SPDX-License-Identifier: MIT
#include "extract/images/Blp.h"
#include "extract/images/Images.h"
#include "extract/images/Making.h"

#include <cm/paths/Paths.h>

#include <array>
#include <cstdint>
#include <format>
#include <map>
#include <system_error>
#include <utility>

namespace cm::extract
{

namespace
{

constexpr std::string_view icons_dir = "Interface\\Icons\\";

bool in_icons(std::string_view file)
{
    return lower(file).starts_with(lower(icons_dir));
}

// The client's file of an icon: some tables give its whole path, others its name alone.
std::string source_of(std::string_view name)
{
    constexpr std::string_view blank = " \t\r\n\v\f";
    auto const from = name.find_first_not_of(blank);
    if (from == std::string_view::npos)
        return {};
    std::string out{name.substr(from, name.find_last_not_of(blank) - from + 1)};
    for (auto& c : out)
        if (c == '/')
            c = '\\';
    if (!lower(out).ends_with(".blp"))
        out += ".blp";
    return out.contains('\\') ? out : std::string{icons_dir} + out;
}

std::string_view without_dir(std::string_view file)
{
    return file.substr(file.find_last_of('\\') + 1);
}

// Those the tables name, by the name of the file made; and those that two of them would have given the same.
struct Wanted
{
    std::map<std::string, std::string> icons;
    std::vector<std::string> aside;

    void add(std::string_view name)
    {
        auto source = source_of(name);
        if (source.empty())
            return;
        auto const base = without_dir(source);
        auto key = file_name(base.substr(0, base.size() - 4)); // without .blp
        if (key.empty())
        {
            aside.push_back(source.substr(0, 80));
            return;
        }
        auto const [it, added] = icons.try_emplace(std::move(key), source);
        if (added || lower(it->second) == lower(source))
            return;
        // The same name in two directories: that of the icons.
        if (in_icons(source) && !in_icons(it->second))
            std::swap(it->second, source);
        aside.push_back(std::move(source));
    }
};

// Pictures drawn side by side in one of the client's, 64 x 64 each, by rows; what each is, empty when there is none.
constexpr std::uint32_t cell = 64;
struct Sheet
{
    std::string_view source;
    std::string_view prefix;
    std::array<std::array<std::string_view, 5>, 4> names;
};
constexpr std::array<Sheet, 2> sheets{{
    {R"(Interface\Glues\CharacterCreate\UI-CharacterCreate-Races.blp)", "player_race_",
        {{{"1_0", "3_0", "7_0", "4_0", "11_0"}, {"6_0", "5_0", "8_0", "2_0", "10_0"}, {"1_1", "3_1", "7_1", "4_1", "11_1"}, {"6_1", "5_1", "8_1", "2_1", "10_1"}}}},
    {R"(Interface\Glues\CharacterCreate\UI-CharacterCreate-Classes.blp)", "player_class_",
        {{{"1", "8", "4", "11", ""}, {"3", "7", "5", "9", ""}, {"2", "6", "", "", ""}, {"", "", "", "", ""}}}},
}};

bool empty(Image const& image)
{
    for (std::size_t i = 3; i < image.pixels.size(); i += 4)
        if (image.pixels[i] != 0)
            return false;
    return true;
}

struct Made
{
    std::string entry; // of the index; empty: not made
    std::string missing; // or why
    std::string damaged;
};

} // namespace

PartResult make_icons(PartContext const& context)
{
    return make_icons(context, IconOptions{});
}

PartResult make_icons(PartContext const& context, IconOptions const& options)
{
    if (auto checked = check_options(options.scale, options.colors); !checked)
        return cm::unexpected(std::move(checked.error()));
    if (auto checked = check_pictures(context.client); !checked)
        return cm::unexpected("icons: " + checked.error());
    auto const& client = context.client;
    bool const classic = client.expansion() == link::Expansion::classic;

    Wanted wanted;
    auto const spells = read_table(client, "SpellIcon", 8);
    if (!spells)
        return cm::unexpected("icons: " + spells.error());
    for (std::uint32_t i = 0; i < spells->table.records(); ++i)
        wanted.add(spells->table.string(i, 1));
    auto const items = read_table(client, "ItemDisplayInfo", classic ? 92 : 100);
    if (!items)
        return cm::unexpected("icons: " + items.error());
    for (std::uint32_t const word : {5U, 6U}) // two of them from 2.4.3 on
        for (std::uint32_t i = 0; i < items->table.records() && (word == 5 || !classic); ++i)
            wanted.add(items->table.string(i, word));

    auto const dir = context.dir / "icons";
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    if (error)
        return cm::unexpected(cm::paths::to_utf8(dir) + ": " + error.message());

    std::vector<std::pair<std::string, std::string>> const icons{wanted.icons.begin(), wanted.icons.end()};
    std::vector<Made> made(icons.size());
    auto const make = [&](std::size_t i) -> Done {
        auto const& [name, source] = icons[i];
        auto file = source;
        if (!client.has(file) && !in_icons(file))
            file = std::string{icons_dir} + std::string{without_dir(source)};
        if (!client.has(file))
        {
            made[i].missing = source;
            return {};
        }
        auto const bytes = client.read(file);
        auto image = bytes ? read_blp(*bytes) : cm::unexpected(bytes.error());
        if (!image)
        {
            made[i].damaged = bytes ? file + ": " + image.error() : image.error();
            return {};
        }
        auto const out = scaled(std::move(*image), options.scale);
        made[i].entry = std::format(R"({{"name":{},"image":{},"width":{},"height":{},"source":{}}})", json_text(name),
                                    json_text(name + ".png"), out.width, out.height, json_text(file));
        return write_png(dir / (name + ".png"), out, options.colors);
    };
    if (auto done = share(context, icons.size(), make); !done)
        return cm::unexpected(std::move(done.error()));

    std::vector<std::string> files;
    std::vector<std::string> missing;
    std::string index;
    for (std::size_t i = 0; i < made.size(); ++i)
    {
        if (!made[i].missing.empty())
            missing.push_back(made[i].missing);
        if (!made[i].damaged.empty() && context.note)
            context.note("icons: left aside: " + made[i].damaged);
        if (made[i].entry.empty())
            continue;
        index += (files.empty() ? "" : ",\n") + made[i].entry;
        files.push_back("icons/" + icons[i].first + ".png");
    }
    // A version that has not a race or a class has nothing at its place.
    for (auto const& sheet : sheets)
    {
        if (!client.has(sheet.source))
            continue;
        auto const bytes = client.read(sheet.source);
        auto const image = bytes ? read_blp(*bytes) : cm::unexpected(bytes.error());
        if (!image)
        {
            if (context.note)
                context.note(std::format("icons: left aside: {}: {}", sheet.source, image.error()));
            continue;
        }
        for (std::uint32_t row = 0; row < sheet.names.size(); ++row)
            for (std::uint32_t column = 0; column < sheet.names[row].size(); ++column)
            {
                auto const x = column * cell;
                auto const y = row * cell;
                if (sheet.names[row][column].empty() || x + cell > image->width || y + cell > image->height)
                    continue;
                Image one{cell, cell};
                lay(one, *image, x + cell, y + cell, -std::int64_t{x}, -std::int64_t{y});
                auto const name = std::string{sheet.prefix} + std::string{sheet.names[row][column]};
                if (empty(one) || wanted.icons.contains(name))
                    continue;
                one = scaled(std::move(one), options.scale);
                index += (files.empty() ? "" : ",\n") + std::format(R"({{"name":{},"image":{},"width":{},"height":{},"source":{}}})", json_text(name),
                                                            json_text(name + ".png"), one.width, one.height, json_text(sheet.source));
                if (auto done = write_png(dir / (name + ".png"), one, options.colors); !done)
                    return cm::unexpected(std::move(done.error()));
                files.push_back("icons/" + name + ".png");
            }
    }
    if (context.note)
    {
        if (!missing.empty())
            context.note(std::format("icons: {} named by the tables, not in the client: {}", missing.size(), some_of(missing)));
        if (!wanted.aside.empty())
            context.note(std::format("icons: {} left aside, their name taken or too long: {}", wanted.aside.size(),
                                     some_of(wanted.aside)));
    }
    if (context.say)
        context.say(std::format("icons: {} made, {} not in the client", files.size(), missing.size()));
    if (auto done = write_file(dir / "index.json", "{\"icons\":[\n" + index + "\n]}\n"); !done)
        return cm::unexpected("icons: " + done.error());
    files.emplace_back("icons/index.json");
    return files;
}

} // namespace cm::extract
