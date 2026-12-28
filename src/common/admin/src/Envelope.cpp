// SPDX-License-Identifier: MIT
#include <cm/admin/Envelope.h>

#include <boost/json/parse.hpp>
#include <boost/json/parse_options.hpp>
#include <boost/json/serialize.hpp>

#include <format>
#include <limits>
#include <utility>

namespace cm::admin
{

namespace json = boost::json;

namespace
{

// The id as it may be echoed: an integer, or a short string.
bool valid_id(json::value const& id) noexcept
{
    if (id.is_int64())
        return true;
    if (auto const* number = id.if_uint64())
        return *number <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (auto const* text = id.if_string())
        return text->size() <= max_id_size;
    return false;
}

BadRequest bad(json::value id, std::string message)
{
    return BadRequest{std::move(id), make_error(code::bad_request, std::move(message))};
}

cm::expected<json::value, std::string> parse_json(std::string_view line, std::size_t max_size)
{
    if (line.size() > max_size)
        return cm::unexpected(std::format("message over {} bytes", max_size));
    json::parse_options options;
    options.max_depth = max_depth;
    boost::system::error_code ec;
    auto value = json::parse(line, ec, {}, options);
    if (ec)
        return cm::unexpected(std::format("not JSON: {}", ec.message()));
    return value;
}

} // namespace

ApiError make_error(std::string_view code, std::string message)
{
    return ApiError{std::string{code}, std::move(message)};
}

cm::expected<Request, BadRequest> parse_request(std::string_view line)
{
    if (line.size() > max_request_size)
        return cm::unexpected(BadRequest{nullptr,
            make_error(code::too_large, std::format("a request is at most {} bytes", max_request_size))});
    auto parsed = parse_json(line, max_request_size);
    if (!parsed)
        return cm::unexpected(bad(nullptr, std::move(parsed).error()));
    auto* message = parsed->if_object();
    if (message == nullptr)
        return cm::unexpected(bad(nullptr, "a message is a JSON object"));

    Request request;
    auto const* id = message->if_contains("id");
    if (id == nullptr)
        return cm::unexpected(bad(nullptr, "no id"));
    if (!valid_id(*id))
        return cm::unexpected(bad(nullptr, std::format("id: an integer or a string of at most {} bytes", max_id_size)));
    request.id = *id;

    for (auto const& member : *message)
    {
        auto const key = member.key();
        if (key == "id")
            continue;
        if (key == "op")
        {
            auto const* op = member.value().if_string();
            if (op == nullptr)
                return cm::unexpected(bad(request.id, "op: a string"));
            if (*op == "cmd")
                request.op = Op::cmd;
            else if (*op == "sub")
                request.op = Op::sub;
            else if (*op == "unsub")
                request.op = Op::unsub;
            else
                return cm::unexpected(bad(request.id, std::format("op '{}' is not supported by API {} (cmd, sub, "
                                                                  "unsub)",
                                                          std::string_view{*op}, version)));
        }
        else if (key == "sub")
        {
            if (!valid_id(member.value()))
                return cm::unexpected(bad(request.id, "sub: the id of a subscription"));
            request.sub = member.value();
        }
        else if (key == "name")
        {
            auto const* name = member.value().if_string();
            if (name == nullptr || name->empty())
                return cm::unexpected(bad(request.id, "name: a command name such as \"status\""));
            request.name = std::string{std::string_view{*name}};
        }
        else if (key == "args")
        {
            auto const* args = member.value().if_object();
            if (args == nullptr)
                return cm::unexpected(bad(request.id, "args: an object"));
            request.args = *args;
        }
        else
            return cm::unexpected(bad(request.id, std::format("unknown member '{}'", std::string_view{key})));
    }
    if (!message->contains("op"))
        return cm::unexpected(bad(request.id, "no op"));
    if (request.op == Op::unsub)
    {
        if (request.sub.is_null())
            return cm::unexpected(bad(request.id, "unsub: no sub (the id of the subscription to end)"));
        if (!request.name.empty() || !request.args.empty())
            return cm::unexpected(bad(request.id, "unsub: only id and sub"));
        return request;
    }
    if (!request.sub.is_null())
        return cm::unexpected(bad(request.id, "unknown member 'sub'"));
    if (request.name.empty())
        return cm::unexpected(bad(request.id, "no name"));
    return request;
}

std::string encode_request(Request const& request)
{
    json::object message;
    message["op"] = request.op == Op::cmd ? "cmd" : request.op == Op::sub ? "sub" : "unsub";
    message["id"] = request.id;
    if (request.op == Op::unsub)
        message["sub"] = request.sub;
    else
    {
        message["name"] = request.name;
        message["args"] = request.args;
    }
    auto line = json::serialize(message);
    line.push_back('\n');
    return line;
}

std::string encode_event(json::value const& sub, std::string_view name, json::value const& data)
{
    json::object message;
    message["op"] = "event";
    message["sub"] = sub;
    message["name"] = name;
    message["data"] = data;
    auto line = json::serialize(message);
    line.push_back('\n');
    return line;
}

cm::expected<std::variant<Reply, Event>, std::string> parse_message(std::string_view line)
{
    auto parsed = parse_json(line, max_reply_size);
    if (!parsed)
        return cm::unexpected(std::move(parsed).error());
    auto const* message = parsed->if_object();
    auto const* op = message != nullptr ? message->if_contains("op") : nullptr;
    if (op == nullptr || !op->is_string())
        return cm::unexpected(std::string{"a message without its op"});
    if (op->get_string() == "event")
    {
        Event event;
        if (auto const* sub = message->if_contains("sub"))
            event.sub = *sub;
        if (auto const* name = message->if_contains("name"); name != nullptr && name->is_string())
            event.name = std::string{std::string_view{name->get_string()}};
        if (auto const* data = message->if_contains("data"))
            event.data = *data;
        return event;
    }
    auto reply = parse_reply(line);
    if (!reply)
        return cm::unexpected(std::move(reply).error());
    return std::move(*reply);
}

std::string encode_reply(json::value const& id, Result const& result)
{
    json::object message;
    message["op"] = "reply";
    message["id"] = id;
    message["ok"] = result.has_value();
    if (result)
        message["data"] = *result;
    else
        message["error"] = json::object{{"code", result.error().code}, {"message", result.error().message}};
    auto line = json::serialize(message);
    line.push_back('\n');
    return line;
}

cm::expected<Reply, std::string> parse_reply(std::string_view line)
{
    auto parsed = parse_json(line, max_reply_size);
    if (!parsed)
        return cm::unexpected(std::move(parsed).error());
    auto const* message = parsed->if_object();
    if (message == nullptr)
        return cm::unexpected(std::string{"a reply is a JSON object"});
    auto const* op = message->if_contains("op");
    if (op == nullptr || !op->is_string() || op->get_string() != "reply")
        return cm::unexpected(std::string{"not a reply"});
    auto const* ok = message->if_contains("ok");
    if (ok == nullptr || !ok->is_bool())
        return cm::unexpected(std::string{"a reply without ok"});

    Reply reply;
    if (auto const* id = message->if_contains("id"))
        reply.id = *id;
    if (ok->get_bool())
    {
        auto const* data = message->if_contains("data");
        reply.result = data != nullptr ? *data : json::value();
        return reply;
    }
    auto const* error = message->if_contains("error");
    auto const* fields = error != nullptr ? error->if_object() : nullptr;
    if (fields == nullptr)
        return cm::unexpected(std::string{"a failed reply without its error"});
    ApiError out;
    if (auto const* code = fields->if_contains("code"); code != nullptr && code->is_string())
        out.code = std::string{std::string_view{code->get_string()}};
    if (auto const* text = fields->if_contains("message"); text != nullptr && text->is_string())
        out.message = std::string{std::string_view{text->get_string()}};
    reply.result = cm::unexpected(std::move(out));
    return reply;
}

} // namespace cm::admin
