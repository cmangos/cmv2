// SPDX-License-Identifier: MIT
// The SQL of the login service is the same for every engine: reads the string literals of its sources (tests and fuzzers aside)
// that hold SQL, and fails on SQLite's own language (PRAGMA, ON CONFLICT, INSERT OR, GLOB, COLLATE, RETURNING, AUTOINCREMENT,
// WITHOUT ROWID, STRICT, TEMP tables and triggers, sqlite_ tables).
#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{

std::string read_file(std::filesystem::path const& path)
{
    std::ifstream in{path, std::ios::binary};
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// The string literals of a C++ source, comments and character literals skipped; raw strings included. Adjacent
// literals ("SELECT a " "FROM t") are one: joined.
std::vector<std::string> literals(std::string const& text)
{
    std::vector<std::string> out;
    std::size_t last_end = std::string::npos; // where the previous literal ended
    auto const add = [&](std::size_t start, std::string literal) {
        bool const adjacent = last_end != std::string::npos && !out.empty() &&
                              text.find_first_not_of(" \t\r\n", last_end) == start;
        if (adjacent)
            out.back() += literal;
        else
            out.push_back(std::move(literal));
    };
    std::size_t i = 0;
    while (i < text.size())
    {
        if (text.compare(i, 2, "//") == 0)
        {
            i = text.find('\n', i);
            if (i == std::string::npos)
                break;
            continue;
        }
        if (text.compare(i, 2, "/*") == 0)
        {
            i = text.find("*/", i + 2);
            if (i == std::string::npos)
                break;
            i += 2;
            continue;
        }
        if (text[i] == '\'')
        {
            for (++i; i < text.size() && text[i] != '\''; ++i)
                if (text[i] == '\\')
                    ++i;
            ++i;
            continue;
        }
        if (text.compare(i, 2, "R\"") == 0)
        {
            auto const open = text.find('(', i + 2);
            if (open == std::string::npos)
                break;
            auto const end = ")" + text.substr(i + 2, open - i - 2) + "\"";
            auto const close = text.find(end, open + 1);
            if (close == std::string::npos)
                break;
            add(i, text.substr(open + 1, close - open - 1));
            i = close + end.size();
            last_end = i;
            continue;
        }
        if (text[i] == '"')
        {
            auto const start = i;
            std::string literal;
            for (++i; i < text.size() && text[i] != '"'; ++i)
            {
                if (text[i] == '\\' && i + 1 < text.size())
                    ++i;
                literal.push_back(text[i]);
            }
            ++i;
            add(start, std::move(literal));
            last_end = i;
            continue;
        }
        ++i;
    }
    return out;
}

std::vector<std::string> findings(std::string const& text)
{
    static std::regex const sql{R"(\b(SELECT|INSERT|UPDATE|DELETE|CREATE|DROP|ALTER)\b)"};
    static std::regex const sqlite{
        R"(\bPRAGMA\b|\bON CONFLICT\b|\bINSERT OR\b|\bGLOB\b|\bCOLLATE\b|\bRETURNING\b|\bAUTOINCREMENT\b|)"
        R"(\bWITHOUT ROWID\b|\)\s*STRICT\b|\bTEMP(ORARY)?\s+(TABLE|TRIGGER|VIEW)\b|\bsqlite_[a-z_]+|)"
        R"(\blast_insert_rowid\b|\bVACUUM\b|\bzeroblob\b|\brandomblob\b)"};
    std::vector<std::string> out;
    for (auto const& literal : literals(text))
    {
        if (!std::regex_search(literal, sql))
            continue;
        std::smatch match;
        if (std::regex_search(literal, match, sqlite))
            out.push_back(match.str() + " in: " + literal.substr(0, 120));
    }
    return out;
}

} // namespace

BOOST_AUTO_TEST_CASE(the_scanner_sees_sqlite)
{
    BOOST_TEST(findings(R"cpp(db.exec("INSERT INTO t (a) VALUES (?) " "ON CONFLICT (a) DO NOTHING");)cpp").size() == 1U);
    BOOST_TEST(findings("auto sql = R\"sql(SELECT name FROM sqlite_schema)sql\";").size() == 1U);
    BOOST_TEST(findings(R"cpp(db.exec("SELECT a FROM t WHERE b = ?"); // GLOB in a comment)cpp").empty());
    BOOST_TEST(findings(R"cpp(log("the PRAGMA is gone");)cpp").empty()); // not SQL
}

BOOST_AUTO_TEST_CASE(the_service_speaks_portable_sql)
{
    std::filesystem::path const root{CM_LOGIN_SOURCE_DIR};
    std::size_t files = 0;
    for (auto const& entry : std::filesystem::recursive_directory_iterator(root))
    {
        auto const extension = entry.path().extension();
        auto const relative = entry.path().lexically_relative(root).generic_string();
        if (!entry.is_regular_file() || (extension != ".cpp" && extension != ".h") || relative.contains("/tests/") ||
            relative.contains("/fuzz/"))
            continue;
        ++files;
        for (auto const& finding : findings(read_file(entry.path())))
            BOOST_ERROR(relative << ": " << finding);
    }
    BOOST_TEST(files > 10U);
}
