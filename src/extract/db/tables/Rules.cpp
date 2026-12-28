// SPDX-License-Identifier: MIT
// The rules around the game: achievements, quests, holidays, money, mail, rest, realms.
#include "extract/db/tables/Fields.h"

namespace cm::extract::db
{

using namespace fields;

namespace
{

constexpr Field achievement[] = {
    i32("Faction", 1), // -1: both, 0: Horde, 1: Alliance
    i32("Instance_ID", 2), // a map; -1: none
    u32("Supercedes", 3), // the one before it
    text("Title_lang", 4),
    text("Description_lang", 21),
    u32("Category", 38),
    u32("Points", 39),
    u32("Ui_order", 40),
    u32("Flags", 41),
    u32("IconID", 42),
    text("Reward_lang", 43),
    u32("Minimum_criteria", 60), // 0: all of them
    u32("Shares_criteria", 61), // the one whose criteria it has
};
constexpr Field achievement_criteria[] = {
    u32("Achievement_ID", 1),
    u32("Type", 2),
    u32("Asset_ID", 3), // what the type is about: a creature, a quest...
    u32("Quantity", 4),
    u32("Start_event", 5),
    u32("Start_asset", 6),
    u32("Fail_event", 7),
    u32("Fail_asset", 8),
    text("Description_lang", 9),
    u32("Flags", 26),
    u32("Timer_start_event", 27),
    u32("Timer_asset_ID", 28),
    u32("Timer_time", 29), // seconds
    u32("Ui_order", 30),
};
constexpr Field achievement_category[] = {i32("Parent", 1), text("Name_lang", 2), u32("Ui_order", 19)};
constexpr Field quest_info[] = {text("InfoName_lang", 1)}; // "Elite"
constexpr Field quest_sort[] = {text("SortName_lang", 1)};
constexpr Field quest_xp[] = {u32("Difficulty", 1).times(10)}; // by level
constexpr Field quest_faction_reward[] = {i32("Difficulty", 1).times(10)}; // 1: won, 2: lost
constexpr Field holidays[] = {
    u32("Duration", 1).times(10), // hours of each stage
    u32("Date", 11).times(26), // packed as in the packets: minute, hour, day of the week, day, month, year
    u32("Region", 37),
    u32("Looping", 38),
    u32("CalendarFlags", 39).times(10),
    u32("HolidayNameID", 49),
    u32("HolidayDescriptionID", 50),
    u32("Priority", 52),
    i32("CalendarFilterType", 53), // -1: a holiday; 0: every week; 1: Darkmoon; 2: a battleground's
    u32("Flags", 54),
};
constexpr Field holiday_names[] = {text("Name_lang", 1)};
constexpr Field holiday_descriptions[] = {text("Description_lang", 1)};
constexpr Field currency_types[] = {u32("ItemID", 1), u32("CategoryID", 2), u32("BitIndex", 3)}; // from 1, among those known
constexpr Field currency_category[] = {u32("Flags", 1), text("Name_lang", 2)};
constexpr Field auction_house[] = {
    u32("FactionID", 1),
    u32("DepositRate", 2), // percent
    u32("ConsignmentRate", 3),
    text("Name_lang", 4),
};
constexpr Field prices[] = {u32("Cost", 1)}; // copper
constexpr Field mail_template[] = {text("Subject_lang", none, 1, 1), text("Body_lang", 1, 18, 18)};
constexpr Field stationery[] = {u32("ItemID", 1), u32("Flags", 3)};
constexpr Field package[] = {u32("Cost", 2), text("Name_lang", 3)};
constexpr Field exhaustion[] = {
    i32("Xp", 1),
    real("Factor", 2), // of the experience won
    real("OutdoorHours", 3),
    real("InnHours", 4),
    text("Name_lang", 5), // "Rested"
    real("Threshold", 14, 22, 22),
};
constexpr Field server_messages[] = {text("Text_lang", 1)}; // "[SERVER] Shutdown in %s"
constexpr Field cfg_configs[] = {u32("RealmType", 1), u32("PlayerKillingAllowed", 2), u32("Roleplaying", 3)};
constexpr Field cfg_categories[] = { // the zone of a realm; in 1.12.1 an id for each region, several rows with the same
    u32("LocaleMask", 1),
    u32("Create_charsetMask", 2), // the letters a name may have there
    u32("Flags", 3),
    text("Name_lang", 4),
};
constexpr Field banned_add_ons[] = {
    u32("NameMD5", 1).times(4),
    u32("VersionMD5", 5).times(4),
    u32("LastModified", 9),
    u32("Flags", 10),
};

constexpr TableSpec all[] = {
    {"dbc_achievement", "Achievement", {none, none, 248}, achievement},
    {"dbc_achievement_criteria", "Achievement_Criteria", {none, none, 124}, achievement_criteria},
    {"dbc_achievement_category", "Achievement_Category", {none, none, 80}, achievement_category},
    {"dbc_quest_info", "QuestInfo", {40, 72, 72}, quest_info},
    {"dbc_quest_sort", "QuestSort", {40, 72, 72}, quest_sort},
    {"dbc_quest_xp", "QuestXP", {none, none, 44}, quest_xp},
    {"dbc_quest_faction_reward", "QuestFactionReward", {none, none, 44}, quest_faction_reward},
    {"dbc_holidays", "Holidays", {none, none, 220}, holidays},
    {"dbc_holiday_names", "HolidayNames", {none, none, 72}, holiday_names},
    {"dbc_holiday_descriptions", "HolidayDescriptions", {none, none, 72}, holiday_descriptions},
    {"dbc_currency_types", "CurrencyTypes", {none, none, 16}, currency_types},
    {"dbc_currency_category", "CurrencyCategory", {none, none, 76}, currency_category},
    {"dbc_auction_house", "AuctionHouse", {52, 84, 84}, auction_house},
    {"dbc_bank_bag_slot_prices", "BankBagSlotPrices", {8, 8, 8}, prices},
    {"dbc_stable_slot_prices", "StableSlotPrices", {8, 8, 8}, prices},
    {"dbc_mail_template", "MailTemplate", {40, 140, 140}, mail_template},
    {"dbc_stationery", "Stationery", {16, 16, 16}, stationery},
    {"dbc_package", "Package", {48, 80, 80}, package},
    {"dbc_exhaustion", "Exhaustion", {60, 92, 92}, exhaustion},
    {"dbc_server_messages", "ServerMessages", {40, 72, 72}, server_messages},
    {"dbc_cfg_configs", "Cfg_Configs", {16, 16, 16}, cfg_configs},
    {"dbc_cfg_categories", "Cfg_Categories", {none, 84, 84}, cfg_categories},
    {"dbc_banned_add_ons", "BannedAddOns", {none, none, 44}, banned_add_ons},
};

} // namespace

std::span<const TableSpec> rules() noexcept
{
    return all;
}

} // namespace cm::extract::db
