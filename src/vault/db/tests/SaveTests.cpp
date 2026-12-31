// SPDX-License-Identifier: MIT
// A character taken by a map, read, written while it plays, given back; and all that a write may not do.
#include "Played.h"

#include <cm/store/Migrations.h>
#include <cm/store/Tables.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <tuple>
#include <utility>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = link::msg;
namespace gen = link::msg::gen;

BOOST_FIXTURE_TEST_SUITE(leases, Play)

BOOST_AUTO_TEST_CASE(each_time_it_is_given_the_epoch_goes_up)
{
    BOOST_TEST((lease(maria) == Lease{}));
    BOOST_TEST(taken(maria) == 1U);
    BOOST_TEST((lease(maria) == Lease{.epoch = 1, .process = here.process}));
    BOOST_TEST(read(maria).held_by == here.process);
    BOOST_REQUIRE((one(write(maria, 1, 1, 5)).verdict == Verdict::applied));
    BOOST_TEST(taken(maria, there) == 2U); // taken over: numbered from 1 again
    BOOST_TEST((lease(maria) == Lease{.epoch = 2, .process = there.process}));
    BOOST_TEST((lease(bob) == Lease{}));
}

BOOST_AUTO_TEST_CASE(what_cannot_be_taken)
{
    BOOST_TEST(!take(*db, 2, maria, 2002, now)->has_value()); // of realm 3
    BOOST_TEST(!take(*db, 3, 999, 2002, now)->has_value());
    BOOST_REQUIRE(delete_character(*db, news, 3, bob, now).has_value());
    BOOST_TEST(!take(*db, 3, bob, 2002, now)->has_value());
    BOOST_TEST((lease(maria) == Lease{}));
}

BOOST_AUTO_TEST_CASE(given_back_without_a_last_write)
{
    auto const epoch = taken(maria);
    std::array const wrong{HeldBy{maria, there.process, epoch}, HeldBy{maria, here.process, epoch + 1}, HeldBy{bob, 1, 1}};
    BOOST_REQUIRE(free_leases(*db, wrong, Left::where_it_comes_back).has_value()); // nobody holds them so
    BOOST_TEST(lease(maria).process == here.process);
    BOOST_TEST(read(maria).place.at.map == 571);

    std::array const held{HeldBy{maria, here.process, epoch}};
    BOOST_REQUIRE(free_leases(*db, held, Left::where_it_is).has_value());
    BOOST_TEST(lease(maria).process == 0U);
    BOOST_TEST(read(maria).place.at.map == 571);
}

BOOST_AUTO_TEST_CASE(after_a_fall_it_is_at_the_entrance)
{
    auto const back = wanted("x").place.comes_back;
    std::array const held{HeldBy{maria, here.process, taken(maria)}};
    BOOST_REQUIRE(free_leases(*db, held, Left::where_it_comes_back).has_value());
    auto const there_now = read(maria).place;
    BOOST_TEST((there_now.at == *back));
    BOOST_TEST(!there_now.instance.has_value());
    BOOST_TEST(!there_now.comes_back.has_value());

    // Outside: it stays where its last write left it.
    auto const epoch = taken(maria);
    BOOST_REQUIRE((one(whole(maria, epoch, 1, 5)).verdict == Verdict::applied));
    std::array const again{HeldBy{maria, here.process, epoch}};
    BOOST_REQUIRE(free_leases(*db, again, Left::where_it_comes_back).has_value());
    BOOST_TEST(read(maria).place.at.map == 1);
}

// Aboard a transport: it is still there after a fall; but not once it was brought back to an entrance.
BOOST_AUTO_TEST_CASE(aboard_a_transport)
{
    auto const aboard = [](msg::WriteEntry entry, bool entrance) {
        auto& at = *entry.difference.state.character_place;
        at.transport_guid = 0x1FC0'0000'0000'0004;
        at.transport_x = -7.5;
        at.transport_y = 0;
        at.transport_z = 11.25;
        at.transport_o = 3.5;
        if (entrance)
        {
            at.return_map_id = 530;
            at.return_x = at.return_y = at.return_z = at.return_o = 1;
        }
        return entry;
    };
    for (bool const entrance : {false, true})
    {
        auto const epoch = taken(maria);
        auto const written = aboard(whole(maria, epoch, 1, 5), entrance);
        BOOST_REQUIRE((one(written).verdict == Verdict::applied));
        std::array const held{HeldBy{maria, here.process, epoch}};
        BOOST_REQUIRE(free_leases(*db, held, Left::where_it_comes_back).has_value());
        BOOST_TEST(count("character_place WHERE transport_guid IS NOT NULL OR transport_x IS NOT NULL OR transport_y IS NOT NULL OR transport_z IS NOT NULL "
                         "OR transport_o IS NOT NULL") == (entrance ? 0 : 1));
        auto const at = loaded(maria, taken(maria)).image.rows.character_place.value();
        if (entrance)
        {
            BOOST_TEST(at.map_id == 530);
            BOOST_TEST((!at.transport_guid && !at.transport_x && !at.transport_y && !at.transport_z && !at.transport_o));
        }
        else
            BOOST_TEST((at == *written.difference.state.character_place));
        BOOST_REQUIRE(db->exec("UPDATE character_lease SET process_id = NULL WHERE character_id = ?", maria).has_value());
    }
    // Half of it, written by hand: it comes in all the same, aboard nothing.
    for (auto const* const half : {"transport_x = 1.5", "transport_guid = 7, transport_x = 1.5"})
    {
        BOOST_REQUIRE(db->exec(std::format("UPDATE character_place SET {} WHERE character_id = ?", half), maria).has_value());
        auto const image = loaded(maria, taken(maria));
        BOOST_TEST((!image.image.rows.character_place->transport_guid && !image.image.rows.character_place->transport_x), half);
        BOOST_TEST(link::encode(image).has_value(), half);
    }
}

BOOST_AUTO_TEST_CASE(a_start_of_the_store_is_a_new_era)
{
    auto const epoch = taken(maria);
    BOOST_REQUIRE((one(write(maria, epoch, 1, 77)).verdict == Verdict::applied));
    BOOST_TEST(begin_era(*db).value() == 1U);
    BOOST_TEST((lease(maria) == Lease{.epoch = epoch + 1}));
    BOOST_TEST((lease(bob) == Lease{})); // free: nothing of it changes
    BOOST_TEST(money(maria) == 77);
    BOOST_TEST(read(maria).place.at.map == 530); // at the entrance
    BOOST_TEST((one(write(maria, epoch, 2, 1)).verdict == Verdict::stale_epoch));
    BOOST_TEST((one(write(maria, epoch, 1, 1)).verdict == Verdict::stale_epoch));
    BOOST_TEST(begin_era(*db).value() == 0U);
    BOOST_TEST(taken(maria) == epoch + 2);
    BOOST_TEST(money(maria) == 77);
}

BOOST_AUTO_TEST_CASE(in_the_world_it_is_neither_deleted_nor_renamed)
{
    auto const epoch = taken(maria);
    BOOST_TEST((delete_character(*db, news, 3, maria, now).error().why == Why::in_play));
    BOOST_TEST((rename_character(*db, news, 3, maria, "Marie", {}).error().why == Why::in_play));
    BOOST_TEST(find_character(*db, 3, "Maria").has_value());
    auto last = write(maria, epoch, 1, 5);
    last.difference.release = true;
    BOOST_REQUIRE((one(last).verdict == Verdict::applied));
    BOOST_TEST(rename_character(*db, news, 3, maria, "Marie", {}).value() == "Marie");
    BOOST_TEST(delete_character(*db, news, 3, maria, now).has_value());
}

BOOST_AUTO_TEST_CASE(not_in_the_world_before_it_has_another_name)
{
    BOOST_TEST((rename_character(*db, news, 3, maria, "Marie", {}, 7).error().why == Why::not_asked)); // her player, by himself
    BOOST_TEST(ask_for_a_name(*db, 3, maria).value());
    BOOST_TEST(!ask_for_a_name(*db, 3, maria).value());
    BOOST_TEST((ask_for_a_name(*db, 2, maria).error().why == Why::not_found));
    BOOST_TEST(!take(*db, 3, maria, 2002, now)->has_value());
    BOOST_TEST((lease(maria) == Lease{}));
    // Both names are hers until it is done, and it stays asked when the new one is refused.
    BOOST_TEST((why_not("Maria") == Why::name_taken));
    BOOST_TEST((rename_character(*db, news, 3, maria, "Bob", {}, 7).error().why == Why::name_taken));
    BOOST_TEST((rename_character(*db, news, 3, maria, "Marie", {}, 8).error().why == Why::not_owner));
    BOOST_TEST(read(maria).must_rename);
    BOOST_TEST(rename_character(*db, news, 3, maria, "Marie", {}, 7).value() == "Marie");
    BOOST_TEST(!read(maria).must_rename);
    BOOST_TEST(rename_character(*db, news, 3, maria, "marie", {}, 7).value() == "Marie"); // his answer was lost
    BOOST_TEST((rename_character(*db, news, 3, maria, "Mary", {}, 7).error().why == Why::not_asked));
    BOOST_TEST((why_not("Marie") == Why::name_taken));
    make("Maria", 3, 9); // free again
    BOOST_TEST(taken(maria) == 1U);

    // Asked while it is in the world: it goes on, its saves too, and it does not come back in.
    BOOST_TEST(ask_for_a_name(*db, 3, maria).value());
    auto last = write(maria, 1, 1, 5);
    last.difference.release = true;
    BOOST_TEST((rename_character(*db, news, 3, maria, "Mary", {}, 7).error().why == Why::in_play));
    BOOST_REQUIRE((one(last).verdict == Verdict::applied));
    BOOST_TEST(!take(*db, 3, maria, 2002, now)->has_value());
    BOOST_TEST(rename_character(*db, news, 3, maria, "Mary", {}).has_value()); // an administrator does as well
    BOOST_TEST(taken(maria) == 2U);
    // A player deletes his own.
    BOOST_TEST((delete_character(*db, news, 3, bob, now, 7).error().why == Why::not_owner));
    BOOST_TEST(delete_character(*db, news, 3, bob, now, 8).has_value());
    BOOST_TEST(delete_character(*db, news, 3, bob, now, 8).has_value());
    BOOST_TEST((delete_character(*db, news, 3, bob, now, 7).error().why == Why::not_found));
    BOOST_TEST((delete_character(*db, news, 3, bob, now).error().why == Why::not_found));
    BOOST_TEST((ask_for_a_name(*db, 3, bob).error().why == Why::not_found));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(saves, Play)

BOOST_AUTO_TEST_CASE(numbers_duplicates_and_gaps)
{
    auto const epoch = taken(maria);
    BOOST_TEST((one(write(maria, epoch, 1, 100)) == Answer{.verdict = Verdict::applied, .last_applied = 1}));
    BOOST_TEST(money(maria) == 100);
    BOOST_TEST(read(maria).level == 13);
    // Sent again: the same answer, nothing written.
    BOOST_TEST((one(write(maria, epoch, 1, 999)).verdict == Verdict::applied));
    BOOST_TEST(money(maria) == 100);
    // One is missing: from then on, nothing but the whole character.
    BOOST_TEST((one(write(maria, epoch, 3, 300)) == Answer{.verdict = Verdict::gap, .last_applied = 1}));
    BOOST_TEST((one(write(maria, epoch, 2, 200)) == Answer{.verdict = Verdict::gap, .last_applied = 1}));
    BOOST_TEST((one(whole(maria, epoch, 1, 200)).verdict == Verdict::applied)); // an old number, whatever it carries
    BOOST_TEST(money(maria) == 100);
    BOOST_TEST((one(whole(maria, epoch, 5, 500)) == Answer{.verdict = Verdict::applied, .last_applied = 5}));
    BOOST_TEST((one(write(maria, epoch, 6, 600)).verdict == Verdict::applied));
    BOOST_TEST((one(whole(maria, epoch, 5, 500)).verdict == Verdict::applied)); // sent again, late
    BOOST_TEST(money(maria) == 600);
    BOOST_TEST((lease(maria) == Lease{.epoch = epoch, .last_seq = 6, .process = here.process}));

    BOOST_TEST((one(write(maria, epoch, 7, 1), there).verdict == Verdict::not_holder));
    BOOST_TEST((one(write(maria, epoch, 6, 1), there).verdict == Verdict::not_holder)); // nor is it told that it was applied
    BOOST_TEST((one(write(maria, epoch - 1, 7, 1)).verdict == Verdict::stale_epoch));
    BOOST_TEST((one(write(maria, epoch + 1, 1, 1)).verdict == Verdict::not_known));
    BOOST_TEST((one(write(bob, 0, 1, 1)).verdict == Verdict::not_holder)); // nobody ever held it
    BOOST_TEST(money(maria) == 600);
}

BOOST_AUTO_TEST_CASE(what_is_written_is_what_is_read)
{
    auto const epoch = taken(maria);
    auto all = whole(maria, epoch, 1, 5'000'000'001);
    all.difference.logout = true;
    *all.difference.state.character_place = {.map_id = 631, .zone_id = 4812, .pos_x = -0.1, .pos_y = 1e-9, .pos_z = 1234.0625, .orientation = 6.28, .instance_id = 1LL << 40,
        .return_map_id = 571, .return_x = 1.5, .return_y = 2.5, .return_z = 3.5, .return_o = 4.5,
        .transport_guid = 0x1FC0'0000'0000'0009, .transport_x = -1.5, .transport_y = 0.1, .transport_z = 1e-9, .transport_o = 6.25};
    auto& progress = *all.difference.state.character_progress;
    progress = {.level = 80, .xp = 12, .money = 5'000'000'001, .health = 0, .played_total = 3601, .played_level = 61};
    BOOST_REQUIRE((one(all).verdict == Verdict::applied));
    auto const image = loaded(maria, epoch);
    BOOST_REQUIRE((image.result == msg::LoadResult::ok));
    BOOST_TEST((image.image.rows == all.difference.state));
    BOOST_TEST(image.image.identity.guid == maria);
    BOOST_TEST(image.image.identity.name == "Maria");
    BOOST_TEST(image.image.identity.account == 7U);
    BOOST_TEST(image.image.identity.realm == 3);
    BOOST_TEST(image.image.identity.class_id == 2);
    BOOST_TEST(image.image.identity.appearance.facial_hair == 7);
    BOOST_TEST(image.image.epoch == epoch);
    BOOST_TEST(image.image.next_seq == 2U);
    BOOST_TEST(link::encode(image).has_value()); // it can travel
    BOOST_TEST(db->scalar_int64("SELECT logout_at FROM character_progress WHERE character_id = ?", maria)->value_or(0) == now + 60);

    // A change of one leaves the other alone, and what the store keeps beside it.
    BOOST_REQUIRE((one(write(maria, epoch, 2, 6)).verdict == Verdict::applied));
    BOOST_TEST((loaded(maria, epoch).image.rows.character_place == all.difference.state.character_place));
    BOOST_TEST(db->scalar_int64("SELECT logout_at FROM character_progress WHERE character_id = ?", maria)->value_or(0) == now + 60);
    open();
    BOOST_TEST(loaded(maria, epoch).image.rows.character_progress->money == 6);
    // A write that changes nothing still takes its number.
    BOOST_REQUIRE((one({maria, epoch, 3, {}}).verdict == Verdict::applied));
    BOOST_TEST(loaded(maria, epoch).image.next_seq == 4U);
}

// By the clock of the store. Nobody saw it go: that is said, and an older absence is not told in its place.
BOOST_AUTO_TEST_CASE(how_long_it_was_away)
{
    auto const at = [this](std::uint32_t character, MapOf const& map, std::int64_t when) {
        auto const epoch = take(*db, map.realm, character, map.process, when).value().value();
        auto const image = load(*db, map, character, epoch, when).value().image;
        return std::pair{epoch, image.absence_known ? std::optional{image.absent_s} : std::nullopt};
    };
    auto const leaves = [this](std::uint32_t character, Epoch epoch, Seq seq, MapOf const& map = here) {
        auto last = write(character, epoch, seq, 1);
        last.difference.logout = last.difference.release = true;
        BOOST_REQUIRE((one(last, map).verdict == Verdict::applied)); // at now + 60
    };
    auto [epoch, away] = at(maria, here, now);
    BOOST_TEST(!away.has_value()); // it never played
    BOOST_REQUIRE((one(whole(maria, epoch, 1, 5)).verdict == Verdict::applied));
    leaves(maria, epoch, 2);
    std::tie(epoch, away) = at(maria, here, now + 60 + 7200);
    BOOST_TEST(away.value_or(0) == 7200U);

    // Given, and it never played: it was away since the same time.
    std::array const held{HeldBy{maria, here.process, epoch}};
    BOOST_REQUIRE(free_leases(*db, held, Left::where_it_is).has_value());
    std::tie(epoch, away) = at(maria, here, now + 60 + 7300);
    BOOST_TEST(away.value_or(0) == 7300U);

    // It played, and its map fell.
    BOOST_REQUIRE((one(write(maria, epoch, 1, 6)).verdict == Verdict::applied));
    std::array const fallen{HeldBy{maria, here.process, epoch}};
    BOOST_REQUIRE(free_leases(*db, fallen, Left::where_it_comes_back).has_value());
    std::tie(epoch, away) = at(maria, there, now + 30);
    BOOST_TEST(!away.has_value());

    // The next time it leaves, it is known again; a clock that was set back since makes it no longer than nothing.
    leaves(maria, epoch, 1, there);
    std::tie(epoch, away) = at(maria, here, now);
    BOOST_TEST(away.value_or(1) == 0U);

    // It played, and the store fell.
    BOOST_REQUIRE((one(write(maria, epoch, 1, 7)).verdict == Verdict::applied));
    BOOST_REQUIRE(begin_era(*db).has_value());
    std::tie(epoch, away) = at(maria, here, now + 100);
    BOOST_TEST(!away.has_value());
}

BOOST_AUTO_TEST_CASE(only_who_holds_it_reads_it)
{
    auto const epoch = taken(maria);
    BOOST_TEST((loaded(maria, epoch, there).result == msg::LoadResult::not_holder));
    BOOST_TEST((loaded(maria, epoch - 1).result == msg::LoadResult::stale_epoch));
    BOOST_TEST((loaded(maria, epoch + 1).result == msg::LoadResult::not_holder));
    BOOST_TEST((loaded(maria, epoch, {here.process, 2, link::Expansion::tbc}).result == msg::LoadResult::wrong_realm));
    BOOST_TEST((loaded(999, epoch).result == msg::LoadResult::not_found));
    BOOST_TEST((loaded(bob, 0).result == msg::LoadResult::not_holder));
}

BOOST_AUTO_TEST_CASE(the_last_write_gives_it_back)
{
    auto const epoch = taken(maria);
    auto last = write(maria, epoch, 2, 9);
    last.difference.release = true;
    BOOST_REQUIRE((one(write(maria, epoch, 1, 8)).verdict == Verdict::applied));
    BOOST_TEST((one(last) == Answer{.verdict = Verdict::applied, .last_applied = 2, .released = true}));
    BOOST_TEST(lease(maria).process == 0U);
    // The map heard neither answer: both again, both applied already.
    BOOST_TEST((one(write(maria, epoch, 1, 8)).verdict == Verdict::applied));
    BOOST_TEST((one(last) == Answer{.verdict = Verdict::applied, .last_applied = 2}));
    BOOST_TEST((one(write(maria, epoch, 3, 1)).verdict == Verdict::not_holder));
    // Another map has it since.
    auto const next = taken(maria, there);
    BOOST_TEST((one(last).verdict == Verdict::stale_epoch));
    BOOST_TEST(lease(maria).process == there.process);
    BOOST_TEST(loaded(maria, next, there).image.rows.character_progress->money == 9);
}

BOOST_AUTO_TEST_CASE(what_it_cannot_hold_sets_it_aside)
{
    auto const refused = [&](msg::WriteEntry wrong, std::string_view because) {
        BOOST_TEST_CONTEXT(because)
        {
            auto const epoch = taken(maria);
            BOOST_REQUIRE((one(write(maria, epoch, 1, 50)).verdict == Verdict::applied));
            wrong.character = maria;
            wrong.epoch = epoch;
            wrong.seq = 2;
            auto const answer = one(wrong);
            BOOST_TEST((answer.verdict == Verdict::invalid));
            BOOST_TEST(answer.why.contains(because), answer.why);
            // Nothing of it was kept, its last good state is there, and nobody has it.
            auto const now_there = read(maria);
            BOOST_TEST(now_there.money == 50);
            BOOST_TEST(now_there.held_by == 0U);
            BOOST_TEST(now_there.set_aside.value_or("") == answer.why);
            BOOST_TEST(lease(maria).last_seq == 1U);
            BOOST_TEST((one(write(maria, epoch, 2, 1)).verdict == Verdict::invalid));
            BOOST_TEST((loaded(maria, epoch).result == msg::LoadResult::quarantined));
            BOOST_TEST(!take(*db, 3, maria, 1, now)->has_value());
            BOOST_TEST(begin_era(*db).has_value());
            BOOST_TEST(!take(*db, 3, maria, 1, now)->has_value());
            BOOST_TEST(put_back(*db, 3, maria).value().set_aside.value_or("") == answer.why);
            BOOST_TEST((put_back(*db, 3, maria).error().why == Why::not_aside));
        }
    };
    auto quest = write(maria, 0, 0, 1);
    quest.difference.changes.character_quest_done.put = {{.quest_id = 133}};
    refused(quest, "character_quest_done: the store has no table for it yet");
    auto item = whole(maria, 0, 0, 1);
    item.difference.state.item.emplace_back().item_id = 7;
    refused(item, "item 7: it does not exist, and this map was not given this number");
    auto kill = write(maria, 0, 0, 1);
    kill.difference.changes.character_honor_kill.put = {{.kill_seq = 1}};
    refused(kill, "character_honor_kill: not in this version");
    auto half = whole(maria, 0, 0, 1);
    half.difference.state.character_place.reset();
    refused(half, "character_place: missing");
    auto gone = write(maria, 0, 0, 1);
    gone.difference.changes.character_progress = {gen::OneOp::deleted, {}};
    refused(gone, "character_progress: missing");
    auto converted = whole(maria, 0, 0, 1);
    converted.difference.converted = true;
    refused(converted, "nothing to convert");
    auto broke = write(maria, 0, 0, -1); // the link does not let it through: the table does not either
    refused(broke, "constraint");
}

BOOST_AUTO_TEST_CASE(several_together_or_none)
{
    auto const m = taken(maria);
    auto const b = taken(bob);
    BOOST_REQUIRE((one(write(maria, m, 1, 300)).verdict == Verdict::applied));
    BOOST_REQUIRE((one(write(bob, b, 1, 100)).verdict == Verdict::applied));
    auto const trade = std::vector{write(maria, m, 2, 250), write(bob, b, 2, 150)};
    auto answers = together(trade);
    BOOST_TEST((answers[0].verdict == Verdict::applied));
    BOOST_TEST((answers[1].verdict == Verdict::applied));
    BOOST_TEST(money(maria) == 250);
    BOOST_TEST(money(bob) == 150);
    answers = together(trade); // again
    BOOST_TEST((answers[0].verdict == Verdict::applied));
    BOOST_TEST((answers[1].verdict == Verdict::applied));
    BOOST_TEST(money(bob) == 150);

    // One of them is not the next: neither is kept, both are asked for whole.
    answers = together({write(maria, m, 3, 0), write(bob, b, 4, 400)});
    BOOST_TEST((answers[0] == Answer{.verdict = Verdict::gap, .last_applied = 2}));
    BOOST_TEST((answers[1] == Answer{.verdict = Verdict::gap, .last_applied = 2}));
    BOOST_TEST(money(maria) == 250);
    BOOST_TEST((one(write(maria, m, 3, 1)).verdict == Verdict::gap));
    BOOST_TEST((one(whole(maria, m, 4, 250)).verdict == Verdict::applied));
    BOOST_TEST((one(whole(bob, b, 5, 150)).verdict == Verdict::applied));

    // Part of it applied already: no map sends that.
    answers = together({write(maria, m, 4, 0), write(bob, b, 6, 400)});
    BOOST_TEST((answers[0].verdict == Verdict::gap));
    BOOST_TEST((answers[1] == Answer{.verdict = Verdict::gap, .last_applied = 5}));
    BOOST_TEST(money(bob) == 150);
}

BOOST_AUTO_TEST_CASE(the_refusal_of_one_is_a_gap_for_the_other)
{
    auto const m = taken(maria);
    auto const b = taken(bob);
    BOOST_REQUIRE((one(write(maria, m, 1, 300)).verdict == Verdict::applied));
    BOOST_REQUIRE((one(write(bob, b, 1, 100)).verdict == Verdict::applied));
    auto const elsewhere = taken(maria, there);
    auto answers = together({write(maria, m, 2, 200), write(bob, b, 2, 200)});
    BOOST_TEST((answers[0].verdict == Verdict::stale_epoch));
    BOOST_TEST((answers[1] == Answer{.verdict = Verdict::gap, .last_applied = 1}));
    BOOST_TEST(money(bob) == 100);
    BOOST_TEST(money(maria) == 300);
    BOOST_TEST((lease(maria) == Lease{.epoch = elsewhere, .process = there.process})); // hers is untouched
    BOOST_TEST((one(whole(bob, b, 3, 100)).verdict == Verdict::applied));

    // What Bob cannot hold: he is set aside, not her.
    auto const again = taken(maria);
    auto wrong = write(bob, b, 4, 100);
    wrong.difference.changes.character_quest_done.put = {{.quest_id = 133}};
    answers = together({write(maria, again, 1, 300), wrong});
    BOOST_TEST((answers[0].verdict == Verdict::gap));
    BOOST_TEST((answers[1].verdict == Verdict::invalid));
    BOOST_TEST(!lease(maria).set_aside);
    BOOST_TEST(lease(bob).set_aside);
}

BOOST_AUTO_TEST_CASE(what_goes_from_one_to_the_other_makes_no_money)
{
    auto const m = taken(maria);
    auto const b = taken(bob);
    BOOST_REQUIRE((one(write(maria, m, 1, 300)).verdict == Verdict::applied));
    BOOST_REQUIRE((one(write(bob, b, 1, 100)).verdict == Verdict::applied));
    auto const answers = together({write(maria, m, 2, 300), write(bob, b, 2, 150)});
    BOOST_TEST((answers[0].verdict == Verdict::invalid));
    BOOST_TEST(answers[0].why.contains("400 to 450"), answers[0].why);
    BOOST_TEST((answers[1].verdict == Verdict::gap));
    BOOST_TEST(money(bob) == 100);

    // Nor does it use up items that he does not have.
    auto const again = std::vector{write(bob, b, 4, 100)};
    auto whole_bob = whole(bob, b, 3, 100);
    BOOST_REQUIRE((one(whole_bob).verdict == Verdict::applied));
    BOOST_TEST((together(again, here, {{25, 1}}).front().verdict == Verdict::invalid));
}

// A trade is applied, its answer lost, and one of the two has left since for another map: sent again, it is not refused as if it had
// never been. The map would take it back for the other, and the money would be there twice.
BOOST_AUTO_TEST_CASE(a_trade_sent_again_when_one_has_left)
{
    auto const m = taken(maria);
    auto const b = taken(bob);
    BOOST_REQUIRE((one(write(maria, m, 1, 300)).verdict == Verdict::applied));
    BOOST_REQUIRE((one(write(bob, b, 1, 100)).verdict == Verdict::applied));
    for (auto const& trade : {std::vector{write(bob, b, 2, 54), write(maria, m, 2, 346)}, std::vector{write(maria, m, 2, 346), write(bob, b, 2, 54)}})
    {
        (void)together(trade);
        auto last = write(bob, b, 3, 54);
        last.difference.release = true;
        BOOST_REQUIRE((one(last).verdict == Verdict::applied));
        (void)taken(bob, there);
        for (auto const& answer : together(trade))
            BOOST_TEST((answer.verdict == Verdict::applied));
        BOOST_TEST(!lease(maria).needs_full);
        BOOST_REQUIRE(db->exec("UPDATE character_lease SET epoch = ?, last_seq = 2, process_id = ? WHERE character_id = ?", to_db(b),
                            to_db(here.process), bob).has_value()); // the other order
    }
    BOOST_TEST(money(maria) + money(bob) == 400);
}

// What travels (schema/character/) and the tables here are described apart: they say the same.
BOOST_AUTO_TEST_CASE(the_tables_hold_what_travels)
{
    store::Model model;
    for (auto const& migration : schema().migrations)
        for (auto const& operation : migration.operations)
            BOOST_REQUIRE(store::apply_to_model(model, operation).has_value());
    std::size_t kept = 0;
    for (auto const* domain : gen::all_row_domains)
    {
        auto const* const table = model.table(domain->name);
        if (table == nullptr)
            continue; // with what uses it, later: refused until then
        ++kept;
        BOOST_TEST_CONTEXT(domain->name)
        {
            for (auto const& column : domain->columns)
            {
                auto const* const here_too = table->column(column.name);
                BOOST_REQUIRE_MESSAGE(here_too != nullptr, column.name);
                BOOST_TEST(here_too->is_nullable == column.nullable, column.name);
                BOOST_TEST((here_too->type == store::ColumnType::real) == (column.type == gen::WireType::f64), column.name);
                BOOST_TEST((here_too->type == store::ColumnType::text) == (column.type == gen::WireType::text), column.name);
                BOOST_TEST((here_too->type == store::ColumnType::blob) == (column.type == gen::WireType::bits), column.name);
                BOOST_TEST(here_too->length == column.max_length, column.name);
                // What travels can be written: a bound here alone would set aside a character that is well.
                if (here_too->type == store::ColumnType::integer && column.type != gen::WireType::u64)
                {
                    BOOST_TEST(here_too->min.value_or(column.min) <= column.min, column.name);
                    BOOST_TEST(here_too->max.value_or(column.max) >= column.max, column.name);
                }
            }
            // The others are the key, and what the store alone writes.
            for (auto const& column : table->columns)
                BOOST_TEST((std::ranges::any_of(domain->columns, [&](auto const& one) { return one.name == column.name; }) ||
                               column.name == "character_id" || column.name == "logout_at" || column.name == "holder_kind" ||
                               column.name == "holder_id" || column.name == "realm_id"),
                    domain->name << "." << column.name << " does not travel");
        }
    }
    BOOST_TEST(kept == 25U);
}

BOOST_AUTO_TEST_SUITE_END()
