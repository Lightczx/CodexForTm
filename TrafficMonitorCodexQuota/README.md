# TrafficMonitor Codex 额度插件

一个 Windows 原生 TrafficMonitor 插件。它显示当前本机 Codex 的 ChatGPT 登录账号额度，而不要求在配置文件中重复填写令牌。

## 显示项目

- Codex 主额度：主额度剩余百分比，以及对应的精确重置时间。
- Codex 次级额度：次级额度剩余百分比，以及对应的精确重置时间（服务器未提供时显示 --）。
- Codex 重置时间：最近一次额度重置的精确时间点（本地时区）。
- Codex 重置额度：可用的额度重置次数（服务器未提供时显示 --）；悬停可查看每张 credit 的状态、授予/到期/兑换时间与套餐支持状态。
- Codex 周额度重置时间：周额度（时长为 7 天的额度窗口）的精确重置时间点（本地时区，服务器未提供时显示 --）。

悬停任一项目可查看套餐、各额度的精确重置时间、周额度重置时间、credit 重置明细、最后成功更新时间与诊断状态。

## 工作方式与隐私

插件按以下顺序定位本地 Codex：

1. CODEX_HOME；
2. %USERPROFILE%\.codex。

它从该目录只读读取 auth.json 和可选的 config.toml，每 30 秒最多发出一次 HTTPS GET 请求。网络请求在后台执行，TrafficMonitor 的定时刷新不会等待网络返回。访问令牌只存在于 DLL 的进程内存中：不会写入日志、INI、注册表、提示文本或网络响应错误中。

仅支持 auth_mode = "chatgpt" 的 Codex 登录。使用 OpenAI API key 的 Codex 配置会显示明确诊断，因为 API key 配置并不能安全地提供 ChatGPT 订阅额度的实时余量。

额度接口是 Codex 当前开源客户端所使用的实现接口，可能随 Codex 更新而变化；服务器错误会显示 HTTP 状态，而不会显示响应正文。

## 构建

本仓库通过 Git submodule 包含来自 TrafficMonitor 的 PluginInterface.h SDK 源码。首次克隆后先运行：

    git submodule update --init --recursive

需要与安装的 TrafficMonitor 架构一致（通常为 x64）的 Visual Studio C++ 工具链和 CMake。

在 Visual Studio Developer PowerShell 中运行：

    cmake -S . -B build -A x64
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

若普通 PowerShell 找不到 cmake，请先启动 Visual Studio 的 Developer PowerShell，或从 Visual Studio 安装目录中的 CMake 启动。

输出 DLL 位于以下位置之一，取决于 CMake 所选生成器：

    build\Release\TrafficMonitorCodexQuota.dll
    build\TrafficMonitorCodexQuota.dll

## 安装

1. 退出 TrafficMonitor。
2. 将 TrafficMonitorCodexQuota.dll 复制到 TrafficMonitor 主程序目录下的 plugins 文件夹。
3. 启动 TrafficMonitor，在“其他功能 → 插件管理”确认“Codex 额度监控”已加载。
4. 在“显示项目”中选择所需的 Codex 额度项目。

首次数据请求可能需要几秒钟；如果显示 HTTP 401，请先在 Codex 中重新登录以刷新本机访问令牌。

## 上游依赖

- TrafficMonitor 插件 ABI：third_party/TrafficMonitorSDK/include/PluginInterface.h，来源于 [zhongyang219/TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor)。
- Codex usage 路径与返回字段依据 [openai/codex](https://github.com/openai/codex) 当前源码中的 rate-limit client 实现。
