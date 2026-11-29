#pragma once
#include <memory>
#include <vector>
#include <string>

#include "ui/Common.h"
#include "core/VersionScanner.h"

namespace vcl {

// 版本页（page==1）：两个子导航「已安装」「启动记录」。
// 已安装：扫描当前 Root 的 versions\，列出所有版本（图标/名称/类型/loader/隔离标识），
// 支持刷新与导入（导入 = 换 Root 后重扫）。参考 Fluent2：整页单卡片 + 裸行 + 隔行浅底 + 悬停细边框。
class VersionPage {
public:
    struct State;

    explicit VersionPage(UiCtx* ctx);

    // sub: 0 已安装 / 1 启动记录
    std::shared_ptr<vcui::Widget> Build(int sub);
    static std::vector<std::wstring> SubNav();

private:
    void BuildInstalled(const std::shared_ptr<State>& s, vcui::Stack& page);
    void BuildHistory(const std::shared_ptr<State>& s, vcui::Stack& page);
    void ScanVersions(const std::shared_ptr<State>& s);
    void RenderVersions(const std::shared_ptr<State>& s);
    // 多目录：同步目录下拉框 / 添加目录 / 移除目录
    void RefreshRootDropdown(const std::shared_ptr<State>& s);
    void AddRootFlow(const std::shared_ptr<State>& s);
    void RemoveRootFlow(const std::shared_ptr<State>& s);

    UiCtx* ctx_;
};

} // namespace vcl
