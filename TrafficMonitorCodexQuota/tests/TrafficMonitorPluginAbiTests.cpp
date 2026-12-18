#include <windows.h>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4100)
#endif
#include "PluginInterface.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <cwchar>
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

int wmain(int argc, wchar_t* argv[]) {
    if (!Check(argc == 2, "Expected plugin DLL path")) {
        return 1;
    }

    HMODULE module = LoadLibraryW(argv[1]);
    if (!Check(module != nullptr, "Could not load the plugin DLL")) {
        return 1;
    }

    using Factory = ITMPlugin*(__cdecl*)();
    const auto factory = reinterpret_cast<Factory>(GetProcAddress(module, "TMPluginGetInstance"));
    if (!Check(factory != nullptr, "TMPluginGetInstance is not exported")) {
        FreeLibrary(module);
        return 1;
    }

    ITMPlugin* plugin = factory();
    if (!Check(plugin != nullptr, "TMPluginGetInstance returned null") ||
        !Check(plugin->GetAPIVersion() == 8, "Plugin API version is incompatible") ||
        !Check(plugin->GetInfo(ITMPlugin::TMI_NAME) != nullptr, "Plugin name is null") ||
        !Check(plugin->GetInfo(ITMPlugin::TMI_DESCRIPTION) != nullptr, "Plugin description is null")) {
        FreeLibrary(module);
        return 1;
    }

    for (int index = 0; index < 5; ++index) {
        IPluginItem* item = plugin->GetItem(index);
        if (!Check(item != nullptr, "Plugin item is null") ||
            !Check(item->GetItemName() != nullptr, "Plugin item name is null") ||
            !Check(item->GetItemId() != nullptr, "Plugin item id is null") ||
            !Check(item->GetItemLableText() != nullptr, "Plugin item label is null") ||
            !Check(item->GetItemValueText() != nullptr, "Plugin item value is null") ||
            !Check(item->GetItemValueSampleText() != nullptr, "Plugin item sample is null")) {
            FreeLibrary(module);
            return 1;
        }
        if ((index == 2 || index == 4) &&
            !Check(
                std::wcscmp(item->GetItemValueSampleText(), L"2026-08-30 12:34:56") == 0,
                "Reset item sample should be an exact timestamp")) {
            FreeLibrary(module);
            return 1;
        }
        if (index == 4 &&
            !Check(
                std::wcscmp(item->GetItemId(), L"CodexWeeklyReset") == 0,
                "Weekly reset item id should stay stable")) {
            FreeLibrary(module);
            return 1;
        }
    }
    if (!Check(plugin->GetItem(5) == nullptr, "Out-of-range item should be null")) {
        FreeLibrary(module);
        return 1;
    }

    wchar_t live_test[2]{};
    if (GetEnvironmentVariableW(L"CODEX_QUOTA_LIVE_TEST", live_test, 2) == 1 &&
        live_test[0] == L'1') {
        const wchar_t* tooltip = L"";
        for (int attempt = 0; attempt < 100; ++attempt) {
            plugin->DataRequired();
            tooltip = plugin->GetTooltipInfo();
            if (std::wcsstr(tooltip, L"Codex 额度暂不可用。") == nullptr &&
                std::wcsstr(tooltip, L"最近刷新错误：") == nullptr) {
                break;
            }
            Sleep(100);
        }
        if (!Check(
                std::wcsstr(tooltip, L"Codex 额度暂不可用。") == nullptr,
                "Live Codex usage request did not produce a snapshot") ||
            !Check(
                std::wcsstr(tooltip, L"最近刷新错误：") == nullptr,
                "Live Codex usage request returned an error") ||
            !Check(
                std::wcsstr(tooltip, L"窗口") == nullptr &&
                    std::wcsstr(tooltip, L"小时") == nullptr &&
                    std::wcsstr(tooltip, L"分钟") == nullptr,
                "Live tooltip should show reset timestamps instead of durations") ||
            !Check(
                std::wcsstr(tooltip, L"单击任一项目可请求立即刷新。") == nullptr,
                "Live tooltip should not advertise click-to-refresh") ||
            !Check(
                std::wcsstr(tooltip, L"重置额度明细：") != nullptr,
                "Live tooltip should include reset-credit details")) {
            std::fwprintf(stderr, L"%ls\n", tooltip);
            FreeLibrary(module);
            return 1;
        }

        const wchar_t* weekly_time = std::wcsstr(tooltip, L"\n周额度重置：");
        std::wstring expected_weekly_value = L"--";
        if (weekly_time != nullptr) {
            weekly_time += std::wcslen(L"\n周额度重置：");
            expected_weekly_value.assign(weekly_time, std::wcschr(weekly_time, L'\n'));
        }
        if (!Check(
                std::wcscmp(plugin->GetItem(4)->GetItemValueText(), expected_weekly_value.c_str()) == 0,
                "Live weekly reset item should match the tooltip's weekly reset time")) {
            std::fwprintf(stderr, L"%ls\n", tooltip);
            FreeLibrary(module);
            return 1;
        }
    }

    FreeLibrary(module);
    return 0;
}
