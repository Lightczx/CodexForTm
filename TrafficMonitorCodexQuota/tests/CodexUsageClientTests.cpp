#include "CodexUsageClient.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace {

bool Check(bool condition, const char* message) {
    if (!condition) {
        std::fputs(message, stderr);
        std::fputc('\n', stderr);
        return false;
    }
    return true;
}

}  // namespace

int main() {
    using codex_quota::CodexUsageClient;

    if (!Check(
        CodexUsageClient::BuildUsageUrlForTesting(L"https://chatgpt.com/backend-api/") ==
        L"https://chatgpt.com/backend-api/wham/usage",
        "ChatGPT usage URL was not constructed correctly")) {
        return 1;
    }
    if (!Check(
        CodexUsageClient::BuildUsageUrlForTesting(L"https://gateway.example") ==
        L"https://gateway.example/api/codex/usage",
        "Codex API usage URL was not constructed correctly")) {
        return 1;
    }
    if (!Check(
        CodexUsageClient::BuildResetCreditDetailsUrlForTesting(L"https://chatgpt.com/backend-api/") ==
        L"https://chatgpt.com/backend-api/wham/rate-limit-reset-credits",
        "ChatGPT reset-credit details URL was not constructed correctly") ||
        !Check(
            CodexUsageClient::BuildResetCreditDetailsUrlForTesting(L"https://gateway.example") ==
            L"https://gateway.example/api/codex/rate-limit-reset-credits",
            "Codex API reset-credit details URL was not constructed correctly")) {
        return 1;
    }

    const auto snapshot = CodexUsageClient::ParseResponseForTesting(R"JSON(
        {
          "plan_type": "pro",
          "rate_limit": {
            "allowed": true,
            "limit_reached": false,
            "primary_window": {
              "used_percent": 42.5,
              "limit_window_seconds": 18000,
              "reset_at": 1762147153
            },
            "secondary_window": {
              "used_percent": 5,
              "limit_window_seconds": 604800,
              "reset_at": 1762650589
            }
          },
          "rate_limit_reset_credits": { "available_count": 3 },
          "additional_rate_limits": [{ "unused": true }]
        }
    )JSON");

    if (!Check(snapshot.ok, "Valid usage payload did not parse") ||
        !Check(snapshot.plan_type == "pro", "Plan type did not parse") ||
        !Check(snapshot.allowed, "Allowed state did not parse") ||
        !Check(!snapshot.limit_reached, "Limit reached state did not parse") ||
        !Check(snapshot.primary_window.has_value(), "Primary window was not parsed") ||
        !Check(std::abs(*snapshot.primary_window->used_percent - 42.5) < 0.001,
               "Primary percentage did not parse") ||
        !Check(*snapshot.primary_window->window_seconds == 18000,
               "Primary duration did not parse") ||
        !Check(snapshot.secondary_window.has_value(), "Secondary window was not parsed") ||
        !Check(*snapshot.secondary_window->reset_at == 1762650589,
               "Secondary reset timestamp did not parse") ||
        !Check(snapshot.reset_credit_count == 3, "Reset credit count did not parse")) {
        return 1;
    }

    const auto* weekly_window = CodexUsageClient::FindWeeklyWindow(snapshot);
    if (!Check(
            weekly_window == &*snapshot.secondary_window &&
                weekly_window->reset_at == 1762650589,
            "Weekly window should be the 7-day secondary window")) {
        return 1;
    }

    const auto details = CodexUsageClient::ParseResetCreditDetailsForTesting(R"JSON(
        {
          "available_count": 2,
          "total_earned_count": 5,
          "history_enabled": true,
          "immediate_reset_purchase_eligible": false,
          "credits": [
            {
              "id": "not-displayed",
              "reset_type": "codexRateLimits",
              "status": "available",
              "granted_at": "2026-08-30T10:00:00Z",
              "expires_at": "2026-09-30T10:00:00Z",
              "redeem_started_at": null,
              "redeemed_at": null,
              "is_supported_by_plan": true,
              "profile_user_id": "not-displayed"
            }
          ]
        }
    )JSON");
    if (!Check(details.has_value(), "Reset credit details did not parse") ||
        !Check(details->available_count == 2, "Detailed available count did not parse") ||
        !Check(details->total_earned_count == 5, "Detailed earned count did not parse") ||
        !Check(details->history_enabled == true, "Credit history flag did not parse") ||
        !Check(
            details->immediate_reset_purchase_eligible == false,
            "Immediate reset purchase flag did not parse") ||
        !Check(details->credits.size() == 1, "Reset credit detail row did not parse") ||
        !Check(details->credits[0].status == "available", "Credit status did not parse") ||
        !Check(
            details->credits[0].granted_at == std::optional<std::string>{"2026-08-30T10:00:00Z"},
            "Credit granted timestamp did not parse") ||
        !Check(
            details->credits[0].is_supported_by_plan == true,
            "Credit plan-support flag did not parse")) {
        return 1;
    }

    const auto no_limit = CodexUsageClient::ParseResponseForTesting(R"JSON({"plan_type":"pro"})JSON");
    if (!Check(!no_limit.ok, "Missing rate limit should fail parsing") ||
        !Check(!no_limit.error.empty(), "Missing rate limit should return a diagnostic")) {
        return 1;
    }

    const auto null_secondary = CodexUsageClient::ParseResponseForTesting(R"JSON(
        {"rate_limit":{"primary_window":{"used_percent":0},"secondary_window":null}}
    )JSON");
    if (!Check(null_secondary.ok, "Null secondary payload did not parse") ||
        !Check(!null_secondary.secondary_window.has_value(), "Null secondary window was not handled") ||
        !Check(
            CodexUsageClient::FindWeeklyWindow(null_secondary) == nullptr,
            "A response without a weekly window should report none")) {
        return 1;
    }

    const auto weekly_primary = CodexUsageClient::ParseResponseForTesting(R"JSON(
        {"rate_limit":{
          "primary_window":{"used_percent":10,"limit_window_seconds":604800,"reset_at":1762650589},
          "secondary_window":{"used_percent":20,"limit_window_seconds":18000,"reset_at":1762147153}}}
    )JSON");
    if (!Check(
            CodexUsageClient::FindWeeklyWindow(weekly_primary) == &*weekly_primary.primary_window,
            "Weekly window should be found by window length, not by position")) {
        return 1;
    }

    return 0;
}
