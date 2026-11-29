#include "core/VersionScanner.h"
#include "core/Paths.h"
#include "core/Text.h"

#include "xgcfg/xgcfg.h"

#include <filesystem>
#include <fstream>
#include <algorithm>

namespace fs = std::filesystem;

namespace vcl {

namespace {

// 读整个文件为字符串（二进制安全），失败返回 false
bool ReadAll(const std::wstring& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    std::streamoff sz = in.tellg();
    if (sz <= 0) { out.clear(); return true; }
    in.seekg(0, std::ios::beg);
    out.resize((size_t)sz);
    in.read(&out[0], sz);
    return true;
}

// 版本 json 里的 inheritsFrom 链顶端：原版版本号。
// 只跟一层（本项目的 loader 探测不需要完整递归合并）。
std::wstring BaseVersionOf(const xgcfg::Value& root, const std::wstring& id) {
    const xgcfg::Value* inh = root.Find("inheritsFrom");
    if (inh && inh->IsString()) {
        std::wstring b = Utf8ToWide(inh->AsString());
        if (!b.empty()) return b;
    }
    return id;
}

// loader 关键字探测：只扫 libraries 的名字段，不碰 classpath 求值。
// 顺序有讲究：neoforge 常和 forge 同时出现，先判更特异的。
std::wstring ProbeLoader(const xgcfg::Value& root) {
    const xgcfg::Value* libs = root.Find("libraries");
    std::string joined;
    if (libs && libs->IsArray()) {
        for (size_t i = 0; i < libs->Size(); ++i) {
            const xgcfg::Value& it = libs->At(i);
            const xgcfg::Value* nm = it.Find("name");
            if (nm && nm->IsString()) {
                std::string n = nm->AsString();
                std::transform(n.begin(), n.end(), n.begin(),
                               [](unsigned char c) { return (char)std::tolower(c); });
                joined += n;
                joined += "\n";
            }
        }
    }
    if (joined.find("neoforge") != std::string::npos) return L"neoforge";
    if (joined.find("fabric-loader") != std::string::npos || joined.find("net.fabricmc") != std::string::npos)
        return L"fabric";
    if (joined.find("org.quiltmc") != std::string::npos) return L"quilt";
    if (joined.find("forge") != std::string::npos) return L"forge";
    if (joined.find("optifine") != std::string::npos) return L"optifine";
    return L"vanilla";
}

} // namespace

std::vector<VersionEntry> VersionScanner::Scan(const std::wstring& rootDir) const {
    std::vector<VersionEntry> out;
    if (rootDir.empty()) return out;
    std::wstring versionsDir = JoinPath(rootDir, L"versions");
    if (!DirExists(versionsDir)) return out;

    std::error_code ec;
    fs::directory_iterator it(versionsDir, ec);
    fs::directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        std::wstring folder = it->path().filename().wstring();
        // 识别规则：子目录里存在同名 .json 才算一个版本（中文/空格目录名照常）
        std::wstring jsonPath = JoinPath(it->path().wstring(), folder + L".json");
        if (!FileExists(jsonPath)) continue;

        VersionEntry e;
        e.folder = folder;
        e.jsonPath = jsonPath;
        e.jarPath = JoinPath(it->path().wstring(), folder + L".jar");
        e.id = folder;
        e.type = L"release";
        e.loader = L"vanilla";

        // 只解析头部字段，坏 JSON 跳过并继续
        std::string body;
        if (ReadAll(jsonPath, body)) {
            xgcfg::Value root;
            std::string perr;
            if (xgcfg::Parse(body, root, &perr)) {
                if (const xgcfg::Value* p = root.Find("id"); p && p->IsString())
                    if (!p->AsString().empty()) e.id = Utf8ToWide(p->AsString());
                if (const xgcfg::Value* p = root.Find("type"); p && p->IsString())
                    e.type = Utf8ToWide(p->AsString());
                if (const xgcfg::Value* p = root.Find("mainClass"); p && p->IsString())
                    e.mainClass = Utf8ToWide(p->AsString());
                if (const xgcfg::Value* p = root.Find("releaseTime"); p && p->IsString())
                    e.releaseTime = Utf8ToWide(p->AsString());
                e.baseVersion = BaseVersionOf(root, e.id);
                e.loader = ProbeLoader(root);
            }
        }
        out.push_back(std::move(e));
    }
    return out;
}

GameDirMode VersionScanner::HeuristicGameDir(const VersionEntry& e) {
    // versions\<folder>\ 下存在 mods/config/saves/options.txt 之一 → 隔离
    std::wstring dir;
    if (!e.jsonPath.empty()) {
        size_t cut = e.jsonPath.find_last_of(L"\\/");
        dir = e.jsonPath.substr(0, cut);
    }
    if (dir.empty()) return GameDirMode::RootDir;
    if (DirExists(JoinPath(dir, L"mods")) ||
        DirExists(JoinPath(dir, L"config")) ||
        DirExists(JoinPath(dir, L"saves")) ||
        FileExists(JoinPath(dir, L"options.txt")))
        return GameDirMode::VersionDir;
    return GameDirMode::RootDir;
}

InstanceConfig VersionScanner::LoadInstance(const VersionEntry& e) const {
    InstanceConfig c;
    // 版本目录 = json 所在目录
    std::wstring dir;
    size_t cut = e.jsonPath.find_last_of(L"\\/");
    dir = (cut == std::wstring::npos) ? L"" : e.jsonPath.substr(0, cut);

    std::wstring vclDir = JoinPath(dir, L".vcl");
    std::wstring cfgPath = JoinPath(vclDir, L"instance.json");

    // 启发式默认（不管 instance.json 是否存在都先算好）
    c.gameDirMode = HeuristicGameDir(e);
    c.loader = e.loader;

    if (!FileExists(cfgPath)) return c;   // present 保持 false

    std::string body;
    if (!ReadAll(cfgPath, body)) return c;
    xgcfg::Value root;
    std::string perr;
    if (!xgcfg::Parse(body, root, &perr)) return c;

    c.present = true;
    if (const xgcfg::Value* p = root.Find("name"); p && p->IsString()) c.name = Utf8ToWide(p->AsString());
    if (const xgcfg::Value* p = root.Find("javaPath"); p && p->IsString()) c.javaPath = Utf8ToWide(p->AsString());
    if (const xgcfg::Value* p = root.Find("memoryMb"); p && p->IsNumber()) c.memoryMb = (int)p->AsInt(4096);
    if (const xgcfg::Value* p = root.FindPath("gameDirMode"); p && p->IsString()) {
        std::wstring m = Utf8ToWide(p->AsString());
        if (m == L"RootDir") c.gameDirMode = GameDirMode::RootDir;
        else if (m == L"Custom") c.gameDirMode = GameDirMode::Custom;
        else c.gameDirMode = GameDirMode::VersionDir;
    }
    if (const xgcfg::Value* p = root.Find("customGameDir"); p && p->IsString()) c.customGameDir = Utf8ToWide(p->AsString());
    if (const xgcfg::Value* p = root.FindPath("loader.type"); p && p->IsString()) c.loader = Utf8ToWide(p->AsString());
    if (const xgcfg::Value* p = root.FindPath("loader.loaderVersion"); p && p->IsString()) c.loaderVersion = Utf8ToWide(p->AsString());
    if (const xgcfg::Value* arr = root.Find("jvmArgs"); arr && arr->IsArray()) {
        for (size_t i = 0; i < arr->Size(); ++i)
            c.jvmArgs.push_back(Utf8ToWide(arr->At(i).AsString()));
    }
    if (const xgcfg::Value* p = root.Find("createdAt"); p && p->IsNumber()) c.createdAt = (long long)p->AsInt(0);
    if (const xgcfg::Value* p = root.Find("lastPlayedAt"); p && p->IsNumber()) c.lastPlayedAt = (long long)p->AsInt(0);
    if (const xgcfg::Value* p = root.Find("totalPlayTimeSec"); p && p->IsNumber()) c.totalPlayTimeSec = (long long)p->AsInt(0);
    return c;
}

bool VersionScanner::SaveInstance(const VersionEntry& e, const InstanceConfig& c, std::string* err) const {
    size_t cut = e.jsonPath.find_last_of(L"\\/");
    std::wstring dir = (cut == std::wstring::npos) ? L"" : e.jsonPath.substr(0, cut);
    std::wstring vclDir = JoinPath(dir, L".vcl");
    EnsureDir(vclDir);

    xgcfg::Value root;
    root.EnsureObject();
    root.SetKey("version", xgcfg::Value((int64_t)1));
    root.SetKey("name", xgcfg::Value(WideToUtf8(c.name)));
    root.SetKey("javaPath", xgcfg::Value(WideToUtf8(c.javaPath)));
    root.SetKey("memoryMb", xgcfg::Value((int64_t)c.memoryMb));
    xgcfg::Value args;
    args.EnsureArray();
    for (const auto& a : c.jvmArgs) args.Push(xgcfg::Value(WideToUtf8(a)));
    root.SetKey("jvmArgs", std::move(args));
    const wchar_t* mode = c.gameDirMode == GameDirMode::RootDir ? L"RootDir"
                         : (c.gameDirMode == GameDirMode::Custom ? L"Custom" : L"VersionDir");
    root.SetKey("gameDirMode", xgcfg::Value(WideToUtf8(mode)));
    root.SetKey("customGameDir", xgcfg::Value(WideToUtf8(c.customGameDir)));
    xgcfg::Value loader;
    loader.EnsureObject();
    loader.SetKey("type", xgcfg::Value(WideToUtf8(c.loader)));
    loader.SetKey("loaderVersion", xgcfg::Value(WideToUtf8(c.loaderVersion)));
    root.SetKey("loader", std::move(loader));
    root.SetKey("createdAt", xgcfg::Value((int64_t)c.createdAt));
    root.SetKey("lastPlayedAt", xgcfg::Value((int64_t)c.lastPlayedAt));
    root.SetKey("totalPlayTimeSec", xgcfg::Value((int64_t)c.totalPlayTimeSec));

    std::string text = xgcfg::Dump(root, true);
    std::wstring cfgPath = JoinPath(vclDir, L"instance.json");
    std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (err) *err = "无法写入 instance.json";
        return false;
    }
    out.write(text.data(), (std::streamsize)text.size());
    out.close();
    return !out.fail();
}

} // namespace vcl
