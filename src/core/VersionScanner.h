#pragma once
#include <string>
#include <vector>

// 版本扫描（见 docs/ARCHITECTURE.md §4.2）。
// 只读 versions\*\*.json 的头部字段，不做完整解析——classpath 求值交给 Lighty。
// 扫描必须容忍坏 JSON：坏文件跳过、不影响其它版本。

namespace vcl {

// gameDir 模式（§2.4 版本隔离）
enum class GameDirMode {
    RootDir = 0,    // 不隔离：mods/config/saves 与所有版本共享，gameDir = <Root>
    VersionDir = 1, // 版本隔离：gameDir = <Root>\versions\<folder>
    Custom = 2,     // 用户指定目录
};

// 一个已安装版本的只读描述。
struct VersionEntry {
    std::wstring folder;        // versions\ 下的目录名
    std::wstring id;            // json 内 "id"，可能不同于 folder
    std::wstring jsonPath;      // <folder>.json 的完整路径
    std::wstring jarPath;       // <folder>.jar，可为空（子版本）
    std::wstring type;          // release / snapshot / old_beta / old_alpha
    std::wstring loader;        // vanilla / fabric / quilt / forge / neoforge / optifine
    std::wstring baseVersion;   // inheritsFrom 链顶端 = 原版版本号（无则 = id）
    std::wstring mainClass;     // 主类，用于展示 / 调试
    std::wstring releaseTime;   // ISO 时间，可空
};

// .vcl\instance.json 的启动器侧配置（§3.2），缺失时按默认。
struct InstanceConfig {
    std::wstring name;              // 展示名（空 = 用 id）
    std::wstring javaPath;          // 空 = 自动探测
    int memoryMb = 4096;
    std::vector<std::wstring> jvmArgs;
    GameDirMode gameDirMode = GameDirMode::VersionDir;  // 启发式默认见 Scanner
    std::wstring customGameDir;
    std::wstring loader;
    std::wstring loaderVersion;
    long long createdAt = 0;
    long long lastPlayedAt = 0;
    long long totalPlayTimeSec = 0;
    bool present = false;           // instance.json 是否存在
};

class VersionScanner {
public:
    // 扫描一个 Root（标准 .minecraft）下的所有版本。root 下没有 versions\ 时返回空。
    std::vector<VersionEntry> Scan(const std::wstring& rootDir) const;

    // 读某个版本的实例配置；缺失时按「全部默认 + 启发式 gameDir」返回，并标记 present=false。
    InstanceConfig LoadInstance(const VersionEntry& e) const;

    // 写回实例配置（.vcl\instance.json）。返回 false 且 err 非空表示写入失败。
    bool SaveInstance(const VersionEntry& e, const InstanceConfig& c, std::string* err = nullptr) const;

    // 启发式判定默认 gameDir：版本目录下存在 mods/config/saves/options.txt 之一 → 隔离。
    static GameDirMode HeuristicGameDir(const VersionEntry& e);
};
} // namespace vcl
