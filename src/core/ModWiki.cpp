#include "core/ModWiki.h"

#include "core/Res.h"
#include "core/Text.h"

#include <fstream>
#include <iterator>

namespace vcl {

namespace {

// "更多箱子 (Iron Chests)" → "Iron Chests"；没有括号就返回空
std::wstring ExtractEn(const std::wstring& zhcn) {
    size_t lp = zhcn.rfind(L'(');
    if (lp == std::wstring::npos) lp = zhcn.rfind(L'（');
    if (lp == std::wstring::npos) return L"";
    size_t rp = zhcn.find(L')', lp);
    if (rp == std::wstring::npos) rp = zhcn.find(L'）', lp);
    if (rp == std::wstring::npos) return L"";
    std::wstring s = zhcn.substr(lp + 1, rp - lp - 1);
    return Trim(s);
}

} // namespace

bool ModWiki::Load(const std::wstring& path) {
    entries_.clear();
    bySlug_.clear();

    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return LoadTsvBytes(bytes);
}

bool ModWiki::LoadEmbedded() {
    entries_.clear();
    bySlug_.clear();
    const void* data = nullptr;
    unsigned size = 0;
    if (!EmbeddedResource(L"modwiki/ModWiki.tsv", &data, &size) || !data || size == 0) return false;
    std::string bytes(static_cast<const char*>(data), static_cast<size_t>(size));
    return LoadTsvBytes(bytes);
}

// resource/modwiki/ModWiki.tsv：每行 "slug\tmcmod\tzhcn"，zhcn 为空表示只有 MC 百科编号。
// 比原始 JSON 小一半多，启动时也不用再逐条扫键名。
bool ModWiki::LoadTsvBytes(const std::string& bytes) {
    entries_.clear();
    bySlug_.clear();
    mcmodBySlug_.clear();
    if (bytes.empty()) return false;

    std::wstring src = Utf8ToWide(bytes);
    if (src.empty()) return false;

    size_t pos = 0;
    while (pos < src.size()) {
        size_t eol = src.find_first_of(L"\r\n", pos);
        if (eol == std::wstring::npos) eol = src.size();
        std::wstring line = src.substr(pos, eol - pos);
        pos = eol;
        while (pos < src.size() && (src[pos] == L'\r' || src[pos] == L'\n')) ++pos;
        if (line.empty()) continue;

        size_t t1 = line.find(L'\t');
        if (t1 == std::wstring::npos) continue;
        size_t t2 = line.find(L'\t', t1 + 1);
        std::wstring slug = line.substr(0, t1);
        if (slug.empty()) continue;
        std::wstring mc = t2 == std::wstring::npos ? line.substr(t1 + 1)
                                                    : line.substr(t1 + 1, t2 - t1 - 1);
        std::wstring zh = t2 == std::wstring::npos ? L"" : line.substr(t2 + 1);

        int mcmod = 0;
        size_t digits = 0;
        for (wchar_t c : mc) {
            if (c < L'0' || c > L'9') break;
            mcmod = mcmod * 10 + (int)(c - L'0');
            if (++digits > 9) { mcmod = 0; break; }
        }
        if (mcmod > 0) mcmodBySlug_[ToLower(slug)] = mcmod;

        if (zh.empty()) continue;   // 没有中文名的条目不参与汉化 / 中文搜索，但上面的编号已保留

        Entry e;
        e.slug = slug;
        e.zhcn = zh;
        e.en = ExtractEn(zh);
        e.mcmod = mcmod;
        bySlug_[ToLower(slug)] = entries_.size();
        entries_.push_back(std::move(e));
    }
    return !entries_.empty();
}

const std::wstring* ModWiki::Zh(const std::wstring& slug) const {
    auto it = bySlug_.find(ToLower(slug));
    if (it == bySlug_.end()) return nullptr;
    return &entries_[it->second].zhcn;
}

int ModWiki::Mcmod(const std::wstring& slug) const {
    auto it = mcmodBySlug_.find(ToLower(slug));
    return it == mcmodBySlug_.end() ? 0 : it->second;
}

bool ModWiki::HasCjk(const std::wstring& s) {
    for (wchar_t c : s) {
        if ((c >= 0x4E00 && c <= 0x9FFF) ||     // 基本区
            (c >= 0x3400 && c <= 0x4DBF) ||     // 扩展 A
            (c >= 0xF900 && c <= 0xFAFF))       // 兼容表意
            return true;
    }
    return false;
}

void ModWiki::ResolveZh(const std::wstring& query, std::vector<std::wstring>& slugs,
                        std::wstring& englishOut) const {
    slugs.clear();
    englishOut.clear();
    std::wstring q = Trim(query);
    if (q.empty()) return;
    std::wstring ql = ToLower(q);
    bool needEn = true;

    for (const auto& e : entries_) {
        bool hit = e.zhcn.find(q) != std::wstring::npos;
        if (!hit && !e.en.empty()) hit = ToLower(e.en).find(ql) != std::wstring::npos;
        if (!hit) continue;
        if (slugs.size() < 40) slugs.push_back(e.slug);
        if (needEn && !e.en.empty()) {
            englishOut = e.en;
            needEn = false;
        }
    }
}

} // namespace vcl
