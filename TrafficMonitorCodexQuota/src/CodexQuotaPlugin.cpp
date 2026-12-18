#include "CodexUsageClient.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4100)
#endif
#include "PluginInterface.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>
#include <mutex>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace {

enum class ItemKind {
    Primary,
    Secondary,
    Reset,
    Credits,
    WeeklyReset,
};

class CodexQuotaPlugin;

class QuotaItem final : public IPluginItem {
public:
    QuotaItem(
        CodexQuotaPlugin& plugin,
        ItemKind kind,
        const wchar_t* name,
        const wchar_t* id,
        const wchar_t* label,
        const wchar_t* sample)
        : plugin_(plugin),
          kind_(kind),
          name_(name),
          id_(id),
          label_(label),
          sample_(sample) {}

    const wchar_t* GetItemName() const override;
    const wchar_t* GetItemId() const override;
    const wchar_t* GetItemLableText() const override;
    const wchar_t* GetItemValueText() const override;
    const wchar_t* GetItemValueSampleText() const override;
    int OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag) override;

private:
    CodexQuotaPlugin& plugin_;
    ItemKind kind_;
    const wchar_t* name_;
    const wchar_t* id_;
    const wchar_t* label_;
    const wchar_t* sample_;
};

std::wstring FormatRemaining(const std::optional<codex_quota::RateLimitWindow>& window) {
    if (!window.has_value() || !window->used_percent.has_value()) {
        return L"--";
    }
    const double remaining = std::clamp(100.0 - *window->used_percent, 0.0, 100.0);
    const double rounded = std::round(remaining);
    if (std::abs(remaining - rounded) < 0.05) {
        return std::to_wstring(static_cast<int>(rounded)) + L"%";
    }
    wchar_t text[16]{};
    swprintf_s(text, L"%.1f%%", remaining);
    return text;
}

std::wstring FormatResetAt(std::int64_t unix_time) {
    const std::time_t value = static_cast<std::time_t>(unix_time);
    std::tm local{};
    if (localtime_s(&local, &value) != 0) {
        return L"--";
    }
    wchar_t text[32]{};
    if (wcsftime(text, std::size(text), L"%Y-%m-%d %H:%M:%S", &local) == 0) {
        return L"--";
    }
    return text;
}

std::optional<std::int64_t> EarliestReset(const codex_quota::UsageSnapshot& snapshot) {
    std::optional<std::int64_t> result;
    for (const auto& window : {snapshot.primary_window, snapshot.secondary_window}) {
        if (window.has_value() && window->reset_at.has_value() &&
            (!result.has_value() || *window->reset_at < *result)) {
            result = *window->reset_at;
        }
    }
    return result;
}

std::wstring ResetDescription(const std::optional<codex_quota::RateLimitWindow>& window) {
    if (!window.has_value() || !window->reset_at.has_value()) {
        return L"未提供";
    }
    return FormatResetAt(*window->reset_at);
}

std::wstring FormatCreditTimestamp(const std::optional<std::string>& value) {
    if (!value.has_value() || value->empty()) {
        return L"未提供";
    }

    std::wstring timestamp(value->begin(), value->end());
    const std::size_t separator = timestamp.find(L'T');
    if (separator != std::wstring::npos) {
        timestamp[separator] = L' ';
    }
    if (!timestamp.empty() && timestamp.back() == L'Z') {
        timestamp.pop_back();
        timestamp += L" UTC";
    }
    return timestamp;
}

std::wstring FormatCreditStatus(std::string_view status) {
    if (status == "available") {
        return L"可用";
    }
    if (status == "redeeming") {
        return L"兑换中";
    }
    if (status == "redeemed") {
        return L"已兑换";
    }
    return L"未知";
}

std::wstring FormatCreditType(std::string_view reset_type) {
    if (reset_type == "codexRateLimits" || reset_type == "codex_rate_limits") {
        return L"Codex 额度";
    }
    return L"额度重置";
}

std::wstring FormatOptionalBoolean(const std::optional<bool>& value) {
    if (!value.has_value()) {
        return L"未提供";
    }
    return *value ? L"是" : L"否";
}

void AppendResetCreditDetails(
    std::wstring& tooltip,
    const std::optional<codex_quota::ResetCreditDetails>& details) {
    tooltip += L"\n重置额度明细：";
    if (!details.has_value()) {
        tooltip += L"未提供";
        return;
    }

    if (details->available_count.has_value()) {
        tooltip += L"\n  可用次数：";
        tooltip += std::to_wstring(*details->available_count);
    }
    if (details->total_earned_count.has_value()) {
        tooltip += L"\n  累计获得：";
        tooltip += std::to_wstring(*details->total_earned_count);
    }
    if (details->history_enabled.has_value()) {
        tooltip += L"\n  可查看历史：";
        tooltip += FormatOptionalBoolean(details->history_enabled);
    }
    if (details->immediate_reset_purchase_eligible.has_value()) {
        tooltip += L"\n  可购买即时重置：";
        tooltip += FormatOptionalBoolean(details->immediate_reset_purchase_eligible);
    }
    if (details->credits.empty()) {
        tooltip += L"\n  暂无可展示的重置额度。";
        return;
    }

    for (std::size_t index = 0; index < details->credits.size(); ++index) {
        const auto& credit = details->credits[index];
        tooltip += L"\n  #";
        tooltip += std::to_wstring(index + 1);
        tooltip += L" 状态：";
        tooltip += FormatCreditStatus(credit.status);
        tooltip += L"，类型：";
        tooltip += FormatCreditType(credit.reset_type);
        tooltip += L"\n    授予时间：";
        tooltip += FormatCreditTimestamp(credit.granted_at);
        tooltip += L"\n    到期时间：";
        tooltip += FormatCreditTimestamp(credit.expires_at);
        if (credit.redeem_started_at.has_value()) {
            tooltip += L"\n    开始兑换：";
            tooltip += FormatCreditTimestamp(credit.redeem_started_at);
        }
        if (credit.redeemed_at.has_value()) {
            tooltip += L"\n    兑换完成：";
            tooltip += FormatCreditTimestamp(credit.redeemed_at);
        }
        if (credit.is_supported_by_plan.has_value()) {
            tooltip += L"\n    当前套餐支持：";
            tooltip += FormatOptionalBoolean(credit.is_supported_by_plan);
        }
    }
}

class CodexQuotaPlugin final : public ITMPlugin {
public:
    static CodexQuotaPlugin& Instance() {
        static CodexQuotaPlugin instance;
        return instance;
    }

    ~CodexQuotaPlugin() {
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    IPluginItem* GetItem(int index) override {
        switch (index) {
        case 0:
            return &primary_;
        case 1:
            return &secondary_;
        case 2:
            return &reset_;
        case 3:
            return &credits_;
        case 4:
            return &weekly_reset_;
        default:
            return nullptr;
        }
    }

    void DataRequired() override {
        CollectCompletedFetch();
        const auto now = std::chrono::steady_clock::now();
        if (last_attempt_ == std::chrono::steady_clock::time_point{} ||
            now - last_attempt_ >= std::chrono::seconds(30)) {
            last_attempt_ = now;
            StartFetch();
        }
        RebuildPresentation();
    }

    const wchar_t* GetInfo(PluginInfoIndex index) override {
        switch (index) {
        case TMI_NAME:
            return L"Codex 额度监控";
        case TMI_DESCRIPTION:
            return L"显示当前本机 Codex ChatGPT 登录账号的额度信息。";
        case TMI_AUTHOR:
            return L"本地插件";
        case TMI_COPYRIGHT:
            return L"TrafficMonitor Codex 额度监控";
        case TMI_VERSION:
            return L"0.1.0";
        case TMI_URL:
            return L"https://github.com/zhongyang219/TrafficMonitor/wiki/";
        default:
            return L"";
        }
    }

    const wchar_t* GetTooltipInfo() override {
        return tooltip_.c_str();
    }

    const wchar_t* Value(ItemKind kind) const {
        return values_[static_cast<std::size_t>(kind)].c_str();
    }

    void RequestRefresh() {
        last_attempt_ = std::chrono::steady_clock::time_point{};
    }

private:
    CodexQuotaPlugin()
        : primary_(*this, ItemKind::Primary, L"Codex 主额度", L"CodexPrimary", L"主额度:", L"100%"),
          secondary_(*this, ItemKind::Secondary, L"Codex 次级额度", L"CodexSecondary", L"次级额度:", L"100%"),
          reset_(*this, ItemKind::Reset, L"Codex 重置时间", L"CodexReset", L"重置时间:", L"2026-08-30 12:34:56"),
          credits_(*this, ItemKind::Credits, L"Codex 重置额度", L"CodexCredits", L"重置次数:", L"99"),
          weekly_reset_(*this, ItemKind::WeeklyReset, L"Codex 周额度重置时间", L"CodexWeeklyReset",
              L"周额度重置:", L"2026-08-30 12:34:56") {
        values_.fill(L"--");
    }

    void CollectCompletedFetch() {
        std::optional<codex_quota::UsageSnapshot> fetched;
        {
            std::lock_guard<std::mutex> lock(completed_fetch_mutex_);
            if (!completed_fetch_.has_value()) {
                return;
            }
            fetched = std::move(completed_fetch_);
            completed_fetch_.reset();
        }

        if (worker_.joinable() && !fetch_in_flight_.load(std::memory_order_acquire)) {
            worker_.join();
        }

        if (fetched->ok) {
            snapshot_ = std::move(*fetched);
            has_snapshot_ = true;
            last_success_ = std::time(nullptr);
            last_error_.clear();
        } else {
            last_error_ = std::move(fetched->error);
        }
    }

    void StartFetch() {
        if (fetch_in_flight_.exchange(true, std::memory_order_acq_rel)) {
            return;
        }

        if (worker_.joinable()) {
            worker_.join();
        }

        try {
            worker_ = std::thread([this] {
                codex_quota::UsageSnapshot fetched;
                try {
                    fetched = client_.Fetch();
                } catch (...) {
                    fetched.error = L"查询 Codex 额度时发生意外错误";
                }
                {
                    std::lock_guard<std::mutex> lock(completed_fetch_mutex_);
                    completed_fetch_ = std::move(fetched);
                }
                fetch_in_flight_.store(false, std::memory_order_release);
            });
        } catch (...) {
            fetch_in_flight_.store(false, std::memory_order_release);
            last_error_ = L"无法启动 Codex 额度刷新";
        }
    }

    void RebuildPresentation() {
        if (!has_snapshot_) {
            values_.fill(L"--");
            tooltip_ = L"Codex 额度暂不可用。";
            if (!last_error_.empty()) {
                tooltip_ += L"\n";
                tooltip_ += last_error_;
            }
            return;
        }

        values_[static_cast<std::size_t>(ItemKind::Primary)] = FormatRemaining(snapshot_.primary_window);
        values_[static_cast<std::size_t>(ItemKind::Secondary)] = FormatRemaining(snapshot_.secondary_window);
        values_[static_cast<std::size_t>(ItemKind::Credits)] =
            snapshot_.reset_credit_count.has_value()
                ? std::to_wstring(*snapshot_.reset_credit_count)
                : L"--";

        const auto earliest_reset = EarliestReset(snapshot_);
        if (earliest_reset.has_value()) {
            values_[static_cast<std::size_t>(ItemKind::Reset)] =
                FormatResetAt(*earliest_reset);
        } else {
            values_[static_cast<std::size_t>(ItemKind::Reset)] = L"--";
        }

        const auto* weekly_window = codex_quota::CodexUsageClient::FindWeeklyWindow(snapshot_);
        std::optional<std::int64_t> weekly_reset;
        if (weekly_window != nullptr) {
            weekly_reset = weekly_window->reset_at;
        }
        values_[static_cast<std::size_t>(ItemKind::WeeklyReset)] =
            weekly_reset.has_value() ? FormatResetAt(*weekly_reset) : L"--";

        tooltip_ = L"Codex 额度";
        if (!snapshot_.plan_type.empty()) {
            tooltip_ += L"\n套餐：";
            tooltip_ += std::wstring(snapshot_.plan_type.begin(), snapshot_.plan_type.end());
        }
        tooltip_ += L"\n主额度：";
        tooltip_ += values_[static_cast<std::size_t>(ItemKind::Primary)];
        tooltip_ += L"，重置于：";
        tooltip_ += ResetDescription(snapshot_.primary_window);
        tooltip_ += L"\n次级额度：";
        tooltip_ += values_[static_cast<std::size_t>(ItemKind::Secondary)];
        tooltip_ += L"，重置于：";
        tooltip_ += ResetDescription(snapshot_.secondary_window);
        tooltip_ += L"\n可用重置次数：";
        tooltip_ += values_[static_cast<std::size_t>(ItemKind::Credits)];
        AppendResetCreditDetails(tooltip_, snapshot_.reset_credit_details);
        if (earliest_reset.has_value()) {
            tooltip_ += L"\n下次重置：";
            tooltip_ += FormatResetAt(*earliest_reset);
        }
        if (weekly_reset.has_value()) {
            tooltip_ += L"\n周额度重置：";
            tooltip_ += FormatResetAt(*weekly_reset);
        }
        tooltip_ += snapshot_.allowed ? L"\n状态：可用" : L"\n状态：暂不可用";
        if (snapshot_.limit_reached) {
            tooltip_ += L"（已达上限）";
        }
        if (last_success_ != 0) {
            tooltip_ += L"\n更新时间：";
            tooltip_ += FormatResetAt(static_cast<std::int64_t>(last_success_));
        }
        if (!last_error_.empty()) {
            tooltip_ += L"\n最近刷新错误：";
            tooltip_ += last_error_;
            tooltip_ += L"（保留上次成功数据）";
        }
    }

    codex_quota::CodexUsageClient client_;
    std::atomic<bool> fetch_in_flight_{false};
    std::mutex completed_fetch_mutex_;
    std::optional<codex_quota::UsageSnapshot> completed_fetch_;
    std::thread worker_;
    codex_quota::UsageSnapshot snapshot_;
    bool has_snapshot_ = false;
    std::chrono::steady_clock::time_point last_attempt_{};
    std::time_t last_success_ = 0;
    std::wstring last_error_;
    std::array<std::wstring, 5> values_;
    std::wstring tooltip_;
    QuotaItem primary_;
    QuotaItem secondary_;
    QuotaItem reset_;
    QuotaItem credits_;
    QuotaItem weekly_reset_;
};

const wchar_t* QuotaItem::GetItemName() const {
    return name_;
}

const wchar_t* QuotaItem::GetItemId() const {
    return id_;
}

const wchar_t* QuotaItem::GetItemLableText() const {
    return label_;
}

const wchar_t* QuotaItem::GetItemValueText() const {
    return plugin_.Value(kind_);
}

const wchar_t* QuotaItem::GetItemValueSampleText() const {
    return sample_;
}

int QuotaItem::OnMouseEvent(MouseEventType type, int, int, void*, int) {
    if (type == MT_LCLICKED) {
        plugin_.RequestRefresh();
    }
    return 0;
}

}  // namespace

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance() {
    return &CodexQuotaPlugin::Instance();
}
