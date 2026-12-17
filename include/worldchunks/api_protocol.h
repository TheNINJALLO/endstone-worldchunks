#pragma once
#include <cstddef>
#include <functional>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace worldchunks::sdk {
using Json = nlohmann::json;
inline constexpr int api_version = 1;
inline constexpr size_t max_request_bytes = 8192;

class Error : public std::runtime_error {
  public:
    std::string code;
    Error(std::string value, const std::string& message) : std::runtime_error(message), code(std::move(value)) {}
};

inline void identifier(const std::string& value, const char* field)
{
    if (value.empty() || value.size() > 64 ||
        value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:-.") !=
            std::string::npos) {
        throw Error("invalid_request", std::string(field) + " requires 1..64 letters, digits, _, :, - or .");
    }
}

inline std::string stringField(const Json& request, const char* name)
{
    if (!request.contains(name) || !request.at(name).is_string()) {
        throw Error("invalid_request", std::string(name) + " must be a string");
    }
    return request.at(name).get<std::string>();
}

inline int integerField(const Json& request, const char* name, int low, int high)
{
    if (!request.contains(name) || !request.at(name).is_number_integer() || request.at(name) < low ||
        request.at(name) > high) {
        throw Error("invalid_request", std::string(name) + " must be an integer in " + std::to_string(low) + ".." +
                                           std::to_string(high));
    }
    return request.at(name).get<int>();
}

inline void validateRequest(const Json& request)
{
    if (!request.is_object()) {
        throw Error("invalid_request", "Request must be an object");
    }
    if (!request.contains("api") || !request.at("api").is_number_integer() || request.at("api") != api_version) {
        throw Error("unsupported_api", "WorldChunks public API requires api=1");
    }
    identifier(stringField(request, "op"), "op");
    if (request.contains("request_id")) {
        identifier(stringField(request, "request_id"), "request_id");
    }
}

template <class Handler> Json respond(std::string_view input, Handler&& handler)
{
    Json response = {{"api", api_version}, {"ok", false}};
    try {
        if (input.size() > max_request_bytes) {
            throw Error("invalid_request", "Request exceeds 8192 bytes");
        }
        const auto request = Json::parse(input);
        validateRequest(request);
        if (request.contains("request_id")) {
            response["request_id"] = request.at("request_id");
        }
        response["result"] = handler(request);
        response["ok"] = true;
    }
    catch (const Error& error) {
        response["error"] = {{"code", error.code}, {"message", error.what()}};
    }
    catch (const Json::exception& error) {
        response["error"] = {{"code", "invalid_request"}, {"message", error.what()}};
    }
    catch (const std::exception& error) {
        response["error"] = {{"code", "native_error"}, {"message", error.what()}};
    }
    return response;
}

inline Json result(const Json& response)
{
    if (!response.is_object() || !response.contains("api") || !response.at("api").is_number_integer() ||
        response.at("api") != api_version || !response.contains("ok") ||
        !response.at("ok").is_boolean()) {
        throw Error("protocol_error", "Invalid WorldChunks public API response");
    }
    if (!response.at("ok").get<bool>()) {
        if (!response.contains("error") || !response.at("error").is_object() ||
            !response.at("error").contains("code") || !response.at("error").at("code").is_string() ||
            !response.at("error").contains("message") || !response.at("error").at("message").is_string()) {
            throw Error("protocol_error", "Invalid WorldChunks error response");
        }
        const auto& error = response.at("error");
        throw Error(stringField(error, "code"), stringField(error, "message"));
    }
    if (!response.contains("result")) throw Error("protocol_error", "Missing WorldChunks result");
    return response.at("result");
}

inline std::string hexEncode(std::string_view input)
{
    if (input.size() > max_request_bytes) {
        throw Error("invalid_request", "Request exceeds 8192 bytes");
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(input.size() * 2);
    for (unsigned char c : input) {
        out.push_back(digits[c >> 4]);
        out.push_back(digits[c & 15]);
    }
    return out;
}

inline std::string hexDecode(std::string_view input)
{
    if (input.size() > max_request_bytes * 2 || input.size() % 2) {
        throw Error("invalid_request", "Invalid API hex payload length");
    }
    auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw Error("invalid_request", "Invalid API hex payload");
    };
    std::string out;
    out.reserve(input.size() / 2);
    for (size_t i = 0; i < input.size(); i += 2) {
        out.push_back(static_cast<char>((digit(input[i]) << 4) | digit(input[i + 1])));
    }
    return out;
}

template <class Handler> Json respondHex(std::string_view input, Handler&& handler)
{
    try { return respond(hexDecode(input), std::forward<Handler>(handler)); }
    catch (const Error& error) {
        return {{"api", api_version}, {"ok", false}, {"error", {{"code", error.code}, {"message", error.what()}}}};
    }
}
} // namespace worldchunks::sdk
