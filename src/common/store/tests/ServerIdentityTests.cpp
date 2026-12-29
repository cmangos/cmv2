// SPDX-License-Identifier: MIT
// Whom a password is given to. A server played here says hello as MySQL or PostgreSQL does, takes TLS with a certificate of ours, and
// tells whether the client then said who it is.
#include <boost/test/unit_test.hpp>

#include <cm/store/Database.h>
#include <cm/test/TempDir.h>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/asio/write.hpp>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace cm::store;
namespace asio = boost::asio;
using asio::ip::tcp;

namespace
{

// A key, and its certificate for `name`, signed by itself.
struct Identity
{
    std::string key;
    std::string certificate;
};

std::string utf8_of(std::filesystem::path const& path)
{
    auto const text = path.u8string();
    return {text.begin(), text.end()};
}

std::string text_of(BIO* bio)
{
    char* data = nullptr;
    auto const size = BIO_get_mem_data(bio, &data);
    return {data, static_cast<std::size_t>(size)};
}

Identity make_identity(std::string const& name)
{
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> const key{EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256"), EVP_PKEY_free};
    std::unique_ptr<X509, decltype(&X509_free)> const certificate{X509_new(), X509_free};
    BOOST_REQUIRE((key && certificate));
    auto* const x = certificate.get();
    X509_set_version(x, 2);
    ASN1_INTEGER_set(X509_get_serialNumber(x), 1);
    X509_gmtime_adj(X509_getm_notBefore(x), -3600);
    X509_gmtime_adj(X509_getm_notAfter(x), 3600);
    X509_set_pubkey(x, key.get());
    std::vector<unsigned char> const common_name{name.begin(), name.end()};
    std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> const who{X509_NAME_new(), X509_NAME_free}; // that of the certificate is const in OpenSSL 4
    BOOST_REQUIRE(who);
    X509_NAME_add_entry_by_txt(who.get(), "CN", MBSTRING_ASC, common_name.data(), static_cast<int>(common_name.size()), -1, 0);
    X509_set_subject_name(x, who.get());
    X509_set_issuer_name(x, who.get());
    for (auto const& [what, value] : {std::pair{NID_subject_alt_name, "DNS:" + name}, std::pair{NID_basic_constraints, std::string{"critical,CA:TRUE"}}})
    {
        std::unique_ptr<X509_EXTENSION, decltype(&X509_EXTENSION_free)> const more{X509V3_EXT_conf_nid(nullptr, nullptr, what, value.c_str()), X509_EXTENSION_free};
        BOOST_REQUIRE(more);
        X509_add_ext(x, more.get(), -1);
    }
    BOOST_REQUIRE(X509_sign(x, key.get(), EVP_sha256()) != 0);
    std::unique_ptr<BIO, decltype(&BIO_free)> const key_text{BIO_new(BIO_s_mem()), BIO_free};
    std::unique_ptr<BIO, decltype(&BIO_free)> const certificate_text{BIO_new(BIO_s_mem()), BIO_free};
    PEM_write_bio_PrivateKey(key_text.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr);
    PEM_write_bio_X509(certificate_text.get(), x);
    return {text_of(key_text.get()), text_of(certificate_text.get())};
}

// One client only.
class Played
{
public:
    Played(Engine engine, Identity const& identity, bool has_tls) : m_engine(engine), m_has_tls(has_tls)
    {
        m_tls.use_private_key(asio::buffer(identity.key), asio::ssl::context::pem);
        m_tls.use_certificate(asio::buffer(identity.certificate), asio::ssl::context::pem);
        m_thread = std::thread{[this] { serve(); }};
    }
    ~Played() { (void)was_told(); }
    Played(Played const&) = delete;
    Played& operator=(Played const&) = delete;

    [[nodiscard]] std::uint16_t port() const { return m_port; }
    // Whether the client said who it is. It has gone.
    bool was_told()
    {
        if (m_thread.joinable())
        {
            // Nobody may have come: somebody does.
            asio::io_context io;
            tcp::socket socket{io};
            boost::system::error_code ignored;
            (void)socket.connect({asio::ip::address_v4::loopback(), m_port}, ignored);
            (void)socket.close(ignored);
            m_thread.join();
        }
        return m_told;
    }

private:
    void serve()
    {
        boost::system::error_code error;
        tcp::socket socket{m_io};
        (void)m_acceptor.accept(socket, error);
        (void)m_acceptor.close(error);
        std::array<std::uint8_t, 1024> in{};
        if (m_engine == Engine::mysql)
        {
            (void)asio::write(socket, asio::buffer(hello()), error);
            if (!error && asio::read(socket, asio::buffer(in, 36), error) != 36) // asks for TLS, or logs in without it
                return;
            if (!m_has_tls)
            {
                m_told = !error;
                return;
            }
        }
        else
        {
            (void)asio::read(socket, asio::buffer(in, 8), error);
            (void)asio::write(socket, asio::buffer(std::string_view{m_has_tls ? "S" : "N"}), error);
            if (!m_has_tls)
            {
                m_told = asio::read(socket, asio::buffer(in, 8), error) == 8;
                return;
            }
        }
        asio::ssl::stream<tcp::socket&> safe{socket, m_tls};
        (void)safe.handshake(asio::ssl::stream_base::server, error);
        if (!error)
            m_told = safe.read_some(asio::buffer(in), error) > 0;
    }
    [[nodiscard]] std::vector<std::uint8_t> hello() const
    {
        std::vector<std::uint8_t> out{0, 0, 0, 0, 10}; // size and number; the protocol
        auto const add = [&](std::string_view text) { out.insert(out.end(), text.begin(), text.end()); };
        add(std::string_view{"8.0.0\0\1\0\0\0" "12345678\0", 19}); // version, connection, first part of the challenge
        std::uint32_t const able = 0x01FF'FFFFU & ~0x20U & (m_has_tls ? ~0U : ~0x800U); // everything but compression
        out.push_back(static_cast<std::uint8_t>(able));
        out.push_back(static_cast<std::uint8_t>(able >> 8U));
        add(std::string_view{"\x2D\2\0", 3}); // utf8mb4; autocommit
        out.push_back(static_cast<std::uint8_t>(able >> 16U));
        out.push_back(static_cast<std::uint8_t>(able >> 24U));
        out.push_back(21);
        out.insert(out.end(), 10, 0);
        add(std::string_view{"123456789012\0mysql_native_password\0", 35});
        out[0] = static_cast<std::uint8_t>(out.size() - 4);
        return out;
    }

    Engine m_engine;
    bool m_has_tls;
    bool m_told = false; // read once the thread has ended
    asio::io_context m_io;
    asio::ssl::context m_tls{asio::ssl::context::tls_server};
    tcp::acceptor m_acceptor{m_io, {asio::ip::address_v4::loopback(), 0}};
    std::uint16_t m_port = m_acceptor.local_endpoint().port();
    std::thread m_thread;
};

} // namespace

BOOST_AUTO_TEST_SUITE(server_identity)

BOOST_AUTO_TEST_CASE(a_password_goes_to_the_right_server_only)
{
    cm::test::TempDir const dir{"cm_store_identity"};
    auto const ours = make_identity("localhost");
    auto const theirs = make_identity("localhost");
    auto const file = [&](std::string const& name, std::string const& text) {
        std::ofstream{dir / name, std::ios::binary} << text;
        return utf8_of(dir / name);
    };
    auto const our_authority = file("ours.pem", ours.certificate);
    for (auto const engine : {Engine::mysql, Engine::postgresql})
    {
        if (engine == Engine::postgresql && !has_postgresql())
            continue;
        BOOST_TEST_CONTEXT(to_string(engine))
        {
            std::string why;
            // Whether the server heard who we are; no such server lets us in.
            auto const tells = [&](Identity const& identity, std::string const& host, bool verify, std::string const& authority, bool has_tls = true) {
                Played server{engine, identity, has_tls};
                ServerOptions options;
                options.engine = engine;
                options.host = host;
                options.port = server.port();
                options.user = "me";
                options.password = "s3cret";
                options.database = "a";
                options.verify_server = verify;
                options.authority = authority;
                auto const refused = Database::connect(options);
                BOOST_TEST(!refused.has_value());
                why = refused ? std::string{} : refused.error().message;
                BOOST_TEST(!why.contains("s3cret"), why);
                return server.was_told();
            };
            BOOST_TEST(tells(theirs, "localhost", false, {}), why); // as it was: anyone
            BOOST_TEST(tells(ours, "localhost", true, our_authority), why);
            BOOST_TEST(!tells(theirs, "localhost", true, our_authority), "another server was told");
            BOOST_TEST(!tells(ours, "127.0.0.1", true, our_authority), "a server of another name was told");
            BOOST_TEST(!tells(ours, "localhost", true, {}), "no authority of the system knows this server");
            BOOST_TEST(!tells(ours, "localhost", true, our_authority, false), "a server without TLS was told");
            BOOST_TEST(!tells(ours, "localhost", true, utf8_of(dir / "none.pem")), "without the file, nobody can be believed");
            BOOST_TEST(why.contains("none.pem"), why);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()
