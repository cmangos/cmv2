// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_web_gamedata
#include <boost/test/included/unit_test.hpp>

#include "gamedata/tests/DataFixture.h"
#include "web/gamedata/GameData.h"

#include <boost/json/array.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <cm/test/PageTypes.h>

#include <cstdlib>
#include <set>
#include <sstream>

using namespace cm;
using namespace cm::web;
using cm::gamedata::test::Data;
using cm::gamedata::test::versions;
using cm::link::Expansion;
namespace fs = std::filesystem;
namespace json = boost::json;

namespace
{

constexpr auto classic = Expansion::classic;
constexpr auto tbc = Expansion::tbc;
constexpr auto wotlk = Expansion::wotlk;

json::object ask(fs::path const& root, std::string_view question)
{
    auto const out = GameData{root}.ask(json::parse(question).as_object());
    BOOST_TEST_REQUIRE(out.has_value(), std::string{question} << ": " << (out ? "" : out.error().code + ": " + out.error().message));
    return *out;
}
std::string refused(fs::path const& root, std::string_view question)
{
    auto const out = GameData{root}.ask(json::parse(question).as_object());
    return out ? "done" : out.error().code;
}
// "Bolt, Frost bolt"
std::string named(json::value const& rows, std::string_view key = "name")
{
    std::string out;
    for (auto const& one : rows.as_array())
        out += (out.empty() ? "" : ", ") + (one.at(key).is_string() ? std::string{std::string_view{one.at(key).as_string()}} : json::serialize(one.at(key)));
    return out;
}

// A small world of ours: nothing of a game's data.
void fill(Data const& data, Expansion version, std::string const& locale = "enUS", std::string const& prefix = "")
{
    if (prefix.empty())
    {
        data.add("dbc_spell_icon", version, {{{"ID", 7}, {"TextureFilename", R"(Interface\Icons\Spell_Ember)"}}});
        data.add("dbc_spell_cast_times", version, {{{"ID", 2}, {"Base", 1500}}});
        data.add("dbc_spell_duration", version, {{{"ID", 3}, {"Duration", 8000}}});
        data.add("dbc_spell_range", version, {{{"ID", 4}, {"RangeMax_0", 35.0}}});
        data.add("dbc_spell", version,
            {{{"ID", 10}, {"SpellIconID", 7}, {"CastingTimeIndex", 2}, {"DurationIndex", 3}, {"RangeIndex", 4}, {"SpellClassSet", 3}, {"SpellLevel", 1},
                 {"ManaCost", 30}, {"Effect_0", 2}, {"EffectBasePoints_0", 9}, {"EffectDieSides_0", 5}, {"Effect_1", 6}, {"EffectAura_1", 3},
                 {"EffectBasePoints_1", 1}, {"EffectDieSides_1", 1}, {"EffectAuraPeriod_1", 2000}, {"EffectTriggerSpell_1", 30}},
                {{"ID", 11}, {"SpellIconID", 7}, {"SpellClassSet", 3}, {"SpellLevel", 6}},
                {{"ID", 20}, {"Effect_0", 24}, {"EffectItemType_0", 500}, {"Reagent_0", 501}, {"ReagentCount_0", 3}, {"Totem_0", 502}},
                {{"ID", 30}}, {{"ID", 31}}});
        data.add("dbc_skill_line", version, {{{"ID", 5}, {"CategoryID", 7}}, {{"ID", 6}, {"CategoryID", 11}}});
        data.add("dbc_skill_line_ability", version,
            {{{"ID", 1}, {"SkillLine", 5}, {"Spell", 10}}, {{"ID", 2}, {"SkillLine", 5}, {"Spell", 11}}, {{"ID", 3}, {"SkillLine", 6}, {"Spell", 20}, {"MinSkillLineRank", 75}}});
        data.add("dbc_item_display_info", version, {{{"ID", 90}, {"InventoryIcon_0", "INV_Blade 01"}}});
        if (version != classic)
            data.add("dbc_item", version,
                {{{"ID", 500}, {"ClassID", 2}, {"SubclassID", 7}, {"DisplayInfoID", 90}, {"InventoryType", 13}}, {{"ID", 501}, {"ClassID", 7}}, {{"ID", 502}, {"ClassID", 4}}});
        data.add("dbc_item_set", version, {{{"ID", 1}, {"ItemID_0", 500}, {"ItemID_1", 502}, {"SetSpellID_0", 30}, {"SetSpellID_1", 31}, {"SetThreshold_0", 4}, {"SetThreshold_1", 2}}});
        data.add("dbc_item_sub_class", version, {{{"ID", 1}, {"ClassID", 2}, {"SubClassID", 7}}});
        data.add("dbc_creature_model_data", version, {{{"ID", 1}, {"ModelName", R"(Creature\Heron\GreyHeron.mdx)"}, {"ModelScale", 2.0}, {"CollisionHeight", 1.5}},
                                                          {{"ID", 2}, {"ModelName", R"(Character\People\Man.mdx)"}, {"ModelScale", 1.0}}});
        data.add("dbc_creature_display_info", version,
            {{{"ID", 40}, {"ModelID", 1}, {"CreatureModelScale", 0.5}, {"TextureVariation_0", "HeronSkin"}}, {{"ID", 41}, {"ModelID", 1}, {"CreatureModelScale", 1.0}},
                {{"ID", 42}, {"ModelID", 2}, {"CreatureModelScale", 1.0}, {"ExtendedDisplayInfoID", 8}}});
        data.add("dbc_creature_display_info_extra", version, {{{"ID", 8}, {"DisplayRaceID", 1}, {"DisplaySexID", 1}, {"NPCItemDisplay_2", 90}}});
        data.add("dbc_chr_races", version, {{{"ID", 1}}, {{"ID", 2}}, {{"ID", 9}, {"Flags", 1}}});
        data.add("dbc_chr_classes", version, {{{"ID", 1}}, {{"ID", 8}}});
        data.add("dbc_map", version, {{{"ID", 0}}, {{"ID", 33}, {"InstanceType", 1}, {"MaxPlayers", 5}}});
        data.add("dbc_area_table", version,
            {{{"ID", 100}, {"ExplorationLevel", 12}}, {{"ID", 101}, {"ParentAreaID", 100}}, {{"ID", 102}, {"ParentAreaID", 100}}, {{"ID", 200}, {"ContinentID", 33}}});
        data.add("dbc_taxi_nodes", version, {{{"ID", 1}, {"Pos_0", 50.0}, {"Pos_1", 25.0}, {"MountCreatureID_0", 9}}, {{"ID", 2}, {"Pos_0", 50.0}, {"Pos_1", 25.0}},
                                                {{"ID", 3}, {"Pos_0", 5000.0}, {"Pos_1", 25.0}, {"MountCreatureID_0", 9}}});
        data.add("dbc_world_safe_locs", version, {{{"ID", 1}, {"Loc_0", 10.0}, {"Loc_1", 90.0}}});
        data.add("dbc_faction", version,
            {{{"ID", 60}, {"ReputationIndex", 4}, {"ReputationRaceMask_0", 1}, {"ReputationBase_0", 3000}, {"ReputationRaceMask_1", 2}, {"ReputationClassMask_1", 128},
                 {"ReputationBase_1", -42000}, {"ParentFactionID", 61}},
                {{"ID", 61}, {"ReputationIndex", -1}}, {{"ID", 62}, {"ReputationIndex", -1}}});
        data.add("dbc_faction_template", version, {{{"ID", 1}, {"Faction", 60}, {"Enemies_0", 62}, {"Friend_0", 60}, {"Friend_1", 61}}, {{"ID", 2}, {"Faction", 60}, {"Enemies_0", 62}}});
        data.add("dbc_talent_tab", version, {{{"ID", 70}, {"ClassMask", 128}, {"OrderIndex", 1}, {"SpellIconID", 7}}, {{"ID", 71}, {"ClassMask", 128}}});
        data.add("dbc_talent", version, {{{"ID", 1}, {"TabID", 70}, {"TierID", 1}, {"ColumnIndex", 2}, {"SpellRank_0", 10}, {"SpellRank_1", 11}, {"PrereqTalent_0", 2}, {"PrereqRank_0", 4}},
                                            {{"ID", 2}, {"TabID", 70}, {"SpellRank_0", 31}}});
    }
    auto const text = [&](std::string const& table, std::string const& column, std::vector<std::pair<std::int64_t, std::string>> const& all) {
        std::vector<gamedata::test::Values> rows;
        rows.reserve(all.size());
        for (auto const& [id, name] : all)
            rows.push_back({{"ID", id}, {column, prefix + name}});
        data.add(table, version, rows, locale);
    };
    data.add("dbc_spell", version,
        {{{"ID", 10}, {"Name_lang", prefix + "Ember"}, {"NameSubtext_lang", "Rank 1"}, {"Description_lang", "Burns for $s1, then $o2 over $d."}, {"AuraDescription_lang", "$s2 every $t2."}},
            {{"ID", 11}, {"Name_lang", prefix + "Ember"}, {"NameSubtext_lang", "Rank 2"}}, {{"ID", 20}, {"Name_lang", prefix + "Forge a 100% plain blade"}},
            {{"ID", 30}, {"Name_lang", prefix + "Emberlight"}}, {{"ID", 31}, {"Name_lang", prefix + "The last ember"}}},
        locale);
    text("dbc_skill_line", "DisplayName_lang", {{5, "Fire"}, {6, "Smithing"}});
    text("dbc_item_set", "Name_lang", {{1, "Garb of the Ferryman"}});
    text("dbc_item_class", "ClassName_lang", {{2, "Weapon"}, {4, "Armor"}});
    text("dbc_item_sub_class", "DisplayName_lang", {{1, "Sword"}});
    text("dbc_chr_races", "Name_lang", {{1, "Heronfolk"}, {2, "Mossfolk"}, {9, "Nobody"}});
    text("dbc_chr_classes", "Name_lang", {{1, "Guard"}, {8, "Mage"}});
    text("dbc_map", "MapName_lang", {{0, "Eastland"}, {33, "The Crypt"}});
    text("dbc_area_table", "AreaName_lang", {{100, "Amber Vale"}, {101, "Slowwood"}, {102, "Chalk Teeth"}, {200, "Crypt of Lanterns"}});
    text("dbc_taxi_nodes", "Name_lang", {{1, "Port Amber"}, {2, "No bird"}, {3, "Far away"}});
    text("dbc_world_safe_locs", "AreaName_lang", {{1, "Old graves"}});
    text("dbc_faction", "Name_lang", {{60, "Keepers"}, {61, "Coast"}, {62, "Thorns"}});
    text("dbc_talent_tab", "Name_lang", {{70, "Cinders"}, {71, "Frost"}});
}

void put(fs::path const& path, std::string const& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << text;
}

// Two maps, one of a zone and one the client does not show: 200 x 100 pixels, a point of the world two pixels.
void put_maps(Data const& data)
{
    put(data.root() / "wotlk" / "worldmap" / "index.json",
        R"({"maps":[{"id":4,"map":0,"area":100,"floor":0,"shown":true,"image":"004.png","width":200,"height":100,)"
        R"("to_pixel":{"x":{"scale":-2,"offset":200},"y":{"scale":-1,"offset":100}}},)"
        R"({"id":5,"map":0,"area":100,"floor":0,"shown":false,"image":"005.png","width":200,"height":100,"to_pixel":null},)"
        R"({"id":6,"map":33,"area":0,"floor":1,"shown":true,"image":"006_f1.png","width":200,"height":100,"to_pixel":null}]})");
}

} // namespace

BOOST_AUTO_TEST_SUITE(game_data)

// Each question, in each version: what it reads exists, under these names.
BOOST_AUTO_TEST_CASE(every_question_in_every_version)
{
    Data const data;
    for (auto const version : versions)
        fill(data, version);
    for (std::string const version : {"classic", "tbc", "wotlk"})
        for (auto const& [kind, id, filters] : {std::tuple{"spells", 10, "class trade"}, std::tuple{"items", 500, "weapons armor bags gems"},
                 std::tuple{"creatures", 42, "people others"}, std::tuple{"zones", 100, "zones dungeons"}, std::tuple{"factions", 60, "reputation"}})
        {
            std::istringstream words{std::string{filters}};
            for (std::string only; words >> only;)
                (void)ask(data.root(), std::format(R"({{"what":"list","version":"{}","kind":"{}","text":"e","only":"{}"}})", version, kind, only));
            auto const one = std::format(R"({{"what":"one","version":"{}","kind":"{}","id":{}}})", version, kind, id);
            // 1.12.1 has no list of the items.
            if (version == "classic" && std::string_view{kind} == "items")
                BOOST_TEST(refused(data.root(), one) == "not_found");
            else
                BOOST_TEST(ask(data.root(), one).at("id").as_int64() == id);
            BOOST_TEST(refused(data.root(), std::format(R"({{"what":"one","version":"{}","kind":"{}","id":999999}})", version, kind)) == "not_found");
        }
    for (auto const* wrong : {R"({})", R"({"what":"list"})", R"({"what":"list","version":"wotlk"})", R"({"what":"list","version":"wotlk","kind":"players"})",
             R"({"what":"list","version":"wotlk","kind":"spells","only":"1=1"})", R"({"what":"list","version":"wotlk","kind":"spells","offset":-1})",
             R"({"what":"one","version":"cata","kind":"spells","id":1})", R"({"what":4,"version":"wotlk","kind":"spells"})"})
        BOOST_TEST(refused(data.root(), wrong) == "bad_request", wrong);
    BOOST_TEST(refused(data.root(), std::format(R"({{"what":"list","version":"wotlk","kind":"spells","text":"{}"}})", std::string(65, 'a'))) == "bad_request");
}

BOOST_AUTO_TEST_CASE(what_is_looked_for)
{
    Data const data;
    fill(data, wotlk);
    auto const list = [&](std::string_view more) { return ask(data.root(), std::format(R"({{"what":"list","version":"wotlk",{}}})", more)); };
    auto found = list(R"("kind":"spells")");
    BOOST_TEST(found.at("total").as_int64() == 5);
    BOOST_TEST(named(found.at("rows"), "id") == "10, 11, 20, 30, 31");
    BOOST_TEST(json::serialize(found.at("rows").at(0)) == R"({"id":10,"name":"Ember","rank":"Rank 1","icon":"spell_ember"})");
    // The very name first, then those that begin so.
    BOOST_TEST(named(list(R"("kind":"spells","text":"ember")").at("rows")) == "Ember, Ember, Emberlight, The last ember");
    BOOST_TEST(named(list(R"("kind":"spells","text":"31")").at("rows")) == "The last ember");
    BOOST_TEST(named(list(R"("kind":"spells","text":"0% p")").at("rows")) == "Forge a 100% plain blade"); // a text, not a pattern
    BOOST_TEST(list(R"("kind":"spells","text":"_")").at("total").as_int64() == 0);
    BOOST_TEST(list(R"("kind":"spells","text":"'; DROP TABLE dbc_spell; --")").at("total").as_int64() == 0);
    BOOST_TEST(named(list(R"("kind":"spells","only":"class")").at("rows"), "id") == "10, 11");
    BOOST_TEST(named(list(R"("kind":"spells","only":"trade")").at("rows"), "id") == "20");
    // An item is known by what makes it, or by its set.
    BOOST_TEST(named(list(R"("kind":"items","text":"plain blade")").at("rows"), "id") == "500");
    BOOST_TEST(named(list(R"("kind":"items","text":"ferryman")").at("rows"), "id") == "500, 502");
    BOOST_TEST(named(list(R"("kind":"items","only":"armor")").at("rows"), "id") == "502");
    BOOST_TEST(json::serialize(list(R"("kind":"items","text":"500")").at("rows").at(0)) ==
               R"({"id":500,"class":2,"slot":13,"icon":"inv_blade_01","class_name":"Weapon","sort":"Sword"})");
    BOOST_TEST(named(list(R"("kind":"creatures","text":"heron")").at("rows")) == "GreyHeron, GreyHeron");
    BOOST_TEST(named(list(R"("kind":"creatures","only":"people")").at("rows"), "race") == "Heronfolk");
    BOOST_TEST(named(list(R"("kind":"zones","only":"zones")").at("rows")) == "Amber Vale");
    BOOST_TEST(named(list(R"("kind":"zones","only":"dungeons")").at("rows"), "map") == "The Crypt");
    BOOST_TEST(named(list(R"("kind":"factions","only":"reputation")").at("rows"), "parent") == "Coast");
}

BOOST_AUTO_TEST_CASE(a_long_list_comes_by_pieces)
{
    Data const data;
    std::vector<gamedata::test::Values> rows;
    std::vector<gamedata::test::Values> names;
    for (int i = 1; i <= 130; ++i)
    {
        rows.push_back({{"ID", i}});
        names.push_back({{"ID", i}, {"Name_lang", "same"}});
    }
    data.add("dbc_faction", tbc, rows);
    data.add("dbc_faction", tbc, names, "enUS");
    std::set<std::int64_t> seen;
    for (int offset = 0; offset < 180; offset += 60)
    {
        auto const found = ask(data.root(), std::format(R"({{"what":"list","version":"tbc","kind":"factions","text":"same","offset":{}}})", offset));
        BOOST_TEST(found.at("total").as_int64() == 130);
        for (auto const& one : found.at("rows").as_array())
            seen.insert(one.at("id").as_int64());
    }
    BOOST_TEST(seen.size() == 130U);
}

BOOST_AUTO_TEST_CASE(a_spell)
{
    Data const data;
    fill(data, wotlk);
    fill(data, classic);
    data.sql("UPDATE dbc_spell SET School = 2 WHERE expansion_mask = 1 AND ID = 10; UPDATE dbc_spell SET SchoolMask = 20 WHERE expansion_mask = 4 AND ID = 10");
    data.sql("UPDATE dbc_spell SET EffectBaseDice_0 = 1, EffectBaseDice_1 = 1 WHERE expansion_mask = 1");
    for (std::string const version : {"classic", "wotlk"})
    {
        auto const one = ask(data.root(), std::format(R"({{"what":"one","version":"{}","kind":"spells","id":10}})", version));
        BOOST_TEST(one.at("text").as_string() == "Burns for 10 to 14, then 8 over 8 sec.");
        BOOST_TEST(one.at("aura_text").as_string() == "2 every 2.");
        BOOST_TEST(one.at("school").as_int64() == (version == "classic" ? 4 : 20)); // always a mask
        BOOST_TEST(one.at("cast_ms").as_int64() == 1500);
        BOOST_TEST(one.at("range").as_double() == 35.0);
        BOOST_TEST_REQUIRE(one.at("effects").as_array().size() == 2U);
        BOOST_TEST(one.at("effects").at(0).at("max").as_double() == 14.0);
        BOOST_TEST(one.at("effects").at(1).at("spell").at("name").as_string() == "Emberlight");
        BOOST_TEST(named(one.at("ranks"), "rank") == "Rank 1, Rank 2");
        BOOST_TEST(named(one.at("skills")) == "Fire");
        BOOST_TEST(json::serialize(one.at("talent")) == R"({"tree":"Cinders","class_name":"Mage","class":8})");
    }
    auto const recipe = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"spells","id":20})");
    BOOST_TEST(json::serialize(recipe.at("effects").at(0).at("item")) == R"({"id":500,"icon":"inv_blade_01"})");
    BOOST_TEST(json::serialize(recipe.at("reagents")) == R"([{"id":501,"icon":null,"count":3}])");
    BOOST_TEST(named(recipe.at("tools"), "id") == "502");
    BOOST_TEST(recipe.at("skills").at(0).at("rank").as_int64() == 75);
    BOOST_TEST(!recipe.contains("talent"));
}

BOOST_AUTO_TEST_CASE(an_item_and_the_looks_of_a_creature)
{
    Data const data;
    fill(data, wotlk);
    auto const item = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"items","id":500})");
    BOOST_TEST(named(item.at("made_by")) == "Forge a 100% plain blade");
    BOOST_TEST(item.at("used_by").as_array().empty());
    BOOST_TEST(named(item.at("sets")) == "Garb of the Ferryman");
    BOOST_TEST(named(item.at("sets").at(0).at("items"), "id") == "500, 502");
    BOOST_TEST(named(item.at("sets").at(0).at("bonuses"), "pieces") == "2, 4");
    BOOST_TEST(named(ask(data.root(), R"({"what":"one","version":"wotlk","kind":"items","id":501})").at("used_by"), "id") == "20");

    auto const heron = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"creatures","id":40})");
    BOOST_TEST(heron.at("scale").as_double() == 1.0);
    BOOST_TEST(heron.at("height").as_double() == 1.5);
    BOOST_TEST(named(heron.at("same_model"), "id") == "41");
    BOOST_TEST(!heron.contains("race"));
    auto const man = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"creatures","id":42})");
    BOOST_TEST(man.at("race").as_string() == "Heronfolk");
    BOOST_TEST(json::serialize(man.at("wears")) == R"([{"place":2,"look":90,"icon":"inv_blade_01"}])");
}

BOOST_AUTO_TEST_CASE(a_zone_and_what_is_on_its_map)
{
    Data const data;
    fill(data, wotlk);
    // Without the maps, all the rest.
    BOOST_TEST(ask(data.root(), R"({"what":"one","version":"wotlk","kind":"zones","id":100})").at("maps").as_array().empty());
    put_maps(data);
    auto const zone = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"zones","id":100})");
    BOOST_TEST(named(zone.at("places")) == "Chalk Teeth, Slowwood");
    BOOST_TEST_REQUIRE(zone.at("maps").as_array().size() == 1U); // the one the client shows
    auto const& map = zone.at("maps").at(0);
    BOOST_TEST(map.at("image").as_string() == "004");
    // Neither the one without a bird, nor the one that is elsewhere.
    BOOST_TEST(named(map.at("pins")) == "Port Amber, Old graves");
    BOOST_TEST(map.at("pins").at(0).at("x").as_double() == 75.0);
    BOOST_TEST(map.at("pins").at(0).at("y").as_double() == 50.0);
    BOOST_TEST(map.at("pins").at(1).at("x").as_double() == 10.0);
    BOOST_TEST(map.at("pins").at(1).at("y").as_double() == 90.0);
    // A place is shown on the map of its zone.
    auto const place = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"zones","id":101})");
    BOOST_TEST(place.at("parent").at("name").as_string() == "Amber Vale");
    BOOST_TEST(named(place.at("maps"), "image") == "004");
    auto const crypt = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"zones","id":200})");
    BOOST_TEST(named(crypt.at("maps"), "image") == "006_f1");
    BOOST_TEST(crypt.at("players").as_int64() == 5);
    for (auto const* damaged : {"", "[]", R"({"maps":4})", R"({"maps":[4,{}, {"area":100,"shown":true,"image":"004.png","to_pixel":{"x":3}}]})"})
    {
        put(data.root() / "wotlk" / "worldmap" / "index.json", damaged);
        (void)ask(data.root(), R"({"what":"one","version":"wotlk","kind":"zones","id":100})");
    }
}

// Two continents: the zone 300 is of a third map, painted on the first. The zone 100 has two floors.
BOOST_AUTO_TEST_CASE(the_atlas)
{
    Data const data;
    for (auto const version : versions)
    {
        fill(data, version);
        data.add("dbc_area_table", version, {{{"ID", 300}, {"ContinentID", 530}}, {{"ID", 301}, {"ParentAreaID", 300}}, {{"ID", 302}, {"ParentAreaID", 301}}});
        data.add("dbc_area_table", version, {{{"ID", 300}, {"AreaName_lang", "Ambermoor"}}}, "enUS");
    }
    auto const atlas = [&](std::string_view version) { return ask(data.root(), std::format(R"({{"what":"atlas","version":"{}"}})", version)); };
    auto const without = atlas("wotlk");
    BOOST_TEST(without.at("continents").as_array().empty());
    BOOST_TEST(without.at("redo").as_string().ends_with("--only maps"));
    BOOST_TEST(json::serialize(without.at("areas")) == R"({"100":"Amber Vale","200":"Crypt of Lanterns","300":"Ambermoor"})"); // the zones, not their places

    std::string const maps = R"({"maps":[{"id":14,"map":0,"area":0,"floor":0,"shown":true,"image":"014.png","width":100,"height":50,"to_pixel":{"x":{"scale":-0.01,"offset":50},"y":{"scale":-0.005,"offset":25}}},)"
        R"({"id":466,"map":530,"area":0,"floor":0,"shown":true,"image":"466.png","width":100,"height":50,"to_pixel":{"x":{"scale":-0.01,"offset":50},"y":{"scale":-0.005,"offset":25}}},)"
        R"({"id":4,"map":0,"area":100,"floor":1,"shown":true,"image":"004_f1.png","width":200,"height":100,"to_pixel":{"x":{"scale":-2,"offset":200},"y":{"scale":-1,"offset":100}}},)"
        R"({"id":4,"map":0,"area":100,"floor":2,"shown":true,"image":"004_f2.png","width":200,"height":100,"to_pixel":{"x":{"scale":-2,"offset":200},"y":{"scale":-1,"offset":100}}},)"
        R"({"id":4,"map":0,"area":100,"floor":3,"shown":false,"image":"004_f3.png","width":200,"height":100,"to_pixel":{"x":{"scale":-2,"offset":200},"y":{"scale":-1,"offset":100}}},)"
        R"({"id":462,"map":530,"area":300,"floor":0,"shown":true,"image":"462.png","width":100,"height":100,"to_pixel":{"x":{"scale":-0.02,"offset":-90},"y":{"scale":-0.03,"offset":331}}},)"
        R"({"id":7,"map":33,"area":200,"floor":1,"shown":true,"image":"007.png","width":100,"height":100,"to_pixel":{"x":{"scale":-1,"offset":0},"y":{"scale":-1,"offset":0}}}])";
    // 4 x 4: a place of the zone 300, a place of that one, an area unknown, the zone 100 cut in two runs, the zone of another continent.
    auto const with = [&](std::string const& runs) {
        for (std::string const version : {"classic", "tbc", "wotlk"})
            put(data.root() / version / "worldmap" / "index.json", maps + R"(,"grids":[{"map":0,"side":4,"size":266.5,"runs":)" + runs + "}]}");
    };
    with("[301,2,302,1,77,3,100,4,100,1,200,5]");
    for (std::string const version : {"tbc", "wotlk"})
    {
        auto const found = atlas(version);
        BOOST_TEST(!found.contains("redo"));
        BOOST_TEST_REQUIRE(found.at("continents").as_array().size() == 2U);
        auto const& east = found.at("continents").at(0);
        BOOST_TEST(east.at("name").as_string() == "Eastland");
        BOOST_TEST(named(east.at("zones")) == "Amber Vale, Ambermoor");
        BOOST_TEST(named(east.at("zones").at(0).at("images"), "image") == "004_f1, 004_f2");
        BOOST_TEST(east.at("zones").at(1).at("map").as_int64() == 530);
        BOOST_TEST(json::parse(json::serialize(east.at("grid"))) == json::parse(R"({"side":4,"size":266.5,"runs":[300,3,0,3,100,5,0,5]})"));
        auto const& image = east.at("images").at(0);
        BOOST_TEST((image.at("left").as_double() == 5000 && image.at("right").as_double() == -5000 && image.at("top").as_double() == 5000 && image.at("bottom").as_double() == -5000));
        BOOST_TEST_REQUIRE(east.at("moved").as_array().size() == 1U);
        BOOST_TEST(east.at("moved").at(0).at("add_x").as_double() == -2400.0);
        auto const& other = found.at("continents").at(1);
        BOOST_TEST(other.at("zones").as_array().empty());
        BOOST_TEST(other.at("grid").is_null());
        BOOST_TEST(other.at("name").as_string() == "530"); // the client has no name for it here
        // The page knows these, and no others.
        using cm::test::keys_of;
        auto const known = [&](json::value const& one, std::string_view name) {
            BOOST_TEST(keys_of(one.as_object()) == cm::test::members_of(CM_PAGE_TYPES, name), boost::test_tools::per_element());
        };
        known(east, "Continent"), known(east.at("zones").at(0), "Zone"), known(image, "Picture"), known(east.at("moved").at(0), "Moved"), known(east.at("grid"), "Grid");
        auto all = keys_of(found);
        all.insert("redo?");
        BOOST_TEST(all == cm::test::members_of(CM_PAGE_TYPES, "Atlas"), boost::test_tools::per_element());
    }
    BOOST_TEST(atlas("classic").at("continents").at(0).at("moved").as_array().empty());
    // Those of an older cm_extract: shown, and what to type to have the grids.
    put(data.root() / "wotlk" / "worldmap" / "index.json", maps + "}");
    BOOST_TEST(named(atlas("wotlk").at("continents").at(0).at("zones")) == "Amber Vale, Ambermoor");
    BOOST_TEST(atlas("wotlk").at("redo").as_string().ends_with("--only maps"));
    auto const state = ask(data.root(), R"({"what":"state"})");
    BOOST_TEST(!state.at("versions").at(2).as_object().contains("no_maps"));
    // A grid that is damaged is none; so are maps that are.
    for (auto const* wrong : {"[100,15]", "[100,17]", "[100]", "[100,-1,100,17]", R"(["a",16])", "4", "[100,9000000000]"})
    {
        with(wrong);
        BOOST_TEST(atlas("wotlk").at("continents").at(0).at("grid").is_null(), wrong);
    }
    for (auto const* damaged : {"", "[]", R"({"maps":4})", R"({"maps":[4,{},{"area":0,"map":0,"shown":true,"image":"1.png","width":1,"height":1,"to_pixel":{"x":{"scale":0},"y":{}}}]})"})
    {
        put(data.root() / "wotlk" / "worldmap" / "index.json", damaged);
        BOOST_TEST(atlas("wotlk").at("continents").as_array().empty(), damaged);
    }
}

BOOST_AUTO_TEST_CASE(a_faction_and_the_talents)
{
    Data const data;
    fill(data, wotlk);
    auto const one = ask(data.root(), R"({"what":"one","version":"wotlk","kind":"factions","id":60})");
    BOOST_TEST(json::serialize(one.at("starts")) == R"([{"races":["Heronfolk"],"classes":[],"base":3000},{"races":["Mossfolk"],"classes":["Mage"],"base":-42000}])");
    BOOST_TEST(named(one.at("enemies")) == "Thorns");
    BOOST_TEST(named(one.at("friends")) == "Coast"); // itself is not said
    BOOST_TEST(one.at("parent").at("id").as_int64() == 61);

    auto const talents = ask(data.root(), R"({"what":"talents","version":"wotlk"})");
    BOOST_TEST(named(talents.at("classes")) == "Mage"); // the only one that has some
    BOOST_TEST(talents.at("class").as_int64() == 8);
    BOOST_TEST(named(talents.at("trees")) == "Frost, Cinders");
    BOOST_TEST(json::serialize(talents.at("trees").at(1).at("talents")) ==
               R"([{"id":2,"row":0,"column":0,"ranks":[31],"name":"The last ember","icon":null},)"
               R"({"id":1,"row":1,"column":2,"ranks":[10,11],"name":"Ember","icon":"spell_ember","needs":{"id":2,"rank":5}}])");
    BOOST_TEST(refused(data.root(), R"({"what":"talents","version":"wotlk","class":64})") == "not_found");
    // One of another version of the game: the first there is.
    BOOST_TEST(ask(data.root(), R"({"what":"talents","version":"wotlk","class":6})").at("class").as_int64() == 8);
}

BOOST_AUTO_TEST_CASE(in_the_language_asked_for)
{
    Data const data;
    fill(data, wotlk);
    auto const name = [&](std::string_view language) {
        return named(ask(data.root(), std::format(R"({{"what":"list","version":"wotlk","kind":"spells","text":"11","language":"{}"}})", language)).at("rows"));
    };
    BOOST_TEST(name("fr") == "Ember"); // not there: what there is
    fill(data, wotlk, "frFR", "fr ");
    BOOST_TEST(name("fr") == "fr Ember");
    BOOST_TEST(name("en") == "Ember");
    BOOST_TEST(name("' OR 1 --") == "Ember");
}

BOOST_AUTO_TEST_CASE(without_the_data_it_says_what_to_do)
{
    cm::test::TempDir const empty{"cm_web_gamedata"};
    auto state = ask(empty.path(), R"({"what":"state"})");
    BOOST_TEST_REQUIRE(state.at("versions").as_array().size() == 3U);
    for (auto const& one : state.at("versions").as_array())
    {
        BOOST_TEST(!one.as_object().contains("counts"));
        BOOST_TEST(one.at("command").as_string().starts_with("cm_extract --client \"<the folder of your "));
        BOOST_TEST(one.at("command").as_string().ends_with("\"")); // all of it, not a part
    }
    BOOST_TEST(refused(empty.path(), R"({"what":"list","version":"wotlk","kind":"spells"})") == "no_data");

    // One version is there, and not its pictures.
    Data const data;
    fill(data, wotlk);
    fs::remove(data.root() / "tbc" / "database.txt");
    state = ask(data.root(), R"({"what":"state"})");
    BOOST_TEST(state.at("versions").at(1).as_object().contains("why"));
    auto const& there = state.at("versions").at(2).as_object();
    BOOST_TEST(there.at("counts").at("spells").as_int64() == 5);
    BOOST_TEST(there.at("no_icons").as_string().ends_with("--only icons"));
    BOOST_TEST(there.at("no_maps").as_string().ends_with("--only maps"));

    // A part of it damaged: said, and never an answer that lacks something.
    data.sql("DROP TABLE dbc_talent_tab_locale");
    BOOST_TEST(refused(data.root(), R"({"what":"talents","version":"wotlk"})") == "no_data");

    // All of it, while the service runs.
    std::ofstream{data.file(), std::ios::binary} << "not a database";
    BOOST_TEST(refused(data.root(), R"({"what":"list","version":"wotlk","kind":"spells"})") == "no_data");
}

BOOST_AUTO_TEST_CASE(pictures_and_nothing_else)
{
    cm::test::TempDir const dir{"cm_web_gamedata"};
    std::string const png = "\x89PNG\r\n\x1a\n and the rest";
    put(dir / "wotlk" / "icons" / "spell_ember-1.png", png);
    put(dir / "wotlk" / "icons" / "text.png", "not a picture");
    put(dir / "wotlk" / "icons" / ".hidden.png", png);
    put(dir / "wotlk" / "secret.png", png);
    put(dir / "secret.png", png);
    put(dir / "wotlk" / "worldmap" / "large.png", png + std::string(GameData::max_picture, 'x'));
    GameData const data{dir.path()};
    BOOST_TEST(data.picture("wotlk/icons/spell_ember-1.png").value() == png);
    for (auto const* wrong : {"", "/", "wotlk/icons", "wotlk/icons/", "wotlk/icons/.png", "wotlk/icons/text.png", "wotlk/icons/.hidden.png", "wotlk/icons/../secret.png",
             "wotlk/../secret.png", "wotlk/icons/..\\secret.png", "../wotlk/icons/spell_ember-1.png", "wotlk//icons/spell_ember-1.png", "wotlk/icons/Spell_ember-1.png",
             "cata/icons/spell_ember-1.png", "wotlk/icons/spell_ember-1.txt", "wotlk/worldmap/large.png", "wotlk/icons/a/b.png", "wotlk/icons/index.json"})
        BOOST_TEST(!data.picture(wrong).has_value(), wrong);
}

// Everything of a real one is read, and each text of its spells: CM_REAL_CLIENT_DATA is the folder of cm_extract.
BOOST_AUTO_TEST_CASE(a_real_one)
{
    auto const* const given = std::getenv("CM_REAL_CLIENT_DATA"); // NOLINT(concurrency-mt-unsafe): one thread
    if (given == nullptr)
        return;
    fs::path const root{given};
    auto const state = ask(root, R"({"what":"state"})");
    for (auto const& version : state.at("versions").as_array())
    {
        if (!version.as_object().contains("counts"))
            continue;
        auto const name = std::string{std::string_view{version.at("version").as_string()}};
        for (auto const* kind : {"spells", "items", "creatures", "zones", "factions"})
        {
            auto const total = version.at("counts").at(kind).as_int64();
            for (std::int64_t offset = 0; offset < total; offset += std::max<std::int64_t>(60, total / 5))
            {
                auto const found = ask(root, std::format(R"({{"what":"list","version":"{}","kind":"{}","offset":{}}})", name, kind, offset));
                for (auto const& row : found.at("rows").as_array())
                    if (row.at("id").as_int64() % 7 == 0)
                    {
                        auto const one = ask(root, std::format(R"({{"what":"one","version":"{}","kind":"{}","id":{}}})", name, kind, row.at("id").as_int64()));
                        if (auto const* const text = one.if_contains("text"); text != nullptr && std::string_view{kind} == "spells")
                            BOOST_TEST(!std::string_view{text->as_string()}.contains('$'), row.at("id").as_int64() << ": " << std::string_view{text->as_string()});
                    }
            }
        }
        // Each zone that has a map is on a continent, and each square of the grids is of one of them.
        auto const atlas = ask(root, std::format(R"({{"what":"atlas","version":"{}"}})", name));
        auto const& continents = atlas.at("continents").as_array();
        BOOST_TEST(continents.size() == (name == "classic" ? 2U : name == "tbc" ? 3U : 4U));
        std::size_t zones = 0;
        for (auto const& one : continents)
        {
            zones += one.at("zones").as_array().size();
            BOOST_TEST(one.at("grid").is_object(), std::string_view{one.at("name").as_string()});
        }
        BOOST_TEST(zones == (name == "classic" ? 46U : name == "tbc" ? 61U : 73U));
        auto const talents = ask(root, std::format(R"({{"what":"talents","version":"{}"}})", name));
        for (auto const& one : talents.at("classes").as_array())
            (void)ask(root, std::format(R"({{"what":"talents","version":"{}","class":{}}})", name, one.at("id").as_int64()));
    }
}

BOOST_AUTO_TEST_SUITE_END()
