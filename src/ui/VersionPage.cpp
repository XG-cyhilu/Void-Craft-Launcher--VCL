#include "ui/VersionPage.h"
#include "ui/styles/token.h"
#include "ui/IconImage.h"
#include "core/Paths.h"
#include "core/Text.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>

namespace vcl {

struct VersionPage::State {
    std::shared_ptr<vcui::VirtualList> list;
    std::shared_ptr<vcui::Label> status;
    std::shared_ptr<vcui::Spinner> spin;
    std::shared_ptr<vcui::Label> rootTip;      // 工具栏右侧：当前 Root 完整路径
    std::shared_ptr<vcui::Input> query;
    std::shared_ptr<vcui::Dropdown> rootSel;   // 目录切换
    std::shared_ptr<vcui::Button> removeBtn;   // 移除当前目录

    std::vector<VersionEntry> versions;
    std::vector<VersionEntry> shown;
    std::wstring filter;
    int sub = 0;
};

std::vector<std::wstring> VersionPage::SubNav() {
    return { L"已安装", L"启动记录" };
}

VersionPage::VersionPage(UiCtx* ctx) : ctx_(ctx) {}

namespace {

// 隔行浅底（斑马纹）跟随全局设置；与下载页同一口径
bool gZebra = false;

D2D1_COLOR_F MutedColor(const UiCtx* ctx) {
    return ctx && ctx->surface ? ctx->surface->Th().t.text3 : vcui::Hex(tok::Text3Muted);
}

std::shared_ptr<vcui::Label> MutedCaption(const UiCtx* ctx, const std::wstring& s) {
    auto l = Caption(s);
    l->Color = MutedColor(ctx);
    return l;
}

// loader → 图标。Fabric/Quilt/NeoForge/OptiFine 有现成图；Forge 用铁砧，原版/快照用方块。
std::wstring LoaderIcon(const VersionEntry& e) {
    const std::wstring& l = e.loader;
    if (l == L"fabric") return L"res:image/Fabric.png";
    if (l == L"quilt") return L"res:image/Quilt.png";
    if (l == L"neoforge") return L"res:image/NeoForge.png";
    if (l == L"optifine") return L"res:image/OptiFine.png";
    if (l == L"forge") return L"res:image/Anvil.png";
    // 原版按类型
    if (e.type == L"snapshot") return L"res:image/Command_Block.png";
    if (e.type == L"old_beta" || e.type == L"old_alpha") return L"res:image/StoneOldBeta.png";
    return L"res:image/Grass_Block.png";
}

// loader 的展示名
std::wstring LoaderName(const std::wstring& l) {
    if (l == L"fabric") return L"Fabric";
    if (l == L"quilt") return L"Quilt";
    if (l == L"neoforge") return L"NeoForge";
    if (l == L"forge") return L"Forge";
    if (l == L"optifine") return L"OptiFine";
    return L"原版";
}

// 版本类型 → 中文标签
std::wstring TypeName(const std::wstring& t) {
    if (t == L"snapshot") return L"快照";
    if (t == L"old_beta") return L"远古 Beta";
    if (t == L"old_alpha") return L"远古 Alpha";
    return L"正式版";
}

// 隔离模式 → 标签 + 徽章色调
std::wstring IsolateLabel(GameDirMode m, vcui::Badge::Tone& tone) {
    if (m == GameDirMode::VersionDir) { tone = vcui::Badge::Accent; return L"版本隔离"; }
    if (m == GameDirMode::Custom) { tone = vcui::Badge::Neutral; return L"自定义目录"; }
    tone = vcui::Badge::Neutral; return L"共享目录";
}

// 版本列表行：整张卡片里的裸行，隔行浅底 + 悬停细边框
class VersionRow : public vcui::Widget {
public:
    bool Odd = false;
    std::shared_ptr<IconImageView> icon;
    std::shared_ptr<vcui::Label> name, meta;
    std::shared_ptr<vcui::Badge> typeBadge, loaderBadge, isoBadge;
    std::shared_ptr<vcui::Button> btn;

    VersionRow() { H = 64.f; Interactive = true; }
    D2D1_SIZE_F Desired(float availW, float) override { return D2D1::SizeF(availW, H); }
    void LayoutChildren() override {
        if (!kids_.empty()) kids_.front()->Arrange(Content());
    }
    vcui::CursorShape CursorAt(float, float) const override { return vcui::CursorShape::Hand; }
    void Paint(vcui::PaintCtx& ctx) override {
        if (gZebra && Odd) ctx.g.RoundRect(fr_, tok::RadiusCard, vcui::Overlay(ctx.t, ctx.t.dark ? .055f : .03f));
        const float a = HoverA();
        if (a > .01f) {
            ctx.g.RoundRect(fr_, tok::RadiusCard, vcui::Overlay(ctx.t, (ctx.t.dark ? .10f : .06f) * a));
            ctx.g.StrokeRect(fr_, tok::RadiusCard, vcui::A(ctx.t.accent, .55f * a), ctx.Hair());
        }
    }
};

} // namespace

std::shared_ptr<vcui::Widget> VersionPage::Build(int sub) {
    auto page = vcui::VBox(10.f);
    page->Grow = 1.f;

    gZebra = ctx_->settings && ctx_->settings->listZebra;

    auto s = std::make_shared<State>();
    s->sub = sub;

    if (sub == 0) BuildInstalled(s, *page);
    else BuildHistory(s, *page);

    return page;
}

// ---------------- 已安装 ----------------

void VersionPage::BuildInstalled(const std::shared_ptr<State>& s, vcui::Stack& page) {
    auto inner = vcui::VBox(0.f);
    inner->W = -1.f;
    inner->Grow = 1.f;

    // 工具栏：目录切换 + 添加/移除 + 搜索 + 刷新 + 右侧当前 Root 完整路径
    auto bar = vcui::HBox(8.f);
    bar->W = -1.f;
    bar->Cross = vcui::Stack::Center;
    bar->PT = 12.f;
    bar->PB = 10.f;
    bar->PL = 16.f;
    bar->PR = 16.f;

    auto dirTag = Caption(L"目录");
    dirTag->Color = MutedColor(ctx_);
    bar->Add(dirTag);

    s->rootSel = std::make_shared<vcui::Dropdown>();
    s->rootSel->W = 200.f;
    s->rootSel->Interactive = true;   // 默认构造不设 Interactive，否则点不动、不展开
    bar->Add(s->rootSel);

    auto addBtn = std::make_shared<vcui::Button>(L"添加");
    addBtn->W = 64.f;
    bar->Add(addBtn);

    s->removeBtn = std::make_shared<vcui::Button>(L"移除");
    s->removeBtn->W = 64.f;
    bar->Add(s->removeBtn);

    s->query = std::make_shared<vcui::Input>(L"过滤版本名，例如 1.20.4");
    s->query->W = 240.f;
    bar->Add(s->query);

    auto refresh = std::make_shared<vcui::Button>(L"刷新");
    bar->Add(refresh);

    auto sp = std::make_shared<vcui::Widget>();
    sp->Grow = 1.f;
    bar->Add(sp);

    s->rootTip = Caption(L"");
    s->rootTip->Color = MutedColor(ctx_);
    s->rootTip->Ellipsis = true;
    bar->Add(s->rootTip);
    inner->Add(bar);

    inner->Add(std::make_shared<vcui::Divider>());

    // 状态行：spinner + 状态文字
    auto statusRow = vcui::HBox(10.f);
    statusRow->W = -1.f;
    statusRow->Cross = vcui::Stack::Center;
    statusRow->PL = 16.f;
    statusRow->PR = 16.f;
    statusRow->PB = 10.f;
    s->spin = std::make_shared<vcui::Spinner>(15.f);
    s->spin->Visible = false;
    s->status = Caption(L"");
    s->status->Grow = 1.f;
    statusRow->Add(s->spin);
    statusRow->Add(s->status);
    inner->Add(statusRow);

    inner->Add(std::make_shared<vcui::Divider>());

    // 虚拟列表
    auto listWrap = vcui::VBox(0.f);
    listWrap->Grow = 1.f;
    listWrap->PL = 6.f;
    listWrap->PR = 6.f;
    listWrap->PB = 6.f;
    s->list = std::make_shared<vcui::VirtualList>();
    s->list->RowHeight = 64.f;
    s->list->Gap = 0.f;
    s->list->ShowBar = true;
    s->list->BarW = 8.f;
    s->list->Grow = 1.f;
    listWrap->Add(s->list);
    inner->Add(listWrap);

    auto self = this;
    refresh->Clicked = [self, s] { self->ScanVersions(s); };
    s->query->Changed = [self, s](const std::wstring& q) {
        s->filter = q;
        self->RenderVersions(s);
    };
    s->rootSel->Changed = [self, s](int idx) {
        auto& cfg = *self->ctx_->settings;
        if (cfg.roots.empty()) return;               // 仅「默认目录」占位项，无实际切换
        if (idx < 0 || idx >= (int)cfg.roots.size()) return;
        cfg.currentRoot = idx;
        if (self->ctx_->saveSettings) self->ctx_->saveSettings();
        self->ScanVersions(s);
        if (self->ctx_->onRootChanged) self->ctx_->onRootChanged();
    };
    addBtn->Clicked = [self, s] { self->AddRootFlow(s); };
    s->removeBtn->Clicked = [self, s] { self->RemoveRootFlow(s); };

    auto card = std::make_shared<vcui::Card>();
    card->Shadow = false;
    card->Border = true;
    card->Radius = tok::RadiusCard;
    card->Pad(0.f);
    card->Grow = 1.f;
    card->W = -1.f;
    card->Add(inner);
    page.Add(card);

    // 初始化：扫描当前目录（内部会先同步目录下拉框与右侧路径）
    ScanVersions(s);
}

void VersionPage::ScanVersions(const std::shared_ptr<State>& s) {
    // 先同步目录下拉框 / 右侧路径 / 移除按钮状态（切换目录后 currentRoot 已变）
    RefreshRootDropdown(s);

    std::wstring root = CurrentRootPath(*ctx_->settings);
    s->status->Text = L"正在扫描版本…";
    if (s->spin) s->spin->Visible = true;

    // 扫描是本地磁盘操作，版本数通常不多，直接同步做；大目录再考虑后台线程
    VersionScanner scanner;
    s->versions = scanner.Scan(root);
    s->spin->Visible = false;
    RenderVersions(s);
}

// 同步目录下拉框：Items 来自 roots（空则给一个「默认目录」占位），Selected = currentRoot。
void VersionPage::RefreshRootDropdown(const std::shared_ptr<State>& s) {
    auto& cfg = *ctx_->settings;
    std::vector<std::wstring> items;
    int sel = 0;
    if (cfg.roots.empty()) {
        items.push_back(L"默认目录（.minecraft）");
        sel = 0;
    } else {
        items.reserve(cfg.roots.size());
        for (size_t i = 0; i < cfg.roots.size(); ++i)
            items.push_back(RootDisplayName(cfg, i));
        sel = (cfg.currentRoot >= 0 && cfg.currentRoot < (int)cfg.roots.size()) ? cfg.currentRoot : 0;
    }
    if (s->rootSel) {
        s->rootSel->Items = items;
        s->rootSel->Selected = sel;
    }
    if (s->rootTip) {
        std::wstring root = CurrentRootPath(cfg);
        s->rootTip->Text = root;
        s->rootTip->Tooltip = root;
    }
    // 下拉框 Items/Selected 变了要立刻重绘（添加/移除目录后菜单内容已更新）
    if (ctx_->surface) ctx_->surface->Invalidate();
}

// 添加目录：选文件夹 → 校验 versions\ → 加入 roots → 切到新目录并重扫
void VersionPage::AddRootFlow(const std::shared_ptr<State>& s) {
    std::wstring dir;
    HWND hw = ctx_->surface ? ctx_->surface->Hwnd() : nullptr;
    if (!PickFolder(dir, hw)) return;

    auto& cfg = *ctx_->settings;
    std::wstring err;
    if (!AddRoot(cfg, dir, &err)) {
        ctx_->Toast(L"添加失败：" + err, vcui::InfoTone::Warning);
        return;
    }
    if (ctx_->saveSettings) ctx_->saveSettings();
    if (ctx_->onRootChanged) ctx_->onRootChanged();
    ScanVersions(s);
    ctx_->Toast(L"已添加目录：" + dir, vcui::InfoTone::Success);
}

// 移除目录：仅从列表移除，不动磁盘文件；移除当前项后回到第一个目录
void VersionPage::RemoveRootFlow(const std::shared_ptr<State>& s) {
    auto& cfg = *ctx_->settings;
    if (cfg.roots.empty()) {
        ctx_->Toast(L"没有可移除的目录", vcui::InfoTone::Info);
        return;
    }
    if (cfg.currentRoot < 0 || cfg.currentRoot >= (int)cfg.roots.size()) return;

    std::wstring removed = RootDisplayName(cfg, (size_t)cfg.currentRoot);
    RemoveRoot(cfg, (size_t)cfg.currentRoot);
    if (ctx_->saveSettings) ctx_->saveSettings();
    if (ctx_->onRootChanged) ctx_->onRootChanged();
    ScanVersions(s);
    ctx_->Toast(L"已从列表移除「" + removed + L"」（未删除磁盘文件）", vcui::InfoTone::Info);
}

void VersionPage::RenderVersions(const std::shared_ptr<State>& s) {
    std::wstring key = ToLower(Trim(s->filter));

    std::vector<VersionEntry> shown;
    shown.reserve(s->versions.size());
    for (const auto& v : s->versions) {
        if (!key.empty()) {
            std::wstring hay = ToLower(v.id) + L" " + ToLower(v.folder) + L" " + ToLower(LoaderName(v.loader));
            if (hay.find(key) == std::wstring::npos) continue;
        }
        shown.push_back(v);
    }
    s->shown = std::move(shown);

    auto self = this;
    auto list = s->list;
    list->Reset();
    list->Build = [self, s](int idx) {
        auto r = std::make_shared<VersionRow>();
        r->Odd = (idx % 2) == 1;

        auto row = vcui::HBox(10.f);
        row->W = -1.f;
        row->H = 64.f;
        row->Cross = vcui::Stack::Center;
        row->PL = 12.f;
        row->PR = 12.f;

        r->icon = std::make_shared<IconImageView>();
        r->icon->size = D2D1::SizeF(36.f, 36.f);
        r->icon->Radius = tok::RadiusHair;
        row->Add(r->icon);

        auto col = vcui::VBox(2.f);
        col->Grow = 1.f;
        r->name = Text(L"", vcui::Type::Body1Strong);
        r->name->Ellipsis = true;
        col->Add(r->name);
        r->meta = Caption(L"");
        r->meta->Ellipsis = true;
        r->meta->Color = MutedColor(self->ctx_);
        col->Add(r->meta);
        row->Add(col);

        r->typeBadge = std::make_shared<vcui::Badge>(L"", vcui::Badge::Neutral);
        r->typeBadge->W = 84.f;
        row->Add(r->typeBadge);

        r->loaderBadge = std::make_shared<vcui::Badge>(L"", vcui::Badge::Neutral);
        r->loaderBadge->W = 84.f;
        row->Add(r->loaderBadge);

        r->isoBadge = std::make_shared<vcui::Badge>(L"", vcui::Badge::Neutral);
        r->isoBadge->W = 88.f;
        row->Add(r->isoBadge);

        r->btn = std::make_shared<vcui::Button>(L"启动");
        r->btn->W = 76.f;
        r->btn->H = 30.f;
        row->Add(r->btn);

        r->Add(row);
        return r;
    };
    list->Bind = [self, s](vcui::Widget& w, int i) {
        auto* r = dynamic_cast<VersionRow*>(&w);
        if (!r || i < 0 || i >= (int)s->shown.size()) return false;
        const VersionEntry v = s->shown[(size_t)i];

        r->icon->SetSource(self->ctx_->icons, LoaderIcon(v));
        r->name->Text = v.id;

        // 元信息：文件夹名 + loader 版本（如果 instance 里有）
        VersionScanner scanner;
        InstanceConfig cfg = scanner.LoadInstance(v);
        std::wstring meta = v.folder;
        if (meta != v.id) meta = v.folder + L" · " + v.id;
        if (!v.baseVersion.empty() && v.baseVersion != v.id) meta += L" · 基于 " + v.baseVersion;
        r->meta->Text = meta;

        r->typeBadge->Text = TypeName(v.type);
        r->typeBadge->ToneKind = v.type == L"release" ? vcui::Badge::Accent : vcui::Badge::Neutral;

        r->loaderBadge->Text = LoaderName(v.loader);
        r->loaderBadge->ToneKind = v.loader == L"vanilla" ? vcui::Badge::Neutral : vcui::Badge::Accent;

        vcui::Badge::Tone tone;
        r->isoBadge->Text = IsolateLabel(cfg.gameDirMode, tone);
        r->isoBadge->ToneKind = tone;

        r->btn->Clicked = [self, v] {
            self->ctx_->Toast(L"启动功能尚未接入（v0.2 接入 Lighty 后可用）", vcui::InfoTone::Info);
        };
        return true;
    };
    list->ItemCount = (int)s->shown.size();

    if (s->status) {
        if (s->versions.empty())
            s->status->Text = L"这个目录下还没有版本，去「下载」页安装一个吧";
        else
            s->status->Text = WFormat(L"共 %zu 个版本", s->versions.size());
    }
    if (ctx_->settings->animations) list->AnimateIn();
}

// ---------------- 启动记录（占位） ----------------

void VersionPage::BuildHistory(const std::shared_ptr<State>& s, vcui::Stack& page) {
    auto card = std::make_shared<vcui::Card>();
    card->Shadow = false;
    card->Border = true;
    card->Radius = tok::RadiusCard;
    card->Pad(0.f);
    card->W = -1.f;

    auto col = vcui::VBox(10.f);
    col->Pad(20.f);
    col->Add(Text(L"启动记录", vcui::Type::Subtitle2));
    col->Add(Caption(L"这里将展示每个版本的历史启动记录与崩溃日志。"));
    col->Add(Caption(L"这一页还没做，先在「已安装」里看版本列表。"));
    card->Add(col);
    page.Add(card);
}

} // namespace vcl
