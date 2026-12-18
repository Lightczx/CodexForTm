#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace codex_quota {

struct RateLimitWindow {
    std::optional<double> used_percent;
    std::optional<std::int64_t> window_seconds;
    std::optional<std::int64_t> reset_at;
};

struct ResetCreditDetail {
    std::string reset_type;
    std::string status;
    std::optional<std::string> granted_at;
    std::optional<std::string> expires_at;
    std::optional<std::string> redeem_started_at;
    std::optional<std::string> redeemed_at;
    std::optional<bool> is_supported_by_plan;
};

struct ResetCreditDetails {
    std::optional<int> available_count;
    std::optional<int> total_earned_count;
    std::optional<bool> history_enabled;
    std::optional<bool> immediate_reset_purchase_eligible;
    std::vector<ResetCreditDetail> credits;
};

struct UsageSnapshot {
    bool ok = false;
    bool allowed = true;
    bool limit_reached = false;
    std::string plan_type;
    std::optional<RateLimitWindow> primary_window;
    std::optional<RateLimitWindow> secondary_window;
    std::optional<int> reset_credit_count;
    std::optional<ResetCreditDetails> reset_credit_details;
    std::wstring error;
};

class CodexUsageClient {
public:
    // Reads the current user's Codex configuration and performs one read-only usage request.
    UsageSnapshot Fetch() const;

    // Returns the rate-limit window whose length is one week, or null if the server reported none.
    static const RateLimitWindow* FindWeeklyWindow(const UsageSnapshot& snapshot);

    // Small pure helpers kept public so the response contract can be unit tested without secrets.
    static std::wstring BuildUsageUrlForTesting(const std::wstring& base_url);
    static std::wstring BuildResetCreditDetailsUrlForTesting(const std::wstring& base_url);
    static UsageSnapshot ParseResponseForTesting(std::string_view response);
    static std::optional<ResetCreditDetails> ParseResetCreditDetailsForTesting(std::string_view response);
};

}  // namespace codex_quota
