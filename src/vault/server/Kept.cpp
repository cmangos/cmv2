// SPDX-License-Identifier: MIT
#include "vault/server/Kept.h"

#include "vault/db/ClientData.h"

#include <chrono>
#include <iterator>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

namespace
{

constexpr std::chrono::milliseconds ask_again{200};

ClientAccount account_of(KeptOwner const& owner)
{
    return {.account = owner.account, .family = owner.family};
}

bool names_no_realm(KeptOwner const& owner, std::uint32_t character)
{
    return character != 0 && owner.realm == 0;
}

link::Error not_yet()
{
    return {link::Errc::unavailable, "the realm of this session is not known yet", ask_again};
}

} // namespace

template <class T>
void Kept::refuse(link::Responder<T> const& answer, store::Error const& error) const
{
    m_log.debug("what the clients keep: {}", store::describe(error));
    answer.fail(link::Errc::unavailable, "the database cannot do it now", ask_again);
}

template <class T>
void Kept::serve(link::Connection& relay, Who const& who, void (Kept::*work)(KeptOwner const&, T const&, link::Responder<T> const&))
{
    relay.on<T>([weak = weak_from_this(), who, work](T const& asked, link::Responder<T> const& answer) {
        auto const self = weak.lock();
        if (!self || self->m_stopped)
            return answer.fail(link::Errc::unavailable, "the store stops");
        auto const owner = who(asked.session, asked.account);
        if (!owner)
            return answer.fail(link::Errc::refused, "not the account of an open session");
        (*self.*work)(*owner, asked, answer);
    });
}

template <class T>
void Kept::serve_once(link::Connection& relay, Who const& who, link::KeyedResults<T>& answers,
    void (Kept::*work)(KeptOwner const&, T const&, std::function<void(cm::expected<bool, store::Error> const&)>))
{
    relay.on<T>([weak = weak_from_this(), who, &answers, work, sender = relay.peer().id](T const& asked, link::Responder<T> const& answer) {
        auto const self = weak.lock();
        if (!self || self->m_stopped)
            return answer.fail(link::Errc::unavailable, "the store stops");
        auto const owner = who(asked.session, asked.account);
        if (!owner)
            return answer.fail(link::Errc::refused, "not the account of an open session");
        if (answers.begin(sender, asked.key, answer) != link::KeyStart::run)
            return;
        (*self.*work)(*owner, asked, [self, &answers, sender, key = asked.key](cm::expected<bool, store::Error> const& done) {
            if (!done)
            {
                self->m_log.debug("what the clients keep: {}", store::describe(done.error()));
                return answers.finish(sender, key, cm::unexpected(link::Error{link::Errc::unavailable, "the database cannot do it now", ask_again}));
            }
            answers.finish(sender, key, msg::ClientDataSetResult{*done ? msg::ClientDataResult::ok : msg::ClientDataResult::not_yours});
        });
    });
}

void Kept::listen_to(link::Connection& relay, Who const& who)
{
    serve<msg::ClientDataGet>(relay, who, &Kept::read);
    serve<msg::TutorialsGet>(relay, who, &Kept::read_tutorials);
    serve_once<msg::ClientDataSet>(relay, who, m_slots, &Kept::write);
    serve_once<msg::TutorialsSet>(relay, who, m_tutorials, &Kept::write_seen);
}

void Kept::read(KeptOwner const& owner, msg::ClientDataGet const& asked, link::Responder<msg::ClientDataGet> const& answer)
{
    bool const of_character = asked.character != 0 && asked.character_slots != 0;
    if (of_character && names_no_realm(owner, asked.character))
        return answer.fail(link::Errc::unavailable, not_yet().message, ask_again);
    auto const found = std::make_shared<msg::ClientDataReply>();
    // Its character's come behind the account's, from the base of its realm.
    auto const then = [self = shared_from_this(), found, owner, asked, answer, of_character](Bases::Status const& status) {
        if (!status)
            return self->refuse(answer, status.error());
        if (!of_character)
            return (void)answer.reply(*found);
        auto const its = std::make_shared<ClientSlots>();
        self->m_bases.look(
            owner.realm,
            [its, owner, asked](store::Database& on) -> Bases::Status {
                auto slots = character_slots(on, owner.realm, owner.account, asked.character, asked.character_slots, asked.with_data);
                if (!slots)
                    return cm::unexpected(slots.error());
                *its = std::move(*slots);
                return {};
            },
            [self, found, its, answer](Bases::Status const& looked) {
                if (!looked)
                    return self->refuse(answer, looked.error());
                std::ranges::move(*its, std::back_inserter(found->entries));
                (void)answer.reply(*found);
            });
    };
    if (asked.account_slots == 0)
        return then({});
    m_bases.glance_common(
        [found, owner, asked](store::Database& on) -> Bases::Status {
            auto slots = account_slots(on, account_of(owner), asked.account_slots, asked.with_data);
            if (!slots)
                return cm::unexpected(slots.error());
            found->entries = std::move(*slots);
            return {};
        },
        then);
}

void Kept::read_tutorials(KeptOwner const& owner, msg::TutorialsGet const& /*asked*/, link::Responder<msg::TutorialsGet> const& answer)
{
    auto const found = std::make_shared<msg::TutorialsReply>();
    m_bases.glance_common(
        [found, owner](store::Database& on) -> Bases::Status {
            auto seen = tutorials_of(on, account_of(owner));
            if (!seen)
                return cm::unexpected(seen.error());
            found->bits = std::move(*seen);
            return {};
        },
        [self = shared_from_this(), found, answer](Bases::Status const& status) {
            if (!status)
                return self->refuse(answer, status.error());
            (void)answer.reply(*found);
        });
}

void Kept::write(KeptOwner const& owner, msg::ClientDataSet const& asked, Done done)
{
    if (asked.character == 0)
        return m_bases.change_common([owner, asked](store::Database& on) { return write_account_slot(on, account_of(owner), asked); },
            [done = std::move(done)](Bases::Status const& status) { done(status.transform([] { return true; })); });
    if (names_no_realm(owner, asked.character))
        return done(cm::unexpected(store::Error{.kind = store::ErrorKind::busy, .message = not_yet().message}));
    auto const own = std::make_shared<bool>(false);
    m_bases.change(
        owner.realm,
        [owner, asked, own](store::Database& on) -> Bases::Status {
            auto const written = write_character_slot(on, owner.realm, owner.account, asked);
            if (!written)
                return cm::unexpected(written.error());
            *own = *written;
            return {};
        },
        [done = std::move(done), own](Bases::Status const& status) { done(status.transform([&] { return *own; })); });
}

void Kept::write_seen(KeptOwner const& owner, msg::TutorialsSet const& asked, Done done)
{
    m_bases.change_common([owner, bits = asked.bits](store::Database& on) { return write_tutorials(on, account_of(owner), bits); },
        [done = std::move(done)](Bases::Status const& status) { done(status.transform([] { return true; })); });
}

} // namespace cm::vault
