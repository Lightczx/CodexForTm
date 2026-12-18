#include "CodexUsageClient.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace codex_quota {
namespace {

constexpr std::size_t kMaxConfigBytes = 1024 * 1024;
constexpr std::size_t kMaxResponseBytes = 1024 * 1024;

struct JsonSpan {
    std::size_t begin{};
    std::size_t end{};
    char kind{};
};

void SkipWhitespace(std::string_view text, std::size_t& position) {
    while (position < text.size() &&
           (text[position] == ' ' || text[position] == '\t' ||
            text[position] == '\r' || text[position] == '\n')) {
        ++position;
    }
}

bool ParseJsonString(std::string_view text, std::size_t& position, std::string* output) {
    if (position >= text.size() || text[position] != '"') {
        return false;
    }

    ++position;
    if (output != nullptr) {
        output->clear();
    }

    while (position < text.size()) {
        const char current = text[position++];
        if (current == '"') {
            return true;
        }
        if (static_cast<unsigned char>(current) < 0x20) {
            return false;
        }
        if (current != '\\') {
            if (output != nullptr) {
                output->push_back(current);
            }
            continue;
        }

        if (position >= text.size()) {
            return false;
        }
        const char escaped = text[position++];
        char decoded = '\0';
        switch (escaped) {
        case '"':
        case '\\':
        case '/':
            decoded = escaped;
            break;
        case 'b':
            decoded = '\b';
            break;
        case 'f':
            decoded = '\f';
            break;
        case 'n':
            decoded = '\n';
            break;
        case 'r':
            decoded = '\r';
            break;
        case 't':
            decoded = '\t';
            break;
        case 'u':
            if (position + 4 > text.size()) {
                return false;
            }
            for (int index = 0; index < 4; ++index) {
                const char hex = text[position++];
                if (!((hex >= '0' && hex <= '9') ||
                      (hex >= 'a' && hex <= 'f') ||
                      (hex >= 'A' && hex <= 'F'))) {
                    return false;
                }
            }
            // The fields this plugin reads are ASCII. Keep a valid placeholder for
            // uncommon escaped Unicode rather than treating a valid JSON document as invalid.
            decoded = '?';
            break;
        default:
            return false;
        }
        if (output != nullptr) {
            output->push_back(decoded);
        }
    }
    return false;
}

bool ConsumeLiteral(std::string_view text, std::size_t& position, std::string_view literal) {
    if (text.substr(position, literal.size()) != literal) {
        return false;
    }
    position += literal.size();
    return true;
}

bool SkipJsonValue(std::string_view text, std::size_t& position, int depth);

bool SkipJsonArray(std::string_view text, std::size_t& position, int depth) {
    if (depth > 64 || position >= text.size() || text[position] != '[') {
        return false;
    }
    ++position;
    SkipWhitespace(text, position);
    if (position < text.size() && text[position] == ']') {
        ++position;
        return true;
    }

    while (position < text.size()) {
        if (!SkipJsonValue(text, position, depth + 1)) {
            return false;
        }
        SkipWhitespace(text, position);
        if (position < text.size() && text[position] == ']') {
            ++position;
            return true;
        }
        if (position >= text.size() || text[position] != ',') {
            return false;
        }
        ++position;
        SkipWhitespace(text, position);
    }
    return false;
}

bool SkipJsonObject(std::string_view text, std::size_t& position, int depth) {
    if (depth > 64 || position >= text.size() || text[position] != '{') {
        return false;
    }
    ++position;
    SkipWhitespace(text, position);
    if (position < text.size() && text[position] == '}') {
        ++position;
        return true;
    }

    while (position < text.size()) {
        if (!ParseJsonString(text, position, nullptr)) {
            return false;
        }
        SkipWhitespace(text, position);
        if (position >= text.size() || text[position] != ':') {
            return false;
        }
        ++position;
        if (!SkipJsonValue(text, position, depth + 1)) {
            return false;
        }
        SkipWhitespace(text, position);
        if (position < text.size() && text[position] == '}') {
            ++position;
            return true;
        }
        if (position >= text.size() || text[position] != ',') {
            return false;
        }
        ++position;
        SkipWhitespace(text, position);
    }
    return false;
}

bool SkipJsonNumber(std::string_view text, std::size_t& position) {
    const std::size_t start = position;
    if (position < text.size() && text[position] == '-') {
        ++position;
    }
    if (position >= text.size()) {
        return false;
    }
    if (text[position] == '0') {
        ++position;
    } else {
        if (text[position] < '1' || text[position] > '9') {
            return false;
        }
        while (position < text.size() && text[position] >= '0' && text[position] <= '9') {
            ++position;
        }
    }
    if (position < text.size() && text[position] == '.') {
        ++position;
        const std::size_t fraction_start = position;
        while (position < text.size() && text[position] >= '0' && text[position] <= '9') {
            ++position;
        }
        if (fraction_start == position) {
            return false;
        }
    }
    if (position < text.size() && (text[position] == 'e' || text[position] == 'E')) {
        ++position;
        if (position < text.size() && (text[position] == '+' || text[position] == '-')) {
            ++position;
        }
        const std::size_t exponent_start = position;
        while (position < text.size() && text[position] >= '0' && text[position] <= '9') {
            ++position;
        }
        if (exponent_start == position) {
            return false;
        }
    }
    return position > start;
}

bool SkipJsonValue(std::string_view text, std::size_t& position, int depth) {
    SkipWhitespace(text, position);
    if (position >= text.size()) {
        return false;
    }

    switch (text[position]) {
    case '"':
        return ParseJsonString(text, position, nullptr);
    case '{':
        return SkipJsonObject(text, position, depth);
    case '[':
        return SkipJsonArray(text, position, depth);
    case 't':
        return ConsumeLiteral(text, position, "true");
    case 'f':
        return ConsumeLiteral(text, position, "false");
    case 'n':
        return ConsumeLiteral(text, position, "null");
    default:
        return SkipJsonNumber(text, position);
    }
}

std::optional<JsonSpan> ParseRootObject(std::string_view text) {
    std::size_t position = 0;
    SkipWhitespace(text, position);
    if (position >= text.size() || text[position] != '{') {
        return std::nullopt;
    }

    const std::size_t begin = position;
    if (!SkipJsonValue(text, position, 0)) {
        return std::nullopt;
    }
    SkipWhitespace(text, position);
    if (position != text.size()) {
        return std::nullopt;
    }
    return JsonSpan{begin, position, '{'};
}

std::optional<JsonSpan> FindObjectMember(
    std::string_view text,
    const JsonSpan& object,
    std::string_view expected_key) {
    if (object.kind != '{' || object.begin >= text.size() || text[object.begin] != '{') {
        return std::nullopt;
    }

    std::size_t position = object.begin + 1;
    SkipWhitespace(text, position);
    if (position < object.end && text[position] == '}') {
        return std::nullopt;
    }

    while (position < object.end) {
        std::string key;
        if (!ParseJsonString(text, position, &key)) {
            return std::nullopt;
        }
        SkipWhitespace(text, position);
        if (position >= object.end || text[position] != ':') {
            return std::nullopt;
        }
        ++position;
        SkipWhitespace(text, position);
        if (position >= object.end) {
            return std::nullopt;
        }

        const std::size_t value_begin = position;
        const char kind = text[position];
        if (!SkipJsonValue(text, position, 0)) {
            return std::nullopt;
        }
        const JsonSpan value{value_begin, position, kind};
        if (key == expected_key) {
            return value;
        }

        SkipWhitespace(text, position);
        if (position < object.end && text[position] == '}') {
            return std::nullopt;
        }
        if (position >= object.end || text[position] != ',') {
            return std::nullopt;
        }
        ++position;
        SkipWhitespace(text, position);
    }
    return std::nullopt;
}

std::optional<std::string> GetJsonString(std::string_view text, const JsonSpan& value) {
    if (value.kind != '"') {
        return std::nullopt;
    }
    std::size_t position = value.begin;
    std::string result;
    if (!ParseJsonString(text, position, &result) || position != value.end) {
        return std::nullopt;
    }
    return result;
}

std::optional<double> GetJsonNumber(std::string_view text, const JsonSpan& value) {
    if (value.kind == '"' || value.kind == '{' || value.kind == '[' || value.kind == 't' ||
        value.kind == 'f' || value.kind == 'n') {
        return std::nullopt;
    }
    const std::string number(text.substr(value.begin, value.end - value.begin));
    char* parsed_end = nullptr;
    errno = 0;
    const double parsed = std::strtod(number.c_str(), &parsed_end);
    if (errno == ERANGE || parsed_end == nullptr || *parsed_end != '\0' || !std::isfinite(parsed)) {
        return std::nullopt;
    }
    return parsed;
}

std::optional<std::int64_t> GetJsonInt64(std::string_view text, const JsonSpan& value) {
    const auto number = GetJsonNumber(text, value);
    if (!number.has_value() || std::floor(*number) != *number ||
        *number < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
        *number > static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(*number);
}

std::optional<bool> GetJsonBool(std::string_view text, const JsonSpan& value) {
    if (text.substr(value.begin, value.end - value.begin) == "true") {
        return true;
    }
    if (text.substr(value.begin, value.end - value.begin) == "false") {
        return false;
    }
    return std::nullopt;
}

std::optional<JsonSpan> GetJsonObjectMember(
    std::string_view text,
    const JsonSpan& object,
    std::string_view key) {
    const auto member = FindObjectMember(text, object, key);
    if (!member.has_value() || member->kind != '{') {
        return std::nullopt;
    }
    return member;
}

std::optional<std::vector<JsonSpan>> GetJsonArrayElements(std::string_view text, const JsonSpan& array) {
    if (array.kind != '[' || array.begin >= text.size() || text[array.begin] != '[') {
        return std::nullopt;
    }

    std::size_t position = array.begin + 1;
    SkipWhitespace(text, position);
    std::vector<JsonSpan> elements;
    if (position < array.end && text[position] == ']') {
        return elements;
    }

    while (position < array.end) {
        const std::size_t begin = position;
        const char kind = text[position];
        if (!SkipJsonValue(text, position, 0)) {
            return std::nullopt;
        }
        elements.push_back(JsonSpan{begin, position, kind});
        SkipWhitespace(text, position);
        if (position < array.end && text[position] == ']') {
            return elements;
        }
        if (position >= array.end || text[position] != ',') {
            return std::nullopt;
        }
        ++position;
        SkipWhitespace(text, position);
    }
    return std::nullopt;
}

std::optional<JsonSpan> GetJsonArrayMember(
    std::string_view text,
    const JsonSpan& object,
    std::string_view key) {
    const auto member = FindObjectMember(text, object, key);
    if (!member.has_value() || member->kind != '[') {
        return std::nullopt;
    }
    return member;
}

std::optional<RateLimitWindow> ParseRateLimitWindow(
    std::string_view text,
    const JsonSpan& parent,
    std::string_view field_name) {
    const auto object = GetJsonObjectMember(text, parent, field_name);
    if (!object.has_value()) {
        return std::nullopt;
    }

    RateLimitWindow result;
    if (const auto used = FindObjectMember(text, *object, "used_percent")) {
        result.used_percent = GetJsonNumber(text, *used);
    }
    if (const auto duration = FindObjectMember(text, *object, "limit_window_seconds")) {
        result.window_seconds = GetJsonInt64(text, *duration);
    }
    if (const auto reset_at = FindObjectMember(text, *object, "reset_at")) {
        result.reset_at = GetJsonInt64(text, *reset_at);
    }
    return result;
}

UsageSnapshot ParseUsageResponse(std::string_view response) {
    UsageSnapshot snapshot;
    const auto root = ParseRootObject(response);
    if (!root.has_value()) {
        snapshot.error = L"额度响应格式无效";
        return snapshot;
    }

    if (const auto plan = FindObjectMember(response, *root, "plan_type")) {
        if (const auto parsed = GetJsonString(response, *plan)) {
            snapshot.plan_type = *parsed;
        }
    }

    const auto rate_limit = GetJsonObjectMember(response, *root, "rate_limit");
    if (!rate_limit.has_value()) {
        snapshot.error = L"额度响应未包含限额数据";
        return snapshot;
    }

    if (const auto allowed = FindObjectMember(response, *rate_limit, "allowed")) {
        snapshot.allowed = GetJsonBool(response, *allowed).value_or(true);
    }
    if (const auto reached = FindObjectMember(response, *rate_limit, "limit_reached")) {
        snapshot.limit_reached = GetJsonBool(response, *reached).value_or(false);
    }
    snapshot.primary_window = ParseRateLimitWindow(response, *rate_limit, "primary_window");
    snapshot.secondary_window = ParseRateLimitWindow(response, *rate_limit, "secondary_window");

    if (const auto reset_credits = GetJsonObjectMember(response, *root, "rate_limit_reset_credits")) {
        if (const auto count = FindObjectMember(response, *reset_credits, "available_count")) {
            if (const auto number = GetJsonInt64(response, *count);
                number.has_value() && *number >= 0 &&
                *number <= static_cast<std::int64_t>(std::numeric_limits<int>::max())) {
                snapshot.reset_credit_count = static_cast<int>(*number);
            }
        }
    }

    snapshot.ok = true;
    return snapshot;
}

std::optional<int> GetNonnegativeInt(
    std::string_view text,
    const JsonSpan& object,
    std::string_view key) {
    const auto value = FindObjectMember(text, object, key);
    if (!value.has_value()) {
        return std::nullopt;
    }
    const auto number = GetJsonInt64(text, *value);
    if (!number.has_value() || *number < 0 ||
        *number > static_cast<std::int64_t>(std::numeric_limits<int>::max())) {
        return std::nullopt;
    }
    return static_cast<int>(*number);
}

std::optional<ResetCreditDetail> ParseResetCreditDetail(
    std::string_view response,
    const JsonSpan& object) {
    if (object.kind != '{') {
        return std::nullopt;
    }

    ResetCreditDetail detail;
    if (const auto value = FindObjectMember(response, object, "reset_type")) {
        detail.reset_type = GetJsonString(response, *value).value_or("");
    }
    if (const auto value = FindObjectMember(response, object, "status")) {
        detail.status = GetJsonString(response, *value).value_or("");
    }
    if (const auto value = FindObjectMember(response, object, "granted_at")) {
        detail.granted_at = GetJsonString(response, *value);
    }
    if (const auto value = FindObjectMember(response, object, "expires_at")) {
        detail.expires_at = GetJsonString(response, *value);
    }
    if (const auto value = FindObjectMember(response, object, "redeem_started_at")) {
        detail.redeem_started_at = GetJsonString(response, *value);
    }
    if (const auto value = FindObjectMember(response, object, "redeemed_at")) {
        detail.redeemed_at = GetJsonString(response, *value);
    }
    if (const auto value = FindObjectMember(response, object, "is_supported_by_plan")) {
        detail.is_supported_by_plan = GetJsonBool(response, *value);
    }
    return detail;
}

std::optional<ResetCreditDetails> ParseResetCreditDetailsResponse(std::string_view response) {
    const auto root = ParseRootObject(response);
    if (!root.has_value()) {
        return std::nullopt;
    }

    const auto credits = GetJsonArrayMember(response, *root, "credits");
    if (!credits.has_value()) {
        return std::nullopt;
    }

    const auto elements = GetJsonArrayElements(response, *credits);
    if (!elements.has_value()) {
        return std::nullopt;
    }

    ResetCreditDetails details;
    details.available_count = GetNonnegativeInt(response, *root, "available_count");
    details.total_earned_count = GetNonnegativeInt(response, *root, "total_earned_count");
    if (const auto value = FindObjectMember(response, *root, "history_enabled")) {
        details.history_enabled = GetJsonBool(response, *value);
    }
    if (const auto value = FindObjectMember(response, *root, "immediate_reset_purchase_eligible")) {
        details.immediate_reset_purchase_eligible = GetJsonBool(response, *value);
    }

    details.credits.reserve(elements->size());
    for (const JsonSpan& element : *elements) {
        const auto credit = ParseResetCreditDetail(response, element);
        if (!credit.has_value()) {
            return std::nullopt;
        }
        details.credits.push_back(*credit);
    }
    return details;
}

std::wstring Utf8ToWide(std::string_view value) {
    if (value.empty()) {
        return {};
    }
    const int required = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (required <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(required), L'\0');
    if (MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            value.data(),
            static_cast<int>(value.size()),
            result.data(),
            required) <= 0) {
        return {};
    }
    return result;
}

bool ReadUtf8File(const std::filesystem::path& path, std::string& contents) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 0 || static_cast<std::uintmax_t>(length) > kMaxConfigBytes) {
        return false;
    }
    input.seekg(0, std::ios::beg);
    contents.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    if (contents.size() >= 3 &&
        static_cast<unsigned char>(contents[0]) == 0xEF &&
        static_cast<unsigned char>(contents[1]) == 0xBB &&
        static_cast<unsigned char>(contents[2]) == 0xBF) {
        contents.erase(0, 3);
    }
    return input.good() || input.eof();
}

std::wstring GetEnvironmentValue(const wchar_t* name) {
    const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0) {
        return {};
    }
    std::wstring value(static_cast<std::size_t>(required), L'\0');
    const DWORD copied = GetEnvironmentVariableW(name, value.data(), required);
    if (copied == 0 || copied >= required) {
        return {};
    }
    value.resize(copied);
    return value;
}

std::filesystem::path GetCodexHome() {
    const std::wstring configured_home = GetEnvironmentValue(L"CODEX_HOME");
    if (!configured_home.empty()) {
        return configured_home;
    }
    const std::wstring user_profile = GetEnvironmentValue(L"USERPROFILE");
    if (!user_profile.empty()) {
        return std::filesystem::path(user_profile) / L".codex";
    }
    return {};
}

std::string TrimAscii(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::optional<std::string> ReadTomlString(std::string_view contents, std::string_view key) {
    std::size_t line_start = 0;
    while (line_start <= contents.size()) {
        const std::size_t line_end = contents.find('\n', line_start);
        std::string line(contents.substr(
            line_start,
            line_end == std::string_view::npos ? std::string_view::npos : line_end - line_start));
        line = TrimAscii(std::move(line));
        const std::size_t equals = line.find('=');
        if (equals != std::string::npos && TrimAscii(line.substr(0, equals)) == key) {
            const std::string value = TrimAscii(line.substr(equals + 1));
            if (value.size() >= 2 &&
                ((value.front() == '"' && value.back() == '"') ||
                 (value.front() == '\'' && value.back() == '\''))) {
                return value.substr(1, value.size() - 2);
            }
        }
        if (line_end == std::string_view::npos) {
            break;
        }
        line_start = line_end + 1;
    }
    return std::nullopt;
}

std::wstring TrimTrailingSlashes(std::wstring value) {
    while (!value.empty() && value.back() == L'/') {
        value.pop_back();
    }
    return value;
}

bool ContainsCaseInsensitive(std::wstring_view value, std::wstring_view needle) {
    if (needle.empty() || value.size() < needle.size()) {
        return needle.empty();
    }
    for (std::size_t start = 0; start <= value.size() - needle.size(); ++start) {
        bool matches = true;
        for (std::size_t index = 0; index < needle.size(); ++index) {
            if (std::towlower(value[start + index]) != std::towlower(needle[index])) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

std::wstring BuildUsageUrl(const std::wstring& base_url) {
    const std::wstring normalized = TrimTrailingSlashes(base_url);
    if (normalized.empty()) {
        return {};
    }
    if (ContainsCaseInsensitive(normalized, L"/backend-api")) {
        return normalized + L"/wham/usage";
    }
    return normalized + L"/api/codex/usage";
}

std::wstring BuildResetCreditDetailsUrl(const std::wstring& base_url) {
    const std::wstring normalized = TrimTrailingSlashes(base_url);
    if (normalized.empty()) {
        return {};
    }
    if (ContainsCaseInsensitive(normalized, L"/backend-api")) {
        return normalized + L"/wham/rate-limit-reset-credits";
    }
    return normalized + L"/api/codex/rate-limit-reset-credits";
}

class InternetHandle {
public:
    explicit InternetHandle(HINTERNET handle = nullptr) : handle_(handle) {}
    ~InternetHandle() {
        if (handle_ != nullptr) {
            WinHttpCloseHandle(handle_);
        }
    }

    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;

    InternetHandle(InternetHandle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    InternetHandle& operator=(InternetHandle&& other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                WinHttpCloseHandle(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    HINTERNET get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    HINTERNET handle_;
};

std::wstring WinHttpError(const wchar_t* operation) {
    return std::wstring(operation) + L" 失败（WinHTTP 错误 " + std::to_wstring(GetLastError()) + L"）";
}

bool IsHttpsUrl(const std::wstring& url, URL_COMPONENTS& components) {
    components = {};
    components.dwStructSize = sizeof(components);
    components.dwSchemeLength = static_cast<DWORD>(-1);
    components.dwHostNameLength = static_cast<DWORD>(-1);
    components.dwUrlPathLength = static_cast<DWORD>(-1);
    components.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &components)) {
        return false;
    }
    const std::wstring scheme(components.lpszScheme, components.dwSchemeLength);
    return ContainsCaseInsensitive(scheme, L"https") && scheme.size() == 5;
}

bool HttpGet(
    const std::wstring& url,
    const std::wstring& access_token,
    const std::wstring& account_id,
    std::string& response,
    DWORD& status,
    std::wstring& error) {
    URL_COMPONENTS components{};
    if (!IsHttpsUrl(url, components)) {
        error = L"Codex 额度接口地址必须使用 HTTPS";
        return false;
    }

    const std::wstring host(components.lpszHostName, components.dwHostNameLength);
    std::wstring path(components.lpszUrlPath, components.dwUrlPathLength);
    if (components.lpszExtraInfo != nullptr && components.dwExtraInfoLength != 0) {
        path.append(components.lpszExtraInfo, components.dwExtraInfoLength);
    }
    if (path.empty()) {
        path = L"/";
    }

    InternetHandle session(WinHttpOpen(
        L"TrafficMonitorCodexQuota/0.1",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!session) {
        error = WinHttpError(L"WinHttpOpen");
        return false;
    }
    WinHttpSetTimeouts(session.get(), 3000, 3000, 3000, 3000);

    InternetHandle connection(WinHttpConnect(session.get(), host.c_str(), components.nPort, 0));
    if (!connection) {
        error = WinHttpError(L"WinHttpConnect");
        return false;
    }

    InternetHandle request(WinHttpOpenRequest(
        connection.get(),
        L"GET",
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE));
    if (!request) {
        error = WinHttpError(L"WinHttpOpenRequest");
        return false;
    }

    std::wstring headers = L"Accept: application/json\r\nAuthorization: Bearer ";
    headers += access_token;
    headers += L"\r\n";
    if (!account_id.empty()) {
        headers += L"ChatGPT-Account-Id: ";
        headers += account_id;
        headers += L"\r\n";
    }

    if (!WinHttpSendRequest(
            request.get(),
            headers.c_str(),
            static_cast<DWORD>(headers.size()),
            WINHTTP_NO_REQUEST_DATA,
            0,
            0,
            0)) {
        error = WinHttpError(L"WinHttpSendRequest");
        return false;
    }
    if (!WinHttpReceiveResponse(request.get(), nullptr)) {
        error = WinHttpError(L"WinHttpReceiveResponse");
        return false;
    }

    DWORD status_size = sizeof(status);
    if (!WinHttpQueryHeaders(
            request.get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status,
            &status_size,
            WINHTTP_NO_HEADER_INDEX)) {
        error = WinHttpError(L"WinHttpQueryHeaders");
        return false;
    }

    response.clear();
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            error = WinHttpError(L"WinHttpQueryDataAvailable");
            return false;
        }
        if (available == 0) {
            break;
        }
        if (response.size() + available > kMaxResponseBytes) {
            error = L"额度响应过大";
            return false;
        }
        const std::size_t start = response.size();
        response.resize(start + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), response.data() + start, available, &read)) {
            error = WinHttpError(L"WinHttpReadData");
            return false;
        }
        response.resize(start + read);
    }
    return true;
}

}  // namespace

UsageSnapshot CodexUsageClient::Fetch() const {
    const std::filesystem::path codex_home = GetCodexHome();
    if (codex_home.empty()) {
        UsageSnapshot snapshot;
        snapshot.error = L"无法定位 CODEX_HOME 或 USERPROFILE";
        return snapshot;
    }

    std::string auth_contents;
    if (!ReadUtf8File(codex_home / L"auth.json", auth_contents)) {
        UsageSnapshot snapshot;
        snapshot.error = L"无法读取本机 Codex 认证文件";
        return snapshot;
    }

    const auto auth_root = ParseRootObject(auth_contents);
    if (!auth_root.has_value()) {
        UsageSnapshot snapshot;
        snapshot.error = L"本机 Codex 认证文件无效";
        return snapshot;
    }

    const auto auth_mode = FindObjectMember(auth_contents, *auth_root, "auth_mode");
    if (!auth_mode.has_value() || GetJsonString(auth_contents, *auth_mode) != std::optional<std::string>{"chatgpt"}) {
        UsageSnapshot snapshot;
        snapshot.error = L"请使用 ChatGPT 账号登录 Codex";
        return snapshot;
    }

    const auto tokens = GetJsonObjectMember(auth_contents, *auth_root, "tokens");
    if (!tokens.has_value()) {
        UsageSnapshot snapshot;
        snapshot.error = L"本机 Codex 认证文件中没有 ChatGPT 凭据";
        return snapshot;
    }
    const auto token_member = FindObjectMember(auth_contents, *tokens, "access_token");
    if (!token_member.has_value()) {
        UsageSnapshot snapshot;
        snapshot.error = L"本机 Codex 认证文件中没有访问令牌";
        return snapshot;
    }
    const auto access_token = GetJsonString(auth_contents, *token_member);
    if (!access_token.has_value() || access_token->empty()) {
        UsageSnapshot snapshot;
        snapshot.error = L"本机 Codex 访问令牌无效";
        return snapshot;
    }

    std::wstring account_id;
    if (const auto account_member = FindObjectMember(auth_contents, *tokens, "account_id")) {
        account_id = Utf8ToWide(GetJsonString(auth_contents, *account_member).value_or(""));
    }

    std::wstring base_url = L"https://chatgpt.com/backend-api";
    std::string config_contents;
    if (ReadUtf8File(codex_home / L"config.toml", config_contents)) {
        if (const auto configured = ReadTomlString(config_contents, "chatgpt_base_url")) {
            const std::wstring parsed = Utf8ToWide(*configured);
            if (!parsed.empty()) {
                base_url = parsed;
            }
        }
    }

    const std::wstring usage_url = BuildUsageUrl(base_url);
    const std::wstring reset_credit_details_url = BuildResetCreditDetailsUrl(base_url);
    if (usage_url.empty() || reset_credit_details_url.empty()) {
        UsageSnapshot snapshot;
        snapshot.error = L"Codex ChatGPT 基础地址为空";
        return snapshot;
    }

    std::string response;
    DWORD status = 0;
    std::wstring error;
    if (!HttpGet(
            usage_url,
            Utf8ToWide(*access_token),
            account_id,
            response,
            status,
            error)) {
        UsageSnapshot snapshot;
        snapshot.error = std::move(error);
        return snapshot;
    }
    if (status != 200) {
        UsageSnapshot snapshot;
        snapshot.error = L"Codex 额度接口返回 HTTP " + std::to_wstring(status);
        return snapshot;
    }
    UsageSnapshot snapshot = ParseUsageResponse(response);
    if (!snapshot.ok) {
        return snapshot;
    }

    std::string details_response;
    DWORD details_status = 0;
    std::wstring details_error;
    if (HttpGet(
            reset_credit_details_url,
            Utf8ToWide(*access_token),
            account_id,
            details_response,
            details_status,
            details_error) &&
        details_status == 200) {
        if (auto details = ParseResetCreditDetailsResponse(details_response)) {
            if (details->available_count.has_value()) {
                snapshot.reset_credit_count = details->available_count;
            }
            snapshot.reset_credit_details = std::move(*details);
        }
    }
    return snapshot;
}

const RateLimitWindow* CodexUsageClient::FindWeeklyWindow(const UsageSnapshot& snapshot) {
    constexpr std::int64_t kDaySeconds = 24 * 60 * 60;
    constexpr std::int64_t kWeekSeconds = 7 * kDaySeconds;
    for (const auto* window : {&snapshot.primary_window, &snapshot.secondary_window}) {
        if (window->has_value() && (*window)->window_seconds.has_value() &&
            std::abs(*(*window)->window_seconds - kWeekSeconds) <= kDaySeconds) {
            return &**window;
        }
    }
    return nullptr;
}

std::wstring CodexUsageClient::BuildUsageUrlForTesting(const std::wstring& base_url) {
    return BuildUsageUrl(base_url);
}

std::wstring CodexUsageClient::BuildResetCreditDetailsUrlForTesting(const std::wstring& base_url) {
    return BuildResetCreditDetailsUrl(base_url);
}

UsageSnapshot CodexUsageClient::ParseResponseForTesting(std::string_view response) {
    return ParseUsageResponse(response);
}

std::optional<ResetCreditDetails> CodexUsageClient::ParseResetCreditDetailsForTesting(
    std::string_view response) {
    return ParseResetCreditDetailsResponse(response);
}

}  // namespace codex_quota
