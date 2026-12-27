// SPDX-License-Identifier: MIT
// The writer and the readers on real servers (CM_TEST_MYSQL, CM_TEST_POSTGRESQL): what is said written is there, once and
// only once, whenever the connection is cut. The jobs add 1 to a number: run twice, or lost, it shows.
#include <boost/asio.hpp>
#include <boost/test/unit_test.hpp>

#include "WriterHelpers.h"

#include <cm/store/ReadPool.h>
#include <cm/store/Writer.h>
#include <cm/test/Server.h>

#include <array>
#include <atomic>
#include <future>
#include <random>
#include <tuple>

using namespace cm::store;
using namespace std::chrono_literals;
using cm::store::test::eventually;
using cm::store::test::explain;
using cm::store::test::Results;
namespace asio = boost::asio;
using asio::ip::tcp;

namespace
{

struct Mysql
{
    static constexpr Engine engine = Engine::mysql;
    static constexpr std::string_view others = "SELECT id FROM information_schema.processlist WHERE db = DATABASE() AND id <> "
                                               "CONNECTION_ID()";
    static std::string kill(std::int64_t id) { return "KILL " + std::to_string(id); }
};
struct Postgresql
{
    static constexpr Engine engine = Engine::postgresql;
    static constexpr std::string_view others = "SELECT pid FROM pg_stat_activity WHERE datname = current_database() AND pid <> "
                                               "pg_backend_pid()";
    static std::string kill(std::int64_t id) { return "SELECT pg_terminate_backend(" + std::to_string(id) + ")"; }
};
using Engines = std::tuple<Mysql, Postgresql>;

template <class On>
bool absent()
{
    if (!cm::test::server_url(On::engine).empty())
        return false;
    BOOST_TEST_MESSAGE("no " << to_string(On::engine) << " server given: left out");
    BOOST_TEST(true);
    return true;
}

// A network cable to the server, that can be cut around one message of the client.
class Cable
{
public:
    enum class Cut : std::uint8_t
    {
        before, // the message never arrives
        after,  // it arrives, its answer never comes back
    };

    explicit Cable(ServerOptions const& to) : m_to(to), m_acceptor(m_context, {asio::ip::address_v4::loopback(), 0})
    {
        accept();
        m_thread = std::thread{[this] { m_context.run(); }};
    }
    Cable(Cable const&) = delete;
    Cable& operator=(Cable const&) = delete;
    ~Cable()
    {
        m_context.stop();
        m_thread.join();
    }

    [[nodiscard]] ServerOptions options() const
    {
        auto out = m_to;
        out.host = "127.0.0.1";
        out.port = m_acceptor.local_endpoint().port();
        return out;
    }
    // Cuts around the `message`-th message of the client from now on (1: the next).
    void arm(Cut cut, int message)
    {
        m_cut = cut;
        m_left = message;
    }
    [[nodiscard]] int cuts() const { return m_cuts; }

private:
    struct Pair : std::enable_shared_from_this<Pair>
    {
        Pair(Cable& owner, tcp::socket socket) : cable(owner), client(std::move(socket)), server(owner.m_context) {}

        void close()
        {
            boost::system::error_code ignored;
            (void)client.close(ignored);
            (void)server.close(ignored);
        }
        void from_client()
        {
            client.async_read_some(asio::buffer(up), [self = shared_from_this()](boost::system::error_code error, std::size_t n) {
                if (error)
                    return self->close();
                bool const now = self->cable.m_left > 0 && --self->cable.m_left == 0;
                if (now)
                {
                    ++self->cable.m_cuts;
                    if (self->cable.m_cut == Cut::before)
                        return self->close();
                    self->deaf = true;
                }
                asio::async_write(self->server, asio::buffer(self->up, n), [self](boost::system::error_code failed, std::size_t) {
                    if (failed)
                        return self->close();
                    self->from_client();
                });
            });
        }
        void from_server()
        {
            server.async_read_some(asio::buffer(down), [self = shared_from_this()](boost::system::error_code error, std::size_t n) {
                if (error || self->deaf)
                    return self->close(); // the server has answered: what it did is done
                asio::async_write(self->client, asio::buffer(self->down, n), [self](boost::system::error_code failed, std::size_t) {
                    if (failed)
                        return self->close();
                    self->from_server();
                });
            });
        }

        Cable& cable;
        tcp::socket client;
        tcp::socket server;
        std::array<char, 65536> up{};
        std::array<char, 65536> down{};
        bool deaf = false;
    };

    void accept()
    {
        m_acceptor.async_accept([this](boost::system::error_code error, tcp::socket socket) {
            if (error)
                return;
            auto pair = std::make_shared<Pair>(*this, std::move(socket));
            boost::system::error_code failed;
            asio::connect(pair->server, tcp::resolver{m_context}.resolve(m_to.host, std::to_string(m_to.port), failed), failed);
            if (!failed)
            {
                pair->client.set_option(tcp::no_delay{true});
                pair->server.set_option(tcp::no_delay{true});
                pair->from_client();
                pair->from_server();
            }
            accept();
        });
    }

    ServerOptions m_to;
    asio::io_context m_context;
    tcp::acceptor m_acceptor;
    std::atomic<Cut> m_cut{Cut::before};
    std::atomic<int> m_left{0};
    std::atomic<int> m_cuts{0};
    std::thread m_thread;
};

template <class On>
struct Fixture
{
    Fixture() : place(On::engine), db(connect_or_fail())
    {
        auto const made = db.execute_script("CREATE TABLE purse (id BIGINT PRIMARY KEY, gold BIGINT NOT NULL); "
                                            "INSERT INTO purse (id, gold) VALUES (1, 0)");
        BOOST_REQUIRE_MESSAGE(made.has_value(), explain(made));
    }
    Database connect_or_fail()
    {
        auto made = Database::connect(place.options());
        BOOST_REQUIRE_MESSAGE(made.has_value(), explain(made));
        return std::move(*made);
    }
    static std::unique_ptr<Writer> writer(ServerOptions const& where)
    {
        auto opened = Writer::open(where, {.batch_window = 1ms, .retry_interval = 20ms});
        BOOST_REQUIRE_MESSAGE(opened.has_value(), explain(opened));
        return std::move(*opened);
    }
    std::int64_t gold() { return db.scalar_int64("SELECT gold FROM purse WHERE id = 1").value().value_or(-1); }

    cm::test::ServerDatabase place;
    Database db;
};

Job one_gold(std::move_only_function<void(JobResult)> done, std::function<void()> after = {}, bool fails = false)
{
    Job job;
    job.body = [after = std::move(after), fails](Database& db) -> cm::expected<void, Error> {
        if (auto const added = db.exec("UPDATE purse SET gold = gold + 1 WHERE id = 1"); !added)
            return cm::unexpected(added.error());
        if (after)
            after();
        if (fails)
            return cm::unexpected(Error{ErrorKind::constraint, 0, "refused on purpose"});
        return {};
    };
    job.done = std::move(done);
    job.bytes = 16;
    job.urgent = true;
    return job;
}

} // namespace

BOOST_AUTO_TEST_SUITE(server_writer)

BOOST_AUTO_TEST_CASE_TEMPLATE(a_job_that_fails_is_undone_alone, On, Engines)
{
    if (absent<On>())
        return;
    Fixture<On> on;
    Results results;
    auto writer = on.writer(on.place.options());
    for (int i = 0; i < 30; ++i)
        writer->post(one_gold(results.collector(), {}, i % 3 == 0));
    // A statement refused inside a job that goes on.
    Job job;
    job.body = [](Database& db) -> cm::expected<void, Error> {
        if (db.exec("INSERT INTO purse (id, gold) VALUES (1, 0)"))
            return cm::unexpected(Error{ErrorKind::sql, 0, "the same key twice"});
        return db.exec("UPDATE purse SET gold = gold + 100 WHERE id = 1").transform([](int) {});
    };
    job.done = results.collector();
    writer->post(std::move(job));
    BOOST_REQUIRE(results.wait_for(31));
    int failed = 0;
    for (auto const& result : results.take())
        failed += result.status ? 0 : 1;
    BOOST_TEST(failed == 10);
    BOOST_TEST(on.gold() == 120);
}

BOOST_AUTO_TEST_CASE_TEMPLATE(an_answer_lost_to_a_commit_is_neither_a_loss_nor_a_double, On, Engines)
{
    if (absent<On>())
        return;
    Fixture<On> on;
    Cable cable{on.place.options()};
    auto writer = on.writer(cable.options());
    std::int64_t expected = 0;
    // After the job: the end of its savepoint is the first message, COMMIT the second.
    for (auto const cut : {Cable::Cut::after, Cable::Cut::before, Cable::Cut::after, Cable::Cut::before})
    {
        Results results;
        std::atomic<int> runs{0};
        writer->post(one_gold(results.collector(), [&] {
            if (++runs == 1)
                cable.arm(cut, 2);
        }));
        BOOST_REQUIRE(results.wait_for(1, 30s));
        auto const result = results.take();
        BOOST_TEST(result[0].status.has_value(), explain(result[0].status));
        BOOST_TEST(on.gold() == ++expected);
        BOOST_TEST(runs == (cut == Cable::Cut::after ? 1 : 2));
    }
    BOOST_TEST(cable.cuts() == 4);
    BOOST_TEST(writer->stats().settled == 2);
    BOOST_TEST((writer->state().health == WriterHealth::healthy));
}

// Cut at every message in turn, wherever it falls: the mark, the job, its savepoint, the commit.
BOOST_AUTO_TEST_CASE_TEMPLATE(a_cut_anywhere, On, Engines)
{
    if (absent<On>())
        return;
    Fixture<On> on;
    Cable cable{on.place.options()};
    auto writer = on.writer(cable.options());
    std::int64_t expected = 0;
    for (int message = 1; message <= 10; ++message)
        for (auto const cut : {Cable::Cut::before, Cable::Cut::after})
        {
            Results results;
            cable.arm(cut, message);
            for (int i = 0; i < 3; ++i)
                writer->post(one_gold(results.collector()));
            BOOST_REQUIRE(results.wait_for(3, 30s));
            for (auto const& result : results.take())
                BOOST_TEST(result.status.has_value(), explain(result.status));
            expected += 3;
            BOOST_REQUIRE_EQUAL(on.gold(), expected);
        }
    BOOST_TEST(cable.cuts() >= 10);
}

// The server closes the connections at any moment, while the jobs come.
BOOST_AUTO_TEST_CASE_TEMPLATE(connections_killed_at_any_moment, On, Engines)
{
    if (absent<On>())
        return;
    Fixture<On> on;
    auto writer = on.writer(on.place.options());
    std::atomic<int> done{0};
    std::atomic<int> written{0};
    std::atomic<bool> stop{false};
    int posted = 0;
    std::thread killer{[&] {
        std::mt19937 random{20261227};
        while (!stop)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20 + random() % 60));
            std::vector<std::int64_t> ids;
            if (auto rows = on.db.query(On::others))
                while (rows->next().value_or(false))
                    ids.push_back(rows->int64(0));
            for (auto const id : ids)
                (void)on.db.execute_script(On::kill(id));
        }
    }};
    auto const end = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < end)
    {
        for (int i = 0; i < 5; ++i, ++posted)
            writer->post(one_gold([&](JobResult result) {
                written += result.status ? 1 : 0;
                ++done;
            }));
        std::this_thread::sleep_for(2ms);
    }
    stop = true;
    killer.join();
    BOOST_REQUIRE(eventually([&] { return done == posted; }, 30s));
    BOOST_TEST(written == posted);
    BOOST_TEST(on.gold() == posted);
    auto const stats = writer->stats();
    BOOST_TEST_MESSAGE(to_string(On::engine) << ": " << posted << " jobs, " << stats.retries << " batches run again, "
                                             << stats.settled << " found written");
    BOOST_TEST(stats.retries > 0U);
}

BOOST_AUTO_TEST_CASE_TEMPLATE(readers_see_one_image_and_what_was_written_before, On, Engines)
{
    if (absent<On>())
        return;
    Fixture<On> on;
    auto writer = on.writer(on.place.options());
    auto pool = ReadPool::open(on.place.options(), {.readers = 2}, writer.get());
    BOOST_REQUIRE_MESSAGE(pool.has_value(), explain(pool));
    for (int i = 0; i < 5; ++i)
    {
        auto const before = writer->post(one_gold({}));
        std::promise<std::array<std::int64_t, 3>> seen;
        (*pool)->post({[&](Database& db) {
                           auto const gold = [&] {
                               return db.scalar_int64("SELECT gold FROM purse WHERE id = 1").value().value_or(-1);
                           };
                           auto const first = gold();
                           // Written while it reads: not for it.
                           bool const written = writer->wait_committed(writer->post(one_gold({})), 10s);
                           auto const second = gold();
                           bool const refused = !db.exec("UPDATE purse SET gold = 0").has_value();
                           seen.set_value({first, second, written && refused ? 1 : 0});
                       },
            before});
        auto future = seen.get_future();
        BOOST_REQUIRE(future.wait_for(20s) == std::future_status::ready);
        auto const [first, second, fine] = future.get();
        BOOST_TEST(first == 2 * i + 1);
        BOOST_TEST(second == first);
        BOOST_TEST(fine == 1);
    }
    BOOST_TEST(on.gold() == 10);
}

BOOST_AUTO_TEST_SUITE_END()
