#pragma once
#include <memory>
#include <string>

#include "ui/Common.h"
#include "lighty_capi.h"

namespace vcl {

// 管理 · 账户：多账户列表 + 弹窗式登录（离线 / LittleSkin / Microsoft）。
// LittleSkin 提供密码登录（账号 + 密码，走 Yggdrasil authenticate）与 OAuth2 浏览器授权；
// Microsoft 走 Lighty 的设备码流（公共 client id，不需要自建 Azure 应用）。
class AccountPage {
public:
    explicit AccountPage(UiCtx* ctx);

    static std::vector<std::wstring> SubNav();
    std::shared_ptr<vcui::Widget> Build(int sub);

    // 帧泵钩子：OAuth 回调是后台线程收的，这里每帧取一次结果（返回 true 表示还在等）
    bool Tick();

    // 打开登录弹窗（自检钩子也用它）
    void OpenLogin();

private:
    struct OAuthFlow {
        std::wstring clientId;
        std::wstring deviceCode;
        std::wstring userCode;
        std::wstring verifyUrl;
        unsigned long long nextPollMs = 0;   // 下一次轮询的时间点（GetTickCount64）
        unsigned long long expiresMs = 0;    // 设备代码过期时间点
        unsigned pollMs = 5000;              // 轮询间隔，服务端可能用 slow_down 要求加大
        int step = 0;    // 0 申请设备代码 / 1 换 token / 2 读角色 / 3 换 MC 令牌
    };

    // 微软登录：Lighty 在内部跑完整设备码流（设备码 → Xbox → XSTS → MC 令牌），
    // 我们只需轮询它的 job，拿到设备码展示给用户、等它返回 profile。
    struct MsaFlow {
        LightyAuthJob* job = nullptr;
        int step = 0;                     // 0 已发起 / 1 已拿到设备码等授权
        std::wstring userCode;
        std::wstring verifyUrl;
        bool browserOpened = false;
    };

    std::shared_ptr<vcui::Widget> BuildPage();
    void FillList();
    void NotifyChanged(const std::wstring& toast);

    // 登录弹窗：四个步骤面板一次建好，切换只改 Visible，
    // 这样点击回调里不会清掉自己所在的控件树（否则弹窗会被遮罩层当成"点了外面"关掉）。
    void BuildSteps();
    void BuildMethodsStep();
    void BuildOfflineStep();
    void BuildSecretStep();
    void BuildOAuthStep();
    void BuildMsaStep();
    void ShowStep(int step);
    void CloseLoginPanel();
    void SetPanelStatus(const std::wstring& text, bool error);

    void StartLittleSkinPassword(const std::wstring& user, const std::wstring& pass,
                                 std::shared_ptr<vcui::Button> okBtn);
    void StartOAuthAuthorize(const std::wstring& clientId);
    void PollDeviceToken();
    void FetchOAuthProfiles(const std::wstring& bearer);
    void FetchMinecraftToken(const std::wstring& bearer, const std::wstring& uuid,
                             const std::wstring& name);
    void CompleteOAuth(const AccountEntry& e);

    // 微软登录
    void StartMsaLogin();
    void PollMsa();
    void FinishMsa(bool ok, const std::wstring& msg);
    void ResetMsa();

    UiCtx* ctx_ = nullptr;

    std::shared_ptr<vcui::Stack> list_;
    std::shared_ptr<vcui::Label> hint_;
    std::shared_ptr<vcui::Badge> count_;

    std::shared_ptr<vcui::Stack> panelBody_;     // 登录弹窗内容列
    vcui::Widget* panelRoot_ = nullptr;          // 覆盖层根（只借指针，生命周期归 Surface）
    std::shared_ptr<vcui::Stack> stepMethods_;
    std::shared_ptr<vcui::Stack> stepOffline_;
    std::shared_ptr<vcui::Stack> stepSecret_;
    std::shared_ptr<vcui::Stack> stepOAuth_;
    std::shared_ptr<vcui::Stack> stepMsa_;
    std::shared_ptr<vcui::Label> panelStatus_;   // 当前步骤的状态行
    std::shared_ptr<vcui::Label> statusOff_;
    std::shared_ptr<vcui::Label> statusSecret_;
    std::shared_ptr<vcui::Label> statusOAuth_;
    std::shared_ptr<vcui::Label> statusMsa_;
    std::shared_ptr<vcui::Label> msaCode_;       // 微软设备码（大字显示）
    std::shared_ptr<OAuthFlow> oauth_;
    std::shared_ptr<MsaFlow> msa_;
};

} // namespace vcl
