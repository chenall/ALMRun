// Command.h - 命令模型（B1）
// SQLite 双表存储（items 原始命令 / final_items 最终命令）
#pragma once

#include "stdafx.h"
#include "SqliteDb.h"
#include "DirMonitor.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

// 一条命令
struct CCommand
{
    long long dbId = -1;   // SQLite items.id（-1=未落库，如 autoScan）
    long long sortId = 0;  // 排序 ID（命令管理器移位交换相邻两条；顺序=ORDER BY sortId）
    CString name;       // 显示名称（可为空，为空时用 path 文件名）
    CString path;       // 命令路径（exe / URL / 文件夹 / 系统命令）
    CString args;       // 参数
    CString workdir;    // 工作目录（对齐原版 addCommand{workDir=} / ini workDir；落库 items/final_items）
    CString hotkey;     // 快捷键字符串（如 "Alt+1"；空表示无）
    CString gesture;    // 鼠标手势序列（如 "URD" = 上右下；空表示无）
                        // 与 hotkey 同级：均能独立启动该命令，落库 items.gesture
    CString desc;       // 备注/描述（兼容原版 ALMRun desc 字段）
    bool    autoScan = false; // 自动扫描生成的命令（列表显示但不写回配置文件）
    CString group;      // 分组（"应用程序" / "命令" / "文件"）
    int     iconIdx = - 1;   // 图标在 ImageList 中的索引（-1 未提取）
    bool    isDir   = false; // 是否文件夹类型

    // Lua 函数回调引用：addCommand{cmd = function()...} 注册时，将函数存入
    // 主引擎 registry，此字段保存引用句柄（>0 表示由 Lua 函数而非 path 执行）。
    // 仅运行时存在，不落库（与 autoScan/dbId=-1 类似）。
    int     luaRef = 0;

    // 使用频率计数（cmd_stats 表回填；orderByFrequency 开启时组内按其降序排）。
    // 仅运行时存在，不落库：DoScan 从统计表读回，final_items 重建不影响。
    int     runCount = 0;

    // Lua addCommand 注册的动态命令（仅会话内存，不落库；SaveCommands 跳过）
    bool    fromLua = false;

    // ---- 外置 DLL 插件提供的命令（ALMRUN_PCF_COMMANDS，会话内存）----
    // 与 Lua 动态命令同级：经 DoScan 注入 final_items（srcId=-2）参与搜索与
    // 执行，但不属于用户命令清单。静态命令（path 非空）复用宿主启动路由；
    // 回调命令（path 空）由 LaunchCommand 分发回插件 ExecuteCommand(extCmdId)。
    // ext_plugin/ext_cmd_id 落 final_items 附加列（仅缓存用途，items 不写）。
    bool    fromExtPlugin = false;
    CString extPlugin;    // 来源插件稳定名（如 "cmdsample"）
    CString extCmdId;     // 插件命令 id（回调执行凭据）

    // 完整命令行（含参数）
    CString GetCmdLine() const
    {
        CString s = path;
        if (!args.IsEmpty())
            s += _T(" ") + args;
        return s;
    }

    // 用于列表描述行的文本（路径或命令）
    CString GetDescription() const
    {
        return GetCmdLine();
    }
};

// 生成使用频率统计表的关联 key（配合 SqliteDb::RunOnce / cmd_stats 表）：
//   用户/ALTRun 命令（dbId>0，items 稳定主键）："i" + dbId
//     —— 编辑改名/换路径后频率记录跟着 ID 不丢；
//   其余有 path 的（目录扫描 srcId=0 / Everything / Lua path 命令 srcId<0）：
//     "p" + 小写 UTF-8(path + ' ' + args) —— 同一文件从不同入口启动热度合流；
//   纯 Lua 函数回调命令（path 空）："n" + 小写 UTF-8(name)。
// 仅对 ASCII 做小写化（不动 >=0x80 字节，避免破坏 UTF-8 序列）。
inline std::string BuildRunKey(const CCommand& c)
{
    auto lowerUtf8 = [](const CString& s) -> std::string {
        if (s.IsEmpty())
            return std::string();
        int n = ::WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
        if (n <= 0)
            return std::string();
        std::string out(static_cast<size_t>(n - 1), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, s, -1, &out[0], n, NULL, NULL);
        for (char& ch : out)
            if (ch >= 'A' && ch <= 'Z')
                ch = static_cast<char>(ch + 32);
        return out;
    };
    if (c.dbId > 0)
        return "i" + std::to_string(c.dbId);
    if (!c.path.IsEmpty())
        return "p" + lowerUtf8(c.path) + " " + lowerUtf8(c.args);
    return "n" + lowerUtf8(c.name);
}

// 命令管理器：读写 SQLite 数据库（单表 items，kind 区分命令/目录）
class CCommandManager
{
public:
    CCommandManager();

    // SQLite 数据库文件 exe\config\almrun.db（自动创建目录）
    static CString GetDbPath();

    // 配置文件目录（默认 exe 所在目录）
    static CString GetConfigDir();

    // ALMRun.ini 读取路径：优先 exe\config，其次 exe（兼容旧部署）
    static CString GetConfigIniPath();
    // ALMRun.ini 写入路径：exe\config（自动创建 config 目录）
    static CString GetConfigIniPathForWrite();

    // 皮肤目录（exe\config，与 INI/DB 同目录），调用时自动创建，用于写入/复制皮肤及素材
    static CString GetSkinDir();
    // 皮肤写入路径：固定 exe\config\skin.skn（自动创建 config 目录）。
    // 选择/浏览皮肤时使用，绝不回退到 exe 根目录。
    static CString GetSkinWritePath();
    // 皮肤加载解析路径：优先 exe\config\skin.skn，回退 exe\skin.skn（兼容旧部署）；
    // 都不存在时返回 exe\config\skin.skn。仅在加载皮肤时使用，勿用于展示/清除判定。
    static CString GetSkinLoadPath();
    // 旧部署遗留的皮肤路径 exe\skin.skn（仅用于兼容读取与清理残留，不用于写入）
    static CString GetSkinLegacyPath();

    // ---- SQLite 目录规则（items kind=1；行号=按 seq 排序后的下标）----
    void LoadDirs(int& dirCount,
                  std::vector<int>& sections,
                  std::vector<CString>& paths,
                  std::vector<CString>& includes,
                  std::vector<CString>& excludes,
                  std::vector<int>& subs);
    int  AppendDir(const CString& path, const CString& include,
                   const CString& exclude, int sub);
    bool EditDir(int row, const CString& path, const CString& include,
                 const CString& exclude, int sub);
    bool DeleteDir(int row);

    // SQLite 连接（主线程使用；后台刷新另建连接）
    SqliteDb& Db() { return m_db; }

    // 加载命令到只读 items 缓存（DB 为唯一权威）
    bool Load();

    // 命令管理器保存编辑缓冲：写 DB（固定 id+sortId）+ 刷新只读缓存 + 请求重建
    bool SaveItems(const std::vector<CCommand>& items);

    // 只读 items 缓存（DB 镜像；供热键/命令管理器初始显示）
    const std::vector<CCommand>& GetAll() const { return m_items; }

    // 对齐原版 DuplicateCMD：检查添加命令与已有命令的重名/热键重复。
    // existing=已有命令列表；nc=待添加（须已按来源设好 fromLua）；dupOk=DuplicateCMD(允许重名)。
    // 重名仅在同命名空间内互查且对称：Lua(CMDS) 动态命令与普通 items 命令互不冲突
    // （对齐原版 CMDS 规则）；热键无论类型总查全部。
    // 返回空串=通过，否则为中文冲突描述。
    static CString CheckAddConflict(const std::vector<CCommand>& existing,
                                    const CCommand& nc, bool dupOk);
    // DuplicateCMD 配置（AddLuaCommand 重名/热键检查用）
    void SetDuplicateCmd(bool ok) { m_dupCmd = ok; }

    // 按固定 items.id 取命令（热键触发 O(1)；不存在返回 NULL）
    const CCommand* GetById(long long id) const;

    // 计算追加到末尾时应使用的 sortId（当前最大 sortId + 1）。
    // 统一「命令管理器添加/导入」与「主界面拖放/快速添加」两条路径的排序语义：
    // 避免新命令因 sortId 保持 0 而排到列表最前，也避免 size()+1 在删除过命令
    // 后与已有 sortId 重复。
    static long long NextSortId(const std::vector<CCommand>& items);

    // 添加命令（写 DB + 刷新缓存 + 重建）；返回新固定 id（失败 -1）
    long long Add(const CCommand& cmd);
    // 按固定 id 删除/更新命令（写 DB + 刷新缓存 + 重建）
    bool RemoveById(long long id);
    bool UpdateById(long long id, const CCommand& cmd);

    // Lua addCommand 注册：仅进 m_luaCmds（不落库、不碰 items），
    // 由 DoScan 注入 final_items 并触发后台重建。返回 m_luaCmds 下标。
    int  AddLuaCommand(const CCommand& cmd);
    // 按 lua 下标取 Lua 命令（热键触发用；锁保护，值拷贝返回避免悬垂；返回是否存在）
    bool GetLuaCommandByIdx(int idx, CCommand& out) const;
    // 按手势序列精确查找 Lua 命令（addCommand{gesture=} 用；返回 m_luaCmds 下标，-1 表示无）。
    // seqNorm 必须已归一化（大写、无空白）。线性扫描：Lua 命令量级小，手势触发频率低。
    int  FindLuaCommandByGesture(const CString& seqNorm) const;
    // 拷贝当前全部 Lua 命令（锁保护；重新注册热键用）
    void GetLuaCommands(std::vector<CCommand>& out) const;
    // 清空全部 Lua 命令并返回旧列表（重载脚本前调用；锁保护；调用方负责释放 luaRef）
    void ClearLuaCommands(std::vector<CCommand>& out);

    // ---- 外置插件命令集（ALMRUN_PCF_COMMANDS 插件提供；会话内存）----
    // 宿主在插件 LoadAll/ApplyAll 后于主线程收集（PluginHost::CollectExtCommands）
    // 并转存此处；DoScan 重建 final_items 时注入（srcId=-2）。SetExtCommands
    // 以空集调用 = 清空（如插件卸载/提供零命令）。
    void SetExtCommands(std::vector<CCommand> cmds);
    // ---- 后台最终命令重建（final_items：变量展开用户命令 + 目录扫描生成）----
    // 启动后台线程（幂等）；周期默认 30s（SetScanInterval 可配置）+ 改动触发
    void StartBackgroundScan();
    // 停止后台线程并 join（程序退出前调用）
    void StopBackgroundScan();
    // 命令/目录改动后请求立即重建
    void RequestRescan();
    // 设置后台刷新周期（秒，默认 30）
    void SetScanInterval(int sec) { m_scanIntervalSec = sec; }
    // 读取最终命令池快照（锁保护拷贝）；out 中 cmd.dbId=srcId，finalIds/kinds 并行
    void GetFinalItems(std::vector<CCommand>& out,
                       std::vector<long long>& finalIds,
                       std::vector<int>& kinds) const;
    // 设置宿主窗口（重建完成通知刷新用）
    void SetScanHost(HWND hwnd) { m_scanHost.store(hwnd); }

private:
    std::vector<CCommand> m_items;                     // 只读 items 缓存（DB 镜像）
    std::unordered_map<long long, size_t> m_itemsById; // items.id → m_items 下标（热键 O(1)）
    SqliteDb m_db;   // 主线程连接（Load/Save/目录规则）

    void ReloadItems();      // 从 DB 刷新只读缓存 + 重建 id 映射
    void BuildIdIndex();     // 重建 m_itemsById

    // 后台最终命令重建
    mutable SRWLOCK m_scanLock = SRWLOCK_INIT;
    std::vector<CCommand> m_finalItems;    // 最终命令池（worker 写，锁保护）
    std::vector<long long> m_finalIds;     // final_items.id（查询命中映射）
    std::vector<int> m_finalKinds;         // kind（0 用户展开 / 1 扫描）
    std::vector<CCommand> m_luaCmds;       // Lua addCommand 注册的命令（运行时不落库，仅会话内存）
    std::vector<CCommand> m_extCmds;       // 外置插件命令集（主线程写入，DoScan 读）
    bool m_dupCmd = false;                 // DuplicateCMD 配置（对齐原版：false=禁止重名）
    int m_scanIntervalSec = 30;            // 后台刷新周期（秒）
    int m_scanMinIntervalMs = 1000;        // 目录变化触发的最小重扫间隔（毫秒，防风暴）
    std::atomic<long long> m_lastScanMs{0}; // 上次 DoScan 完成时刻（steady_clock 毫秒）
    std::thread m_worker;
    std::atomic<bool> m_workerRunning{false};
    std::atomic<bool> m_scanDirty{false};
    std::condition_variable m_scanCv;
    std::mutex m_scanMtx;
    std::atomic<HWND> m_scanHost{ NULL };   // worker 写 / 主线程读：原子避免数据竞争
    CDirMonitor m_monitor;   // 目录变化被动监测（* 前缀目录）
    void WorkerLoop();
    void DoScan();
};
