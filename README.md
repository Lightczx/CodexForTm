# CodexForTm

一个 Windows 原生 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 插件，用于实时显示当前本机 Codex 所登录 ChatGPT 账号的额度信息。

## 功能

- 主额度与次级额度的剩余百分比；
- 各额度窗口的精确重置时间（本地时区）；
- 周额度重置时间，可在任务栏单独显示；
- 可用重置额度次数；
- 重置额度明细，包括状态、授予/到期/兑换时间及套餐支持状态；
- 后台只读刷新，本地令牌不会写入日志、配置、注册表或提示文本。

## 快速开始

克隆仓库时带上 TrafficMonitor SDK submodule：

    git clone --recurse-submodules https://github.com/Lightczx/CodexForTm.git
    cd CodexForTm\TrafficMonitorCodexQuota

若已完成普通克隆，初始化 submodule：

    git submodule update --init --recursive

在 Visual Studio Developer PowerShell 中构建和测试：

    cmake -S . -B build -A x64
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

输出 DLL 位于 **build\TrafficMonitorCodexQuota.dll** 或 **build\Release\TrafficMonitorCodexQuota.dll**，具体取决于 CMake 生成器。

## 安装

1. 退出 TrafficMonitor。
2. 将构建得到的 **TrafficMonitorCodexQuota.dll** 复制到 TrafficMonitor 主程序目录的 **plugins** 文件夹。
3. 启动 TrafficMonitor，在“其他功能 → 插件管理”确认“Codex 额度监控”已加载。
4. 在“显示项目”中启用所需的 Codex 项目。

插件仅支持本机以 ChatGPT 账号登录的 Codex 配置；首次读取或刷新登录状态后，数据可能需要数秒才显示。

更多实现和故障排查说明见 [插件详细文档](TrafficMonitorCodexQuota/README.md)。

## 许可证

本仓库自身代码采用 [MIT License](LICENSE)。

**TrafficMonitorCodexQuota/third_party/TrafficMonitorSDK** 为 TrafficMonitor 上游 submodule，其许可证以该上游项目的文件为准。
