// MainFrame.h - 主窗口（A4 现代化 + B/C/D/E 集成）
// 无边框圆角 + DWM 阴影 + 深浅主题 + 搜索/列表/状态栏 + 热键/托盘/拖放/对话框/Lua
#pragma once

#include "stdafx.h"
#include "Theme.h"
#include "AppMessages.h"
#include "AppConfig.h"
#include "Command.h"
#include "SearchEdit.h"
#include "ResultList.h"
#include "HotkeyManager.h"
#include "TrayIcon.h"
#include "LuaEngine.h"
#include "EverythingSearch.h"
#include "PluginHost.h"

#include <vector>
#include <string>
#include <unordered_map>
#include <map>
#include <mutex>
#include <thread>

// 标题栏按钮（无最小化按钮）
enum TitleButton
{
    TBT_NONE = 0,
    TBT_THEME,
    TBT_CLOSE,
};

class CMainFrame : public CWindowImpl<CMainFrame>,
                   public CMessageFilter
{
    // PluginHost 的静态服务回调（cbExecGesture/cbHintGesture 等）转发到
    // 本类的私有路由（ExecGestureRoute/FindGestureHint）
    friend class CPluginHost;

public:
    CMainFrame() {}
    virtual ~CMainFrame() {}
    // 环境变量提前扩展配置（供 Lua 执行命令遵循全局开关）
    bool GetExpandEnvVars() const { return m_cfg.expandEnvVars; }

    DECLARE_WND_CLASS(kMainFrameClass)

    // 布局基准值（96 DPI 下尺寸）；经下方 kXxx() 按 DPI 等比缩放后使用
    enum
    {
        kWidthBase   = 660,   // 对齐 UI 原型
        kHeightBase  = 452,
        kTitleHBase  = 40,    // 标题栏高
        kSearchHBase = 44,    // 搜索框高
        kStatusHBase = 40,    // 状态栏高
        kMarginBase  = 16,
        kTimerEverythingDebounce = 1,   // Everything 搜索防抖定时器 ID
    };
    // DPI 缩放后的布局尺寸（DPI 感知下等比放大，保持视觉一致）。
    // kWidth/kHeight 额外感知皮肤几何（executor minimumwidth / listitems）：
    // 皮肤未配置时严格返回基准值，内置与既有皮肤外观零变化。
    // 二者仍为 static：所有使用点（布局/标题栏绘制/DPICHANGED）自动一致。
    static int kWidth();
    static int kHeight();
    static int kTitleH()  { return Theme::S(kTitleHBase); }
    static int kSearchH() { return Theme::S(kSearchHBase); }
    static int kStatusH() { return Theme::S(kStatusHBase); }
    static int kMargin()  { return Theme::S(kMarginBase); }

    BEGIN_MSG_MAP(CMainFrame)
        MSG_WM_CREATE(OnCreate)
        MSG_WM_DESTROY(OnDestroy)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MSG_WM_PAINT(OnPaint)
        MSG_WM_LBUTTONDOWN(OnLButtonDown)
        MSG_WM_LBUTTONUP(OnLButtonUp)
        MSG_WM_MOUSEMOVE(OnMouseMove)
        MSG_WM_MOUSELEAVE(OnMouseLeave)
        MESSAGE_HANDLER(WM_CAPTURECHANGED, OnCaptureChanged)   // 捕获意外丢失时清按钮按下态
        MSG_WM_KEYDOWN(OnKeyDown)
        MSG_WM_MOUSEWHEEL(OnMouseWheel)
        MSG_WM_SETCURSOR(OnSetCursor)
        MSG_WM_SIZE(OnSize)
        MSG_WM_HOTKEY(OnHotKey)
        MSG_WM_DROPFILES(OnDropFiles)
        MSG_WM_CTLCOLOREDIT(OnCtlColorEdit)
        MSG_WM_TIMER(OnTimer)
        MSG_WM_CLOSE(OnClose)
        MESSAGE_HANDLER(WM_DPICHANGED, OnDpiChanged)   // 运行中系统 DPI 变化
        MESSAGE_HANDLER(WM_COMMAND, OnCommand)

        MESSAGE_HANDLER(WM_ALMRUN_ACTIVATE, OnActivate)
        MESSAGE_HANDLER(WM_COPYDATA, OnCopyData)   // 第二实例传入文件（发送到）
        MSG_WM_ACTIVATEAPP(OnActivateApp)   // 失去应用激活(焦点)自动隐藏（可配置）
        MSG_WM_SETFOCUS(OnSetFocus)
        MESSAGE_HANDLER(WM_ALMRUN_QUIT, OnQuit)
        MESSAGE_HANDLER(WM_ALMRUN_EDITFOCUS, OnEditFocus)
        MESSAGE_HANDLER(WM_ALMRUN_LIST_SELCHANGED, OnListSelChanged)
        MESSAGE_HANDLER(WM_ALMRUN_LIST_ACTIVATE, OnListActivate)
        MESSAGE_HANDLER(WM_ALMRUN_TRAY, OnTrayMessage)
        MESSAGE_HANDLER(WM_ALMRUN_THEMECHANGED, OnThemeChanged)
        MESSAGE_HANDLER(WM_ALMRUN_EVERYTHING_DONE, OnEverythingDone)
        MESSAGE_HANDLER(WM_ALMRUN_EVERYTHING_ICONS, OnEverythingIcons)
        MESSAGE_HANDLER(WM_ALMRUN_SCAN_DONE, OnScanDone)
        MESSAGE_HANDLER(WM_ALMRUN_PLUGIN_RESCAN, OnPluginRescan)
    END_MSG_MAP()

    BOOL CreateMainWindow();
    void ProcessCommandLine(LPCTSTR lpCmdLine);

    // Lua 命令热键（供 LuaApi 通过全局指针调用）
    void RegisterLuaCmdHotkey(int luaIdx);    // 注册 Lua 命令热键（HK_LUA_BASE+luaIdx）
    void UnregisterLuaCmdHotkey(int luaIdx);  // 注销 Lua 命令热键

    // Lua 定时器（setTimer/clearTimer，对齐原版 handler 语义）：
    // 返回 handler（lightuserdata，0=失败）；主线程 WM_TIMER 回调 Lua 函数
    void* LuaSetTimer(int intervalMs, bool oneShot, int luaRef);
    // LuaSetTimer 返回的 handler 需经 LuaClearTimer / LuaClearAllTimers 回收
    void LuaClearTimer(void* handler);
    void LuaClearAllTimers();   // 退出/重载时注销全部 Lua 定时器并释放其 registry 引用
    // Lua 手势注册（registerGesture / clearGesture，供 LuaApi 调用）：
    // 注册 seq→回调引用（同序列重复注册自动释放旧回调；序列非法返回 false 并由调用方归还引用）
    bool LuaRegisterGesture(const CString& seq, int luaRef);
    void LuaClearAllGestures(); // 退出/重载脚本时清空全部脚本级手势并释放引用
    // 释放某个 registry 引用前调用：若「上次运行」记录（Alt+L 重放 / ToggleMerry
    // 双击重跑）正持有同一个 ref，整条记录必须失效。registry 用空闲链表复用槽位，
    // ref 被 unref 后该整数会分配给后续任意 luaL_ref，重放会 CallRef 到不相干的 Lua 函数。
    void InvalidateLastRunRef(int ref);
    void OnActivateApp(BOOL bActive, DWORD dwThreadID);   // 失去激活自动隐藏（可配置）
    void ToggleMerry();        // 切换主窗口显示/隐藏
    void ReloadScripts();      // 重新加载 Lua 配置脚本（ReConfig）
    void RunConfig();          // 打开配置对话框（供 LuaApi::TestConfig 调用）

private:
    // ---- 成员 ----
    CCommandManager m_cmdMgr;
    CAppConfig      m_cfg;
    CHotkeyManager  m_hotkeys;
    std::vector<UINT> m_cmdHotkeyIds;       // 已注册的命令热键 ID（items slot + lua，统一注销）
    std::vector<long long> m_cmdHotkeySlotDbId;  // 热键 slot → items.dbId（HK_CMD_BASE+slot）
    CTrayIcon       m_tray;
    CLuaEngine      m_lua;
    CSearchEdit     m_search;
    CFont           m_searchFont;   // 搜索框字体：必须由本对象持有到控件销毁，
                                    // 否则 CFont 析构会 DeleteObject，EDIT 控件将持有悬空 HFONT
    CResultList     m_list;
    HIMAGELIST      m_il = NULL;      // 命令图标
    HICON           m_hIcon = NULL;   // 应用图标
    CEverythingSearch m_evSearch;     // Everything IPC 客户端
    std::vector<CCommand> m_evCommands;  // Everything 结果转换的临时命令（稳定存储）
    int m_evIconGen = 0;   // Everything 图标回填世代号：结果替换时自增，回填时比对，丢弃过期图标
    bool            m_evAvailable = false;  // 是否检测到 Everything 在运行
    CString         m_evSearchText;   // 当前已发出的 Everything 查询串
    CString         m_pendingEvQuery; // 防抖中的 Everything 查询串
    int             m_lastLocalCmdCount = 0;  // 最近一次过滤的本地命令条数（触发判断）
    std::vector<CCommand> m_finalPool;          // 最终命令池（查询源，稳定存储供绘制）
    std::vector<long long> m_finalPoolIds;      // final_items.id（查询命中映射）
    std::vector<int> m_finalPoolKinds;          // kind（0 用户展开 / 1 扫描 / 2 ALTRun）
    std::unordered_map<long long, size_t> m_finalIdIndex;  // finalId -> 池索引

    // Lua 定时器：name -> 系统定时器 ID / 定时器 ID -> Lua 回调引用
    std::map<UINT_PTR, int>  m_luaTimerRefs;     // timerId -> luaRef
    std::map<UINT_PTR, bool> m_luaTimerOneShot;  // timerId -> oneShot
    UINT_PTR m_luaTimerNext = 0;                 // handler 递增计数器（首个为 1，0 保留为无效）
    bool m_luaTimerBusy = false;      // 回调执行中（模态框会重入消息循环，需防重入）

    // Lua 脚本命令的工作线程。detach 后进程退出时线程仍在运行属于未定义行为，
    // 这里保留 joinable 句柄并定期回收，退出前统一等待，避免退出期崩溃。
    std::mutex              m_luaWorkersMtx;
    std::vector<std::thread> m_luaWorkers;
    void ReapLuaWorkers(bool joinAll);   // 回收已结束的 Lua 命令线程；joinAll 时等待全部结束
    static const UINT_PTR kLuaTimerBase = 0x8000;   // 避开内置定时器 ID

    std::vector<CResultEntry> m_entries;   // 当前过滤结果
    const CCommand* m_paramLockCmd = NULL; // Tab 参数模式锁定的命令（仅显示它）
    CCommand m_paramLockCmdCopy;   // 锁定时深拷贝副本：生命周期独立于 m_entries（插件命令 ownedCmd 随列表重建释放，裸指针会悬垂）
    int m_paramLockRef = 0;        // 锁定时从插件动态命令接管的 luaRef（ExitParamMode 未消费则释放；防 ApplyFilter 清理循环 unref 后失效）
    CCommand m_lastRunCmd;      // 上次成功运行的命令（Alt+L 重跑）
    bool     m_hasLastRun = false;
    std::vector<CCommand> m_pluginCommands;   // plugin_command 生成的动态命令（每次过滤重建）
    std::vector<CCommand> m_queryCmds;        // PCF_QUERY 外置插件动态结果（每次过滤重建）

    bool m_dragging = false;
    CPoint m_dragOffset;
    bool m_searchFocused = false;
    int  m_hoverBtn = TBT_NONE;
    int  m_pressedBtn = TBT_NONE;   // 标题栏按钮按下态（交互反馈：按下比悬停更深的视觉）
    int  m_capturedBtn = TBT_NONE;  // 标题栏按钮按下时捕获鼠标的按钮（区分拖动捕获）

    // ---- 鼠标手势（路由层：识别/轨迹/钩子已在 gesture 插件内）----
    // ATL CString 的 std::hash 是被删除的，unordered_map<CString,*> 无法实例化；
    // 手势数量级很小（几十以内），用带显式比较器的 std::map 即可
    struct CGestureKeyLess
    {
        bool operator()(const CString& a, const CString& b) const
            { return a.Compare(b) < 0; }
    };
    std::map<CString, long long, CGestureKeyLess> m_gestureMap; // 手势序列 → items.dbId
    std::map<CString, int, CGestureKeyLess> m_luaGestures;      // 手势序列 → Lua 回调 ref（仅会话）

    bool m_quitting = false;

    // ---- 消息处理 ----
    LRESULT OnCreate(CREATESTRUCT* lpcs);
    void    OnDestroy();
    BOOL    OnEraseBkgnd(CDCHandle dc);
    void    OnPaint(CDCHandle dc);
    void    OnLButtonDown(UINT nFlags, CPoint pt);
    void    OnLButtonUp(UINT nFlags, CPoint pt);
    void    OnMouseMove(UINT nFlags, CPoint pt);
    void    OnMouseLeave();
    LRESULT OnCaptureChanged(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);
    void    OnKeyDown(UINT nChar, UINT nRepCnt, UINT nFlags);
    BOOL    OnMouseWheel(UINT nFlags, short zDelta, CPoint pt);
    BOOL    OnSetCursor(CWindow wnd, UINT nHitTest, UINT message);
    void    OnSize(UINT type, CSize size);
    void    OnHotKey(int idHotKey, UINT nMod, UINT nVK);
    // 消息过滤器：程序内热键（Alt+配置/命令管理器/退出，仅本程序激活时有效）
    BOOL PreTranslateMessage(MSG* pMsg);
    bool IsAppHotkeyDown(UINT mod);
    void    OpenContainingFolder(bool resolveLnk = true);   // Ctrl+D 定位目标程序；false=只定位 lnk 文件位置
    void    OnDropFiles(HDROP hDrop);
    HBRUSH  OnCtlColorEdit(CDCHandle dc, CEdit edit);
    void    OnTimer(UINT_PTR nIDEvent);
    void    OnClose();
    LRESULT OnCommand(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);
    LRESULT OnDpiChanged(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);

    void OnSetFocus(CWindow wndOld);
    LRESULT OnActivate(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnCopyData(UINT, WPARAM, LPARAM, BOOL&);   // WM_COPYDATA 接收文件路径
    LRESULT OnQuit(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnEditFocus(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnListSelChanged(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnListActivate(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnTrayMessage(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnThemeChanged(UINT, WPARAM, LPARAM, BOOL&);

    // ---- 初始化 ----
    void InitTheme();
    bool ReloadSkinIfEnabled();   // 启用自定义皮肤且 skin.skn 存在时加载（覆盖内置），返回是否加载成功
    void LoadCommands();
    // 外置插件命令集刷新（PCF_COMMANDS）：收集 → 转存命令管理器 → 请求重建
    // final 池（DoScan 注入 srcId=-2）。插件 LoadAll/ApplyAll 后调用。
    void RefreshExtCommands();
    void BuildIconList();
    void CreateControls();
    void ApplySearchFont();    // 重建搜索框字体（DPI 变化后按新缩放）
    void LayoutControls();     // 依据 Get*Rect 重排子控件
    void ApplyWindowShape();   // 圆角 + DWM 阴影
    void ApplySkinGeometry();  // 皮肤几何(minimumwidth/listitems)变化时重设窗口尺寸
    void RecordRun(const CCommand* cmd);  // 启动成功后累计使用频率（cmd_stats 表）
    void ApplyTheme();
    void RegisterHotKeys();
    void UnregisterCmdHotkeys();   // 注销命令热键
    LRESULT OnEverythingDone(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnEverythingIcons(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnScanDone(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnPluginRescan(UINT, WPARAM, LPARAM, BOOL&);   // plugins 目录变化 → 自动装卸

    // ---- 鼠标手势（宿主仅保留路由：识别/轨迹/补发在 gesture 插件内）----
    // 重建手势→命令映射（命令加载/保存后调用；插件 Apply 前宿主先刷新）
    void BuildGestureMap();
    // 插件识别出序列后的执行路由（HostApi.ExecGesture 服务实现）：
    // Lua 手势 > 命令绑定 > addCommand{gesture=}；返回是否命中执行
    bool ExecGestureRoute(const CString& seq);
    // 解析手势目标命令（精确 → 宽松前缀，MatchMode 取插件配置）；命中返回 true
    bool FindGestureTarget(const CString& seq, const CCommand*& cmd) const;
    // 拖动中实时查找当前序列对应的命令名（插件轨迹提示；优先级与分派一致）
    CString FindGestureHint(const CString& seq);
    // 销毁前清空队列中未派发的自定义消息并释放其堆负载（PostMessage 所有权转移的收尾）
    void DrainPostedPayloads();

    // ---- 布局 ----
    CRect GetSearchRect() const;
    CRect GetListRect() const;
    CRect GetStatusRect() const;
    CRect GetTitleBtnRect(int btn) const;
    void DrawPaletteIcon(CDCHandle dc, const CRect& rcBtn, const CTheme& t);

    // ---- 过滤与刷新 ----
    void OnSearchChanged();
    void StartEverythingSearch();
    void ClearEverything();
    void RequestIconsForVisible();
    void ApplyFilter();
    void UpdateStatusBar();
    void RefreshListIcons();

    // ---- 动作 ----
    void LaunchSelected(bool hideAfter);
    void LaunchCommand(const CCommand* cmd, bool hideAfter);
    void LaunchLuaCommand(const CCommand* cmd, bool hideAfter);
    void RunLastCommand();       // Alt+L：重跑上次成功运行的命令
    void RunAbout();             // F1：显示关于窗口
    CString GetUserArg() const;   // 搜索框第一个空格后的内容（{%p} 用户参数）
    CString GetEffectiveUserArg();// 优先取 Tab 参数模式 ">>" 后内容，否则空格分隔
    void OnTabParamMode();         // Tab：填入命令名+">>" 进入参数模式
    void ExitParamMode();          // 退出 Tab 参数模式（清除状态并解除锁定）
    void ClearSearchBox();         // 清空搜索框并退出参数模式（唤起/启动后调用）
    void RefreshFinalPool();      // 刷新最终命令池（后台重建完成后调用）
    void LaunchByNumberKey(int n); // Ctrl+数字 快捷启动（n=0..9，相对可视顶部）
    void ShowMain(bool show);
    void ToggleMain();
    void RunCommandManager();

    // ---- 列表右键菜单 ----
    void RunAsSelectedCommand();   // 以管理员身份运行选中命令
    void EditSelectedCommand();    // 编辑选中命令（写回配置并刷新）
    void DeleteSelectedCommand();  // 删除选中命令
    void AddNewCommand();          // 添加新命令
    void RefreshCommands();
    void ApplyConfig();   // 应用行为配置（托盘显隐 / 窗口置顶）
    void HandleTrayCommand(int cmdId);
    void ExitApp();

    // ---- 标题栏 ----
    void DrawTitleBar(CDCHandle dc);
    int  HitTestTitleBtn(CPoint pt) const;
    void HandleTitleBtn(int btn);

    // ---- 绘制辅助 ----
    void DrawSearchPanel(CDCHandle dc, const CRect& rcSearch);   // 搜索框：圆角背景+聚焦边框+占位符
    void DrawStatusPanel(CDCHandle dc, const CRect& rcStatus);   // 状态栏：圆角面板+路径+操作提示
    void AddPendingPaths(const std::vector<std::wstring>& paths);
};

// 由 MainFrame.cpp 定义的全局指针，供自然语言/浏览器无关模块（如 LuaApi）访问主窗口
extern CMainFrame* g_pMainFrame;
