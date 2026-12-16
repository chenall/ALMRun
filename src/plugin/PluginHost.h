// PluginHost.h - 外置插件宿主：扫描/加载 plugins\*\*.dll，分发生命周期
//
// 宿主侧只做四件事：
//   1. LoadAll：枚举 exe\plugins\<name>\<name>.dll → AlmrunGetPlugin → Init
//   2. ApplyAll：配置/命令变化时通知全部插件重读自持配置
//   3. CollectExtCommands：按能力位收集命令提供者插件（PCF_COMMANDS）的命令集
//   4. QueryPlugins：输入过滤时把原文分发给动态查询插件（PCF_QUERY）并合并
//   5. AutoRescan：轮询 plugins 目录清单变化 → 主线程消息 → 自动装卸（Phase 3）
//   6. UnloadAll：退出时 Shutdown + FreeLibrary
//
// 宿主服务（ExecGesture/HintGesture/...）实现见 PluginHost.cpp —— 通过
// g_pMainFrame 转发，避免在头文件里引入 MainFrame.h 依赖环。
// 插件类型识别一律按 kinds 能力位，不按插件名硬编码（gesture 仅在路由层
// 缓存 MatchMode 时按目录读 ini，属配置约定而非类型分支）。
#pragma once

#include "stdafx.h"

#include "../../plugin_api/AlmrunPluginApi.h"   // 文件在 src/plugin/，../../ = 仓库根

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct CCommand;   // Command.h（PluginHost.cpp 内 include，避免头依赖扩散）

// 单条插件状态（宿主侧管理 UI 用）：目录发现即记一条，含禁用/加载失败
struct CPluginStatus
{
    CString name;         // 目录名（稳定标识）
    CString displayName;  // 加载成功后的显示名（失败时为空，UI 用 name 兜底）
    DWORD   kinds;        // 加载成功后的能力位（失败/禁用为 0）
    bool    enabled;      // 宿主 ini [plugins] 启用位（缺省启用）
    bool    loaded;       // 是否已成功加载（在 m_plugins 中）
    CString error;        // 加载失败原因（空 = 正常/禁用无错误）
    DWORD   apiVer = 0;   // 插件声明契约版本（强绑定：成功加载者 == ALMRUN_PLUGIN_API_VER）
    DWORD   pluginVer = 0;// 插件自身产品版本（0 = 未声明）
};

class CPluginHost
{
public:
    static CPluginHost& Get();

    // 主窗口就绪后调用（MainFrame OnCreate 尾部）。扫描并 Init 全部插件。
    void LoadAll(HWND hMainWnd);
    // 退出时调用（MainFrame OnDestroy / OnFinalMessage）。
    void UnloadAll();

    // 配置或命令映射变化：通知全部插件 Apply（幂等，插件内部自行判开销）。
    void ApplyAll();

    // ---- 插件可管理性（宿主侧，不改插件契约）----
    void SetSafeMode(bool on)          { m_safeMode = on; }    // -safe-mode 跳过全部插件
    bool SafeMode() const              { return m_safeMode; }
    // 启用/禁用指定插件（写 ALMRun.ini [plugins]；不即时装卸，下次 ReloadIfDirty 生效）。
    // 返回是否已修改。
    bool SetPluginEnabled(const wchar_t* name, bool enabled);
    bool IsPluginEnabled(const wchar_t* name) const;   // 读 ini（缺省启用）
    // 若启用位集合有变更：UnloadAll + LoadAll（即时生效）；无变更则仅 ApplyAll。
    // 返回是否发生了重载。
    bool ReloadIfDirty(HWND hMainWnd);
    // 全部插件状态（目录发现记录，含禁用/失败）。调用方每次查询后持有快照。
    const std::vector<CPluginStatus>& GetStatus() const { return m_status; }
    // 是否某插件已加载（m_plugins 中）
    bool IsPluginLoaded(const wchar_t* name) const;

    // ---- 按能力位的通用分发 ----
    // 是否存在指定名字的插件（命令编辑区录制手势入口先探测 gesture）。
    bool HasPlugin(const wchar_t* name) const;
    // [PCF_CONFIG] 参数配置对话框「设置…」。无该能力返回 false。
    bool ShowConfig(const wchar_t* name, HWND parent);
    // [PCF_CONFIG] 枚举可配置插件（ConfigDlg 通用入口：0 个隐藏按钮、
    // 1 个直开、多个弹菜单）。names/displays 按加载顺序填充。
    size_t GetConfigPlugins(std::vector<CString>& names,
                            std::vector<CString>& displays) const;
    // [PCF_PAGE] 枚举内嵌配置页插件（宿主「插件设置」宿主对话框左侧列表）。
    // v3 契约；与 GetConfigPlugins（弹窗式 CONFIG）互斥能力，可并存。
    size_t GetConfigPages(std::vector<CString>& names,
                          std::vector<CString>& displays) const;
    // [PCF_PAGE] 在宿主容器子窗口 hwndPage 内创建插件配置页（见契约头注释：
    // 页面控件由插件建、生命周期随容器）。插件无 PAGE 能力/入口缺失返回 false。
    bool CreateConfigPage(const wchar_t* name, HWND hwndPage);
    // [PCF_GESTURE] 命令编辑区「录制手势」。成功 out = 规范化序列；取消/无能力返回 false。
    bool RecordGesture(const wchar_t* name, HWND parent, CString& out);

    // [PCF_COMMANDS] 收集全部命令提供者插件的当前命令集（主线程调用；
    // MainFrame 在 LoadAll/ApplyAll 后调用并转存命令管理器，随 DoScan 注入
    // final 池）。静态命令带 path 走宿主启动路由；回调命令仅带 extPlugin/extCmdId。
    void CollectExtCommands(std::vector<CCommand>& out);
    // [PCF_COMMANDS] 回调命令执行（LaunchCommand 分支）。插件缺失/无能力/未处理返回 false。
    bool ExecuteExtCommand(const wchar_t* pluginName, const wchar_t* cmdId);

    // [PCF_QUERY] 动态查询：把 text 原样分发给声明 QUERY 的插件，
    // 收集其返回的命令项（跨插件按 score 降序稳定合并；每插件至多 16 条、
    // 总计至多 48 条，超限静默截断）。out 元素已转为 CCommand（带
    // fromExtPlugin/extPlugin/extCmdId/autoScan 标记，回调命令 path 为空）。
    // 返回参与响应的插件数（0 = 无 QUERY 插件或无命中）。主线程调用——
    // 契约要求插件 Query 同步且轻量，宿主在每次输入过滤时调用一次。
    int  QueryPlugins(const wchar_t* text, std::vector<CCommand>& out);

    // 路由层用：手势 MatchMode（0=精确 1=宽松）。LoadAll/ApplyAll 时从
    // plugins\gesture\gesture.ini 缓存（宿主代读插件配置，见 GetPluginInt）。
    int  GestureMatchMode() const { return m_gestureMatchMode; }

    // ---- 运行时 Rescan（Phase 3：plugins 目录变化自动装卸，无需重启/手动重载）----
    // 后台线程周期轮询 plugins\* 清单签名（目录名 + 启用位 + <name>.dll 的
    // 尺寸/写入时间），发现变化并经主窗口消息触发主线程重载。主线程卸载/
    // 加载全部插件（契约要求插件回调都在主线程），随后调用方刷新命令池。
    // safe-mode 下 StartAutoRescan 为无操作。StopAutoRescan 幂等（进程退出前
    // 调用并 join，避免线程在模块卸载期跑）。
    void StartAutoRescan();
    void StopAutoRescan();
    // 主线程（WM_ALMRUN_PLUGIN_RESCAN 处理器）：清单签名有变化则 UnloadAll+
    // LoadAll 并复位基线，返回是否发生了重载。模态 UI 打开期间跳过（见
    // SetUiBusy），由轮询线程在下一稳定周期自动重试。
    bool RescanPlugins(HWND hMainWnd);
    // 模态 UI 占用计数（配置/插件管理等对话框打开期间为 true，抑制自动重载，
    // 防止把正在弹对话框的插件模块 FreeLibrary）。幂等累计，需成对调用。
    void SetUiBusy(bool busy) { m_uiBusy += busy ? 1 : -1; if (m_uiBusy < 0) m_uiBusy = 0; }

private:
    CPluginHost() : m_gestureMatchMode(0), m_safeMode(false),
                    m_pluginConfigDirty(false) {}

    struct Plugin
    {
        HMODULE          hLib;
        AlmrunPluginApi* api;
        DWORD            kinds;    // 加载时按指针完整性裁剪后的能力位
        DWORD            apiVer;   // 插件契约版本（强绑定：恒 == ALMRUN_PLUGIN_API_VER）
        DWORD            pluginVer;// 插件自身产品版本（0=未声明）
    };
    Plugin* Find(const wchar_t* name);
    void RefreshCachedConfig();   // 从插件 ini 刷新宿主路由需要的缓存值
    void UpdateStatus(const wchar_t* name, bool enabled, bool loaded,
                      DWORD kinds, const wchar_t* error,
                      DWORD apiVer = 0, DWORD pluginVer = 0);   // 新增/更新状态记录
    void SyncRescanBaseline();   // 重载成功后以当前清单签名同步基线（防自动 Rescan 误报）

    // ---- Rescan 实现（见 .cpp）----
    std::string BuildPluginSignature();          // 插件清单签名（worker/主线程两处用；内部锁无关，
                                                 // 由调用方保证与 m_loadedSig 比较时的一致性）
    void WatchLoop();                            // 轮询线程体
    static unsigned __stdcall WatchThreadEntry(void* p);

    std::vector<Plugin>      m_plugins;
    std::vector<CPluginStatus> m_status;   // 目录发现记录（含禁用/失败）
    std::atomic<HWND>        m_hMainWnd{ NULL };   // 主线程写 / worker 读（原子，避免退出期竞争）
    int                      m_gestureMatchMode;   // 缓存：手势 MatchMode
    bool                     m_safeMode;           // -safe-mode 命令行
    bool                     m_pluginConfigDirty;  // 启用位集合本会话有变更

    // ---- Rescan 状态 ----
    std::thread      m_watchThread;          // 轮询线程（StartAutoRescan 启动）
    std::atomic<bool> m_watchRunning{ false };
    std::mutex       m_sigMtx;               // 保护 m_loadedSig/m_rescanPending
    std::string      m_loadedSig;            // 上次成功 LoadAll 的清单签名（基线）
    bool             m_rescanPending = false;// worker 已上报待主线程处理
    int              m_watchIntervalMs = 1500;
    int              m_uiBusy = 0;           // 模态 UI 占用计数（主线程）

    // ---- 宿主服务表（实现见 .cpp，通过 g_pMainFrame 转发）----
    static HWND  WINAPI cbMainWnd(AlmrunHostCtx ctx);
    static BOOL  WINAPI cbExecGesture(AlmrunHostCtx ctx, const wchar_t* seq);
    static BOOL  WINAPI cbHintGesture(AlmrunHostCtx ctx, const wchar_t* seq,
                                      wchar_t* buf, DWORD cchBuf);
    static int   WINAPI cbGetPluginInt(AlmrunHostCtx ctx, const wchar_t* pluginName,
                                       const wchar_t* section, const wchar_t* key,
                                       int defVal);
    static void  WINAPI cbLog(AlmrunHostCtx ctx, const wchar_t* msg);
    static void  WINAPI cbGetPluginDataDir(AlmrunHostCtx ctx, const wchar_t* pluginName,
                                           wchar_t* buf, DWORD cchBuf);

    // 组装宿主服务表（取上面私有回调的地址，故必须是成员函数）
    static AlmrunHostApiT MakeHostApi();
};
