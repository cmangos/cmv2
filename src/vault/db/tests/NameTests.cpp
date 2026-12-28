// SPDX-License-Identifier: MIT
#include <boost/test/unit_test.hpp>

#include "vault/db/Names.h"

#include <cm/link/Text.h>

using namespace cm::vault;
namespace msg = cm::link::msg;
namespace alphabet = cm::link::msg::alphabet;
using msg::NameProblem;

BOOST_AUTO_TEST_SUITE(names)

BOOST_AUTO_TEST_CASE(a_name_is_written_one_way_and_checked)
{
    msg::NamingRules const normal;
    auto check = [&](std::string_view name) { return check_name(name, normal); };
    BOOST_TEST(check("maria").name == "Maria");
    BOOST_TEST(check("mARIA").key == "maria");
    BOOST_TEST(check("élodie").name == "Élodie");          // Latin-1
    BOOST_TEST((check("ŁUKASZ").problem == NameProblem::invalid_character)); // Ł is U+0141: beyond Latin Extended-A's part
    BOOST_TEST(check("āDAM").name == "Ādam");               // Latin Extended-A pairs
    BOOST_TEST(check("straße").name == "Straße");
    BOOST_TEST(check("ßtraße").name == "ẞtraße"); // capital sharp s first
    BOOST_TEST(check("иван").name == "Иван");             // Cyrillic
    BOOST_TEST(check("ёжик").name == "Ёжик");
    BOOST_TEST(check("김철수").name == "김철수");         // East Asian, no case
    BOOST_TEST((check("").problem == NameProblem::empty));
    BOOST_TEST((check("a").problem == NameProblem::too_short));
    BOOST_TEST((check("abcdefghijklm").problem == NameProblem::too_long)); // 13 characters
    BOOST_TEST((check("абвгдежзийкл").problem == NameProblem::none));      // 12 characters, 24 bytes
    BOOST_TEST((check("Maria2").problem == NameProblem::invalid_character));
    BOOST_TEST((check("Ma ria").problem == NameProblem::invalid_character));
    BOOST_TEST((check("Mariaд").problem == NameProblem::mixed_alphabets));
    BOOST_TEST((check("\xC3").problem == NameProblem::invalid_character)); // not UTF-8
    BOOST_TEST((check("\xC0\xADna").problem == NameProblem::invalid_character)); // an overlong form
    BOOST_TEST((check("\xED\xA0\x80na").problem == NameProblem::invalid_character)); // a surrogate
    BOOST_TEST((check(std::string_view{"Ma\0ria", 6}).problem == NameProblem::invalid_character)); // a NUL
    // Stricter realms: basic Latin only, longer minimum.
    msg::NamingRules const strict{4, 12, alphabet::basic_latin};
    BOOST_TEST((check_name("Élodie", strict).problem == NameProblem::invalid_character));
    BOOST_TEST((check_name("Ana", strict).problem == NameProblem::too_short));
    BOOST_TEST((check_name("anna", strict).name == "Anna"));
    BOOST_TEST(name_key("ÉLODIE") == "élodie");
    // The key is link::fold_case's, the one every service compares names with.
    for (std::string_view const name : {"MARIA", "ÉLODIE", "ĀDAM", "ẞTRASSE", "ЁЖИК", "ŁUKASZ", "김철수", "Guild Of Ω"})
        BOOST_TEST(name_key(name) == cm::link::fold_case(name), name);
    BOOST_TEST(name_key("\xC3" "Ab") == "\xC3" "Ab"); // not UTF-8: its bytes
}

BOOST_AUTO_TEST_SUITE_END()
