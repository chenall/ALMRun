// MainFrame.cpp - 主窗口全部实现
#include "stdafx.h"
#include "MainFrame.h"
#include "SystemServices.h"
#include "PinyinFilter.h"
#include "Skin.h"
#include "CmdManagerDlg.h"
#include "ConfigDlg.h"
#include "AddCmdDlg.h"
#include "AboutDlg.h"
#include "IniUtil.h"
#include "GestureSeq.h"
#include "resource.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <thread>
#include <unordered_map>
#include <tlhelp32.h>

namespace {
// 进程检测/激活逻辑已统一移入 SystemServices（FindProcessByName/
// ActivateProcessWindow/CheckSingleProc），供唯一进程（? 前缀）使用。

}   // namespace


// 全局命令管理器（供 Lua addCommand 使用）
CCommandManager* g_pCommandManager = NULL;

// 全局主窗口（供 LuaApi 动态注册命令热键 / 触发回调使用）
CMainFrame* g_pMainFrame = NULL;

// 应用图标
static HICON LoadAppIcon()
{
    return (HICON)::LoadImage(_Module.GetResourceInstance(),
                              MAKEINTRESOURCE(IDI_MAIN_ICON),
                              IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
}

// 取路径的文件名部分（不含目录）
static CString FileNameOf(const CString& path)
{
    int p = path.ReverseFind(_T('\\'));
    if (p < 0)
        return path;
    return path.Mid(p + 1);
}

// 展开环境变量（标准展开：内置变量 + 系统环境变量）
static void ExpandEnvFull(CString& full)
{
    full = SystemServices::ExpandEnv(full);
}

// ============================================================
// 皮肤感知的窗口尺寸（executor minimumwidth / listitems）
// 未配置皮肤几何（字段==0）时严格返回基准值 -> 内置主题与既有皮肤外观零变化。
// ============================================================
int CMainFrame::kWidth()
{
    const CTheme& t = Theme::Get();
    int base = Theme::S(kWidthBase);
    if (t.skinMinWidth <= 0)
        return base;
    // minimumwidth 是 unscaled 客户端宽：按 DPI 缩放后与基准取大
    // （ALMRun 窗口不可手动缩放，故按"最小宽"语义直接作为实际宽度下限）
    int want = (int)(t.skinMinWidth * t.dpiScale + 0.5f);
    int w = (want > base) ? want : base;
    int maxW = ::GetSystemMetrics(SM_CXFULLSCREEN);   // 超屏保护
    if (maxW > 0 && w > maxW)
        w = maxW;
    return w;
}

int CMainFrame::kHeight()
{
    const CTheme& t = Theme::Get();
    if (t.skinListItems <= 0)
        return Theme::S(kHeightBase);
    // 固定装饰高（与 GetSearchRect/GetListRect/GetStatusRect 的边距保持一致）：
    // 标题栏 + 搜索框上下间距 S(6)*2 + 搜索框 + 状态栏 + 底部间距 S(10)
    int chrome = kTitleH() + kSearchH() + kStatusH()
                 + Theme::S(6) * 2 + Theme::S(10);
    int h = chrome + t.skinListItems * t.itemHeight;  // itemHeight 已在皮肤解析时缩放
    int maxH = ::GetSystemMetrics(SM_CYFULLSCREEN);   // 超屏保护
    if (maxH > 0 && h > maxH)
        h = maxH;
    return h;
}

// ============================================================
// 创建
// ============================================================
BOOL CMainFrame::CreateMainWindow()
{
    const DWORD dwExStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_ACCEPTFILES;
    const DWORD dwStyle   = WS_POPUP;

    RECT rc = { 0, 0, kWidth(), kHeight() };
    DbgLog(_T("[MF] CreateMainWindow: calling Create\n"));
    HWND hWnd = Create(NULL, &rc, _T("ALMRun"), dwStyle, dwExStyle);
    if (hWnd == NULL)
        return FALSE;
    DbgLog(_T("[MF] CreateMainWindow: window created\n"));

    // Per-Monitor：按窗口所在显示器 DPI 校正缩放与窗口尺寸
    // （创建时若落在副屏，按副屏 DPI 布局；Win7 回退系统 DPI）
    Theme::SetScaleFor(m_hWnd);
    SetWindowPos(NULL, 0, 0, kWidth(), kHeight(),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    // 校正后重建搜索框字体并重绘（OnCreate 中控件已用初始 scale 创建）
    ApplySearchFont();
    Invalidate();

    // 未开启“记忆窗口位置”时居中；开启时由 OnCreate 恢复上次位置
    if (!m_cfg.saveWinPos)
        CenterWindow();
    return TRUE;
}

LRESULT CMainFrame::OnCreate(CREATESTRUCT* /*lpcs*/)
{
    // 初始化顺序（置顶由 ApplyConfig 按 stayOnTop 配置控制）
    m_hIcon = LoadAppIcon();
    if (m_hIcon == NULL)
        m_hIcon = (HICON)::LoadImage(NULL, IDI_APPLICATION,
                                     IMAGE_ICON, 32, 32, LR_SHARED);

    DbgLog(_T("[MF] OnCreate: icon loaded\n"));
    m_cfg.Load();   // 先加载配置：InitTheme 需读取 useCustomSkin 决定是否应用皮肤
    InitTheme();
    // Acrylic 毛玻璃已默认关闭：半透明背景会使 GDI ClearType 文字产生彩色杂边/
    // 重影（见截图故障）。背景改用不透明渐变自绘质感，文字清晰。
    // 如需开启毛玻璃，将下方改为 true 并处理文字抗锯齿（灰度而非次像素）。
    // if (Theme::CanAcrylic() && Theme::EnableAcrylic(m_hWnd, true))
    //     Theme::Get().acrylic = true;
    DbgLog(_T("[MF] OnCreate: theme loaded\n"));
    ApplyConfig();   // 按配置应用托盘显隐 / 窗口置顶
    m_list.SetIndexFrom0to9(m_cfg.indexFrom0to9 != 0);   // 数字索引模式（角标显示）

    // 记忆窗口位置（原版 SaveWinPos）：恢复上次退出时的位置
    bool restored = false;
    if (m_cfg.saveWinPos)
    {
        CString ini = CCommandManager::GetConfigIniPath();
        int left = ::IniReadInt(_T("window"), _T("WinLeft"), -1, ini);
        int top  = ::IniReadInt(_T("window"), _T("WinTop"),  -1, ini);
        if (left >= 0 && top >= 0)
        {
            int vLeft = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
            int vTop  = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
            int vW    = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
            int vH    = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
            bool onscreen = (left >= vLeft && left < vLeft + vW &&
                             top  >= vTop  && top  < vTop  + vH);
            if (onscreen)
            {
                ::SetWindowPos(m_hWnd, NULL, left, top, 0, 0,
                               SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                restored = true;
            }
        }
        if (!restored)
            CenterWindow();   // 首次启用/上次位置失效时仍居中
    }

    LoadCommands();
    DbgLog(_T("[MF] OnCreate: commands loaded (%d)\n"),
           (int)m_cmdMgr.GetAll().size());
    BuildIconList();
    DbgLog(_T("[MF] OnCreate: icons built\n"));
    CreateControls();
    DbgLog(_T("[MF] OnCreate: controls created\n"));
    ApplyWindowShape();
    ApplyTheme();

    // 空格键启动开关（配置 spaceKey）同步到搜索框
    m_search.SetSpaceLaunch(m_cfg.spaceKey);

    // 全局热键
    RegisterHotKeys();

    // 鼠标手势：宿主先建「序列 → 命令」映射，再加载插件（gesture.dll 的
    // Init 自读 plugins\gesture\gesture.ini 并装钩子；识别/轨迹全在插件内）
    BuildGestureMap();
    CPluginHost::Get().LoadAll(m_hWnd);
    RefreshExtCommands();   // 命令提供者插件（PCF_COMMANDS）命令集注入 final 池
    CPluginHost::Get().StartAutoRescan();   // plugins 目录变化 → 运行时自动装卸


    // 托盘由 ApplyConfig 统一管理（OnCreate 已调用，此处不再重复添加）

    // Everything IPC 客户端（失败不阻塞主程序）
    m_evSearch.Init(m_hWnd);
    m_evAvailable = CEverythingSearch::IsRunning();

    // Lua 扩展
    if (m_lua.Init())
        m_lua.LoadConfigScripts();
    DbgLog(_T("[MF] OnCreate: lua init done\n"));

    // 拖放
    ::DragAcceptFiles(m_hWnd, TRUE);

    // 初始显示状态由 App 通过 ProcessCommandLine / ShowWindow 决定
    return 0;
}

void CMainFrame::InitTheme()
{
    // 默认按系统偏好（Win10/11）或深色（Win7）
    CTheme& t = Theme::Get();
    t.Load(Theme::SystemPrefersDark());
    // 加载自定义皮肤（启用且 config\skin.skn 存在时覆盖内置主题）
    ReloadSkinIfEnabled();
}

// 启用自定义皮肤且 config\skin.skn 存在时加载（覆盖内置主题色）；返回是否加载成功
bool CMainFrame::ReloadSkinIfEnabled()
{
    if (!m_cfg.useCustomSkin)
        return false;
    CString skinPath = CCommandManager::GetSkinLoadPath();
    if (::GetFileAttributes(skinPath) == INVALID_FILE_ATTRIBUTES)
        return false;
    return Skin::Load(skinPath);
}

void CMainFrame::LoadCommands()
{
    m_cmdMgr.Load();
    g_pCommandManager = &m_cmdMgr;
    g_pMainFrame = this;
    // DuplicateCMD 去重配置（对齐原版；AddLuaCommand 重名/热键检查用）
    m_cmdMgr.SetDuplicateCmd(m_cfg.duplicateCmd);
    // 后台最终命令重建：不阻塞启动，定期刷新最终命令池
    m_cmdMgr.SetScanHost(m_hWnd);
    m_cmdMgr.SetScanInterval(m_cfg.scanIntervalSec);
    m_cmdMgr.StartBackgroundScan();
    RefreshFinalPool();
    BuildGestureMap();   // 命令加载后重建手势→命令映射
}

void CMainFrame::RefreshExtCommands()
{
    std::vector<CCommand> ext;
    CPluginHost::Get().CollectExtCommands(ext);
    m_cmdMgr.SetExtCommands(std::move(ext));
    m_cmdMgr.RequestRescan();   // 后台重建 final_items 时注入（srcId=-2）
}

void CMainFrame::BuildIconList()
{
    // 获取系统大图标列表（SHGetImageList, 32x32）
    HIMAGELIST hil = NULL;
    if (::SHGetImageList(SHIL_LARGE, IID_IImageList, (void**)&hil) == S_OK)
        m_il = hil;

    // 图标索引已由 DoScan 重建 final_items 时经 LookupSysIcon 写入 DB，
    // 随 LoadFinal 读入 finalPool；此处仅需准备系统图标列表供绘制。
}

void CMainFrame::CreateControls()
{
    // 搜索框（位置/尺寸取布局矩形，避免 0x0 不可见）
    CRect rcSearch = GetSearchRect();
    m_search.CreateSearchEdit(m_hWnd, rcSearch.left, rcSearch.top,
                              rcSearch.Width(), rcSearch.Height(), 1);
    ApplySearchFont();   // 按当前 DPI 设置搜索框字体
    m_search.SetPlaceholder(_T("输入名称或拼音首字母搜索…"));
    // 启用 EN_CHANGE 通知（实时过滤）
    m_search.SetEventMask(ENM_CHANGE);

    // 结果列表
    CRect rcList = GetListRect();
    m_list.CreateList(m_hWnd, rcList.left, rcList.top,
                      rcList.Width(), rcList.Height());
    m_list.SetImageList(m_il);
    // 列表获得焦点时转回搜索框（保证文字输入焦点永远在搜索框）
    m_list.SetFocusPartner(m_search.m_hWnd);

    // 初始过滤
    ApplyFilter();
    // 显示后按最新客户区重排子控件
    LayoutControls();
}

// 重建搜索框字体（按当前 DPI/皮肤 fontsize 计算字号；
// CreateControls、DPI 变化、主题/皮肤热切换（ApplyTheme）后调用）
void CMainFrame::ApplySearchFont()
{
    if (!m_search.m_hWnd)
        return;
    // 皮肤 fontsize 指定时按 DPI 缩放；否则内置默认 18px（Theme::InputFontPx）
    int px = Theme::InputFontPx();
    // 字体必须由成员长期持有：局部 CFont 在函数返回时析构并 DeleteObject，
    // 会导致 EDIT 控件持有已销毁的 HFONT（绘制/测量用到即未定义行为）。
    if (m_searchFont.m_hFont)
    {
        m_search.SetFont(NULL);          // 先解除控件引用，再销毁旧字体
        m_searchFont.DeleteObject();
    }
    if (Theme::CreateSkinFont(m_searchFont, px, FW_NORMAL, _T("Microsoft YaHei")) &&
        m_searchFont.m_hFont)
        m_search.SetFont(m_searchFont);
    // 文字左右边距（与占位符左对齐；DPI 变化时同步更新）
    m_search.SetMargins(Theme::S(14), Theme::S(8));
    // 按新字体行高收缩控件高度并垂直居中，避免文字偏上
    m_search.MoveInRect(GetSearchRect());
}

void CMainFrame::ApplyWindowShape()
{
    CTheme& t = Theme::Get();
    if (t.acrylic)
    {
        // Acrylic 模式：不 SetWindowRgn（避免与毛玻璃冲突），
        // 交给系统圆角（Win11 圆角偏好；Win10 由 Acrylic 自身圆角）
        typedef HRESULT(WINAPI* pfnDwmSetWAP)(HWND, DWORD, const void*, DWORD);
        static pfnDwmSetWAP pDwm = NULL;
        static bool tried = false;
        if (!tried)
        {
            HMODULE hDwm = ::GetModuleHandleW(L"dwmapi.dll");
            if (hDwm)
                pDwm = (pfnDwmSetWAP)::GetProcAddress(hDwm, "DwmSetWindowAttribute");
            tried = true;
        }
        if (pDwm)
        {
            DWORD pref = 2;   // DWMWCP_ROUND
            pDwm(m_hWnd, 33, &pref, sizeof(pref));   // DWMWA_WINDOW_CORNER_PREFERENCE
        }
        return;
    }

    // 普通模式：SetWindowRgn 圆角（Win7 兼容）
    CRect rc;
    GetClientRect(&rc);
    HRGN rgn = CreateRoundRectRgn2(0, 0, rc.right, rc.bottom,
                                   t.cornerRadius);
    if (rgn)
        SetWindowRgn(rgn, TRUE);
}

void CMainFrame::ApplyTheme()
{
    // 皮肤/主题切换可能改了 fontsize：重建搜索框字体并按其新行高重排控件。
    // ApplySearchFont 内部对未创建的 m_search 直接返回，此处调用安全。
    if (m_search.m_hWnd)
        ApplySearchFont();
    ApplySkinGeometry();   // 皮肤几何(minimumwidth/listitems)变化时重设窗口尺寸
    // 刷新全部控件颜色
    Invalidate();
    m_search.Invalidate();
    m_list.Invalidate();
}

// 皮肤几何生效：按 kWidth()/kHeight()（已含皮肤 minimumwidth/listitems 与 DPI 缩放）
// 重设窗口大小。尺寸未变则直接返回，避免内置主题/普通切换时无谓移动窗口。
void CMainFrame::ApplySkinGeometry()
{
    if (!m_hWnd)
        return;
    CRect rc;
    GetWindowRect(&rc);
    int wantW = kWidth(), wantH = kHeight();
    if (rc.Width() == wantW && rc.Height() == wantH)
        return;

    int nx = rc.left, ny = rc.top;
    if (!m_cfg.saveWinPos)
    {
        // 未开启记忆位置：尺寸变化后保持视觉中心（与 CreateMainWindow 的居中一致）
        nx = rc.left + (rc.Width() - wantW) / 2;
        ny = rc.top + (rc.Height() - wantH) / 2;
    }
    // 夹紧到虚拟屏幕内，避免加宽/加高后窗口跑出屏幕无法操作
    int vL = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vT = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vR = vL + ::GetSystemMetrics(SM_CXVIRTUALSCREEN) - wantW;
    int vB = vT + ::GetSystemMetrics(SM_CYVIRTUALSCREEN) - wantH;
    if (nx > vR) nx = (vR > vL) ? vR : vL;
    if (nx < vL) nx = vL;
    if (ny > vB) ny = (vB > vT) ? vB : vT;
    if (ny < vT) ny = vT;

    SetWindowPos(NULL, nx, ny, wantW, wantH, SWP_NOZORDER | SWP_NOACTIVATE);
    ApplyWindowShape();    // 圆角 region 依赖客户区尺寸，必须重建
    LayoutControls();      // 重排子控件（OnSize 亦会触发，此处显式调用更稳）
    m_list.UpdateScrollRange();
}

void CMainFrame::LayoutControls()
{
    // 依据当前客户区重排搜索框与结果列表
    CRect rcSearch = GetSearchRect();
    if (m_search.m_hWnd)
        m_search.MoveInRect(rcSearch);
    CRect rcList = GetListRect();
    if (m_list.m_hWnd)
    {
        m_list.MoveWindow(rcList);
        m_list.UpdateScrollRange();
    }
    InvalidateRect(rcSearch, FALSE);
    InvalidateRect(rcList, FALSE);
}

void CMainFrame::OnSize(UINT /*type*/, CSize /*size*/)
{
    LayoutControls();
}

// 运行中窗口 DPI 变化（Per-Monitor 下跨屏移动 / 系统缩放变化时收到）
LRESULT CMainFrame::OnDpiChanged(UINT /*uMsg*/, WPARAM /*wParam*/,
                                 LPARAM lParam, BOOL& /*bHandled*/)
{
    DbgLog(_T("[MF] DPI changed, refreshing\n"));
    // Per-Monitor：按窗口所在显示器 DPI 重新计算缩放（Win7 回退系统 DPI）
    Theme::SetScaleFor(m_hWnd);
    ApplySearchFont();     // 搜索框字体重建（新 DPI 字号）

    // 按新缩放调整主窗口尺寸；位置优先用系统建议矩形（Per-Monitor 给出正确目标位置）
    const RECT* prc = (const RECT*)lParam;
    int cx = kWidth(), cy = kHeight();
    int nx, ny;
    if (prc)
    {
        nx = prc->left;
        ny = prc->top;
    }
    else
    {
        CRect rc;
        GetWindowRect(&rc);
        nx = rc.left + (rc.Width() - cx) / 2;
        ny = rc.top  + (rc.Height() - cy) / 2;
    }
    SetWindowPos(NULL, nx, ny, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE);

    // 圆角、列表行高、全部重绘（自绘面板用新 dpiScale）
    ApplyWindowShape();
    m_list.UpdateScrollRange();
    m_list.Invalidate();
    m_search.Invalidate();
    Invalidate();
    return 0;
}

// ============================================================
// 布局
// ============================================================
CRect CMainFrame::GetSearchRect() const
{
    CRect rc;
    GetClientRect(&rc);
    int m = kMargin(), t = kTitleH(), sh = kSearchH(), pad = Theme::S(6);
    return CRect(m, t + pad, rc.right - m, t + pad + sh);
}
CRect CMainFrame::GetListRect() const
{
    CRect rc;
    GetClientRect(&rc);
    int m = kMargin(), t = kTitleH(), sh = kSearchH(), st = kStatusH();
    int pad = Theme::S(6), padB = Theme::S(10);
    return CRect(m, t + pad + sh + pad, rc.right - m, rc.bottom - st - padB);
}
CRect CMainFrame::GetStatusRect() const
{
    CRect rc;
    GetClientRect(&rc);
    int m = kMargin(), st = kStatusH(), pad = Theme::S(6);
    return CRect(m, rc.bottom - st - pad, rc.right - m, rc.bottom - pad);
}
CRect CMainFrame::GetTitleBtnRect(int btn) const
{
    CRect rc(0, 0, kWidth(), kTitleH());
    int w = Theme::S(40), gap = Theme::S(6), top = Theme::S(4);
    int right = kWidth() - Theme::S(8);
    switch (btn)
    {
    case TBT_CLOSE: return CRect(right - w, top, right, kTitleH() - Theme::S(6));
    case TBT_THEME: return CRect(right - w - gap - w, top, right - gap - w, kTitleH() - Theme::S(6));
    default: return CRect();
    }
}

// ============================================================
// 过滤
// ============================================================
void CMainFrame::OnSearchChanged()
{
    // Tab 参数模式：">>" 分隔符被删除则退出参数模式（解除列表锁定）
    if (m_search.GetArgPos() > 0)
    {
        CString text;
        m_search.GetTextString(text);
        if (text.Find(_T(">>")) < 0)
        {
            ExitParamMode();
        }
    }
    ApplyFilter();              // 本地结果过滤（并统计 m_lastLocalCmdCount）
    StartEverythingSearch();   // 基于本地结果数判断是否触发 Everything
    UpdateStatusBar();

    // 原版 ExecuteIfOnlyOne：过滤后仅剩一项且查询非空 → 立即执行
    // （Tab 参数模式下不触发：m_paramLockCmd 在 SetWindowText 前已锁定，
    //   避免刚进入参数模式就自动执行；GetArgPos 此时可能尚未更新）
    if (m_cfg.executeIfOnlyOne && m_paramLockCmd == NULL)
    {
        CString q;
        m_search.GetTextString(q);
        // 结果列表已扁平化（无分组头），条目数即命令数
        int cmdCount = static_cast<int>(m_entries.size());
        const CCommand* only = cmdCount == 1 ? m_entries[0].cmd : NULL;
        if (cmdCount == 1 && !q.IsEmpty() && only)
            LaunchCommand(only, m_cfg.hideOnStart);
    }
}

// ============================================================
// Everything 文件搜索
// ============================================================
void CMainFrame::StartEverythingSearch()
{
    // Tab 参数模式（为命令输入参数）下不参与 Everything 搜索
    if (m_paramLockCmd != NULL)
    {
        ClearEverything();
        return;
    }
    // 总开关
    if (!m_cfg.everythingSearch)
    {
        ClearEverything();
        return;
    }

    CString q;
    m_search.GetTextString(q);
    q.Trim();
    m_evAvailable = CEverythingSearch::IsRunning();
    if (!m_evAvailable)
    {
        ClearEverything();
        return;
    }

    if (q.IsEmpty())
    {
        ClearEverything();
        return;
    }
    
    // 显式前缀模式（输入以 "e:" 开头）：前缀后内容直接搜索，绕过长度/本地限制
    CString evQuery;
    bool forced = false;
    if (!m_cfg.everythingPrefix.IsEmpty() &&
        q.Left(m_cfg.everythingPrefix.GetLength()) == m_cfg.everythingPrefix)
    {
        evQuery = q.Mid(m_cfg.everythingPrefix.GetLength());
        forced = true;
    }
    else
    {
        evQuery = q;

        // 普通模式：默认过滤由配置 EverythingDefaultFilter 指定（原样追加；空=不限制）
        if (!m_cfg.everythingDefaultFilter.IsEmpty())
            evQuery += _T(" ") + m_cfg.everythingDefaultFilter;
    }

    // 普通模式触发条件：最小长度（基于用户输入 q，不含过滤后缀）+ 本地结果不足才兜底
    if (!forced)
    {
        if (q.GetLength() < m_cfg.everythingMinLen)
        {
            ClearEverything();
            return;
        }
        if (m_lastLocalCmdCount >= m_cfg.everythingLocalLimit)
        {
            ClearEverything();
            return;
        }
    }

    // 防抖：停止输入 debounceMs 后才真正发起查询
    m_pendingEvQuery = evQuery;
    m_evSearchText = q;
    ::KillTimer(m_hWnd, kTimerEverythingDebounce);
    ::SetTimer(m_hWnd, kTimerEverythingDebounce,
               (UINT)std::max(0, m_cfg.everythingDebounceMs), NULL);
}

// 清空 Everything 结果与待发查询（后台线程亦经空查询取消）
void CMainFrame::ClearEverything()
{
    ::KillTimer(m_hWnd, kTimerEverythingDebounce);
    m_evSearch.Cancel();
    m_pendingEvQuery.Empty();
    if (!m_evCommands.empty())
    {
        m_evCommands.clear();
        ApplyFilter();
    }
}

// Everything 查询完成（后台线程整表回传命令，含图标）：接管并重建列表
LRESULT CMainFrame::OnEverythingDone(UINT /*uMsg*/, WPARAM /*wParam*/,
                                     LPARAM lParam, BOOL& /*bHandled*/)
{
    // 防御：当前不应显示 Everything 结果时，丢弃迟到的结果
    CString q;
    m_search.GetTextString(q);
    q.Trim();
    bool shouldShow = m_evAvailable && CEverythingSearch::IsRunning();
    if (m_paramLockCmd != NULL || !shouldShow || q.IsEmpty())
    {
        delete reinterpret_cast<std::vector<CCommand>*>(lParam);
        if (!m_evCommands.empty())
        {
            m_evCommands.clear();
            ApplyFilter();
        }
        return 0;
    }

    std::vector<CCommand>* p =
        reinterpret_cast<std::vector<CCommand>*>(lParam);
    if (p)
    {
        m_evCommands.swap(*p);   // 接管后台构造的命令（含图标）
        delete p;
    }
    else
    {
        m_evCommands.clear();
    }
    ++m_evIconGen;   // 新一批结果：使任何进行中的图标回填（按旧索引）失效
    ApplyFilter();
    return 0;
}

// Everything 图标补取完成：只同步图标索引，保持 m_evCommands 元素地址稳定
// （列表条目的 cmd 指针依赖它，不能整表 swap）
LRESULT CMainFrame::OnScanDone(UINT /*uMsg*/, WPARAM /*wParam*/,
                               LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    // 后台最终命令重建完成：刷新最终命令池并重算当前结果
    RefreshFinalPool();
    ApplyFilter();
    return 0;
}

// 刷新最终命令池（从 final_items 读回并建查询映射；参数模式指针失效则退出）
void CMainFrame::RefreshFinalPool()
{
    m_cmdMgr.GetFinalItems(m_finalPool, m_finalPoolIds, m_finalPoolKinds);
    m_finalIdIndex.clear();
    for (size_t i = 0; i < m_finalPoolIds.size(); ++i)
        m_finalIdIndex[m_finalPoolIds[i]] = i;
    if (m_paramLockCmd != NULL)
        ExitParamMode();
}

// plugins 目录清单变化（PluginHost 轮询线程经 WM_ALMRUN_PLUGIN_RESCAN 上报）：
// 主线程完成 UnloadAll+LoadAll（插件回调要求主线程）。配置/插件管理对话框
// 打开期间 RescanPlugins 返回 false 跳过，轮询线程会在下一稳定周期自动重试。
// 重载成功后刷新外置命令集（SetExtCommands → 后台重建 final_items，完成时
// OnScanDone 会自动刷新结果列表）。
LRESULT CMainFrame::OnPluginRescan(UINT /*uMsg*/, WPARAM /*wParam*/,
                                   LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    if (CPluginHost::Get().RescanPlugins(m_hWnd))
    {
        DbgLog(_T("[MF] plugin auto-rescan: reloaded\n"));
        RefreshExtCommands();
    }
    return 0;
}

// 销毁前清空队列中尚未派发的自定义消息，释放其堆负载。
// PostMessage 把 new 出来的对象所有权交给窗口；窗口一旦销毁，
// 未派发的消息会被系统连同负载一起丢弃，必须在此收尾，否则每次退出都泄漏。
void CMainFrame::DrainPostedPayloads()
{
    MSG msg;
    // 覆盖 WM_ALMRUN_EVERYTHING_DONE(+23) .. WM_ALMRUN_SCAN_DONE(+26)，
    // 区间内还含 WM_ALMRUN_LUATEST_DONE(+24)（lParam = CString*）
    while (::PeekMessage(&msg, m_hWnd, WM_ALMRUN_EVERYTHING_DONE,
                         WM_ALMRUN_SCAN_DONE, PM_REMOVE))
    {
        if (msg.message == WM_ALMRUN_LUATEST_DONE)
            delete reinterpret_cast<CString*>(msg.lParam);
        else if (msg.message == WM_ALMRUN_EVERYTHING_DONE ||
                 msg.message == WM_ALMRUN_EVERYTHING_ICONS)
            delete reinterpret_cast<std::vector<CCommand>*>(msg.lParam);
    }
}

LRESULT CMainFrame::OnEverythingIcons(UINT /*uMsg*/, WPARAM wParam,
                                      LPARAM lParam, BOOL& /*bHandled*/)
{
    // 世代号比对：若 m_evCommands 已被新查询结果替换（wParam != 当前世代），
    // 迟到的图标向量按旧索引应用会张冠李戴，直接丢弃。
    if ((int)wParam != m_evIconGen)
    {
        delete reinterpret_cast<std::vector<CCommand>*>(lParam);
        return 0;
    }
    std::vector<CCommand>* p =
        reinterpret_cast<std::vector<CCommand>*>(lParam);
    if (p)
    {
        size_t n = p->size() < m_evCommands.size()
                       ? p->size() : m_evCommands.size();
        for (size_t i = 0; i < n; ++i)
            m_evCommands[i].iconIdx = (*p)[i].iconIdx;
        delete p;
        m_list.Invalidate();   // 轻量重绘，不重建列表
    }
    return 0;
}

// 滚动/选择变化时渐进补取 Everything 图标（后台线程执行，不阻塞 UI）
void CMainFrame::RequestIconsForVisible()
{
    if (m_evCommands.empty())
        return;
    std::vector<int> need;
    for (size_t i = 0; i < m_evCommands.size() && need.size() < 15; ++i)
        if (m_evCommands[i].iconIdx < 0)
            need.push_back((int)i);
    if (!need.empty())
        m_evSearch.RequestIcons(need, m_evIconGen);   // 携带当前世代号
}

void CMainFrame::ApplyFilter()
{
    CString q;
    m_search.GetTextString(q);
    DbgLog(_T("[MF] ApplyFilter enter query='%ls'\n"), (LPCTSTR)q);
    std::wstring query(q.GetString());

    // 收集命中的命令（扁平列表：不按分组切桶，来源靠描述行徽标区分）
    m_entries.clear();
    std::vector<const CCommand*> hits;

    // Tab 参数模式：仅显示锁定的命令（正在为它输入参数）
    if (m_paramLockCmd != NULL)
    {
        hits.push_back(m_paramLockCmd);
    }
    else
    {
        // 查最终命令表 final_items（变量展开用户命令 + ALTRun + 目录扫描结果）
        // 全字母→abbr 首字母前缀；含中文→name 子串(trigram/LIKE)；空查询→全量
        if (query.empty())
        {
            for (size_t i = 0; i < m_finalPool.size(); ++i)
                hits.push_back(&m_finalPool[i]);
        }
        else if (m_cfg.compareMode == 2 && m_lua.IsReady())
        {
            // 自定义 Lua 匹配（对齐原版 CompareMode=2 / HookCompare）：
            // 逐条调用全局 HookCompare(name, prefix)，返回真则命中
            for (size_t i = 0; i < m_finalPool.size(); ++i)
            {
                const CCommand& c = m_finalPool[i];
                CString nm = c.name.IsEmpty() ? c.path : c.name;
                if (m_lua.CallOnCompare(nm, CString(query.c_str())))
                    hits.push_back(&m_finalPool[i]);
            }
        }
        else
        {
            std::vector<long long> hitIds;
            m_cmdMgr.Db().QueryFinal(q, hitIds,
                m_cfg.compareMode == 1);   // compareMode: 0=任意子串 1=前缀 (2=Lua 另路)
            for (long long fid : hitIds)
            {
                auto it = m_finalIdIndex.find(fid);
                if (it != m_finalIdIndex.end())
                    hits.push_back(&m_finalPool[it->second]);
            }
        }
    }

    // 原版 RememberFavouratMatch：收藏的命令（输入首字符命中的记录）绝对置顶
    // （对齐原版 insert(begin, favourite_cmd)：扁平列表里直接提到首位）
    if (m_cfg.rememberFavourite)
    {
        CString favKey;
        if (!query.empty())
            favKey = CString(query.c_str()).Left(1);
        if (!favKey.IsEmpty())
        {
            CString favName = m_cmdMgr.Db().FavGet(favKey);
            if (!favName.IsEmpty())
            {
                for (auto it = hits.begin(); it != hits.end(); ++it)
                {
                    if ((*it)->name == favName)
                    {
                        const CCommand* fav = *it;
                        hits.erase(it);
                        hits.insert(hits.begin(), fav);
                        break;
                    }
                }
            }
        }
    }

    // 使用频率优先（orderByFrequency，默认开）：整体按 runCount 降序稳定排序。
    // 放在 OrderByPre 之前——随后前缀 stable_partition 是稳定划分，会把
    // "前缀命中"整体挪到前面且保持各自的频率次序，最终得到
    // [前缀命中·按频率降序] + [非前缀·按频率降序]，即"前缀优先，组内频率优先"。
    // 全新库 runCount 全为 0，stable_sort 对相等元素保持原序 -> 首次升级外观零变化。
    if (m_cfg.orderByFrequency)
    {
        std::stable_sort(hits.begin(), hits.end(),
            [](const CCommand* a, const CCommand* b) {
                return a->runCount > b->runCount;
            });
    }

    // 原版 OrderByPre：前缀匹配优先排序
    if (m_cfg.orderByPre)
    {
        std::stable_partition(hits.begin(), hits.end(), [&](const CCommand* c) {
            return Pinyin::Match(std::wstring(c->name.GetString()),
                                 query, Pinyin::CM_PREFIX) ||
                   Pinyin::Match(std::wstring(c->path.GetString()),
                                 query, Pinyin::CM_PREFIX);
        });
    }

    // 本地命令命中数（Everything 触发判断：本地结果不足才兜底）。
    // 取截断前的原始命中数：Top-10 只是显示上限，不代表本地结果稀疏。
    m_lastLocalCmdCount = (int)hits.size();

    // 原版 ShowTopTen：仅显示前 10 项（扁平列表：总数上限，不再按组各 10）
    if (m_cfg.showTopTen && hits.size() > 10)
        hits.resize(10);

    // 本地命令条目：来源一律靠描述行徽标区分（[自动]/[L]/[E]/[插件]），不再分组
    for (size_t i = 0; i < hits.size(); ++i)
    {
        CResultEntry e;
        e.cmd = hits[i];
        // Lua addCommand 注册的命令：挂 [L] 标识（与命令管理器视图一致）
        if (hits[i]->fromLua)
            e.src = kSrcLua;
        m_entries.push_back(e);
    }

    // 插件动态命令（plugin_command，对齐原版 GetPluginCmd）：
    // 输入时调用脚本生成命令并追加到列表底部
    // 重建前释放上一次生成的 Lua 函数引用（防止 registry 泄漏）
    for (size_t i = 0; i < m_pluginCommands.size(); ++i)
    {
        if (m_pluginCommands[i].luaRef > 0)
        {
            InvalidateLastRunRef(m_pluginCommands[i].luaRef);
            m_lua.ReleaseRef(m_pluginCommands[i].luaRef);
        }
    }
    m_pluginCommands.clear();
    if (m_paramLockCmd == NULL && !query.empty() && m_lua.IsReady())
    {
        if (m_lua.CallPluginCommand(CString(query.c_str()), m_pluginCommands) > 0)
        {
            for (size_t i = 0; i < m_pluginCommands.size(); ++i)
            {
                CResultEntry e;
                // 插件命令由条目自身持有所有权，生命周期随 ResultList，避免容器重建悬垂
                e.ownedCmd = std::make_shared<CCommand>(m_pluginCommands[i]);
                e.cmd = e.ownedCmd.get();
                e.src = kSrcPlugin;   // 动态命令：[插件] 标识
                m_entries.push_back(e);
            }
        }
    }

    // 外置插件动态查询（PCF_QUERY）：输入时把原文分发给声明查询
    // 能力的插件，其实时结果追加到列表底部（靠 [插件] 标识区分来源，不再加组头）。
    // Query 契约保证同步轻量（毫秒级）；条目由 ownedCmd 持有所有权，
    // 生命周期随结果列表。
    m_queryCmds.clear();
    if (m_paramLockCmd == NULL && !query.empty())
    {
        if (CPluginHost::Get().QueryPlugins(query.c_str(), m_queryCmds) > 0)
        {
            for (size_t i = 0; i < m_queryCmds.size(); ++i)
            {
                CResultEntry e;
                e.ownedCmd = std::make_shared<CCommand>(m_queryCmds[i]);
                e.cmd = e.ownedCmd.get();
                e.src = kSrcPlugin;   // 动态命令：[插件] 标识
                m_entries.push_back(e);
            }
        }
    }

    // Everything 搜索结果（本地命令优先，Everything 补充置底；靠 [E] 标识区分
    // 来源，不再加组头；参数模式不显示）
    if (m_paramLockCmd == NULL && m_evAvailable && !m_evCommands.empty())
    {
        for (size_t i = 0; i < m_evCommands.size(); ++i)
        {
            CResultEntry e;
            e.cmd = &m_evCommands[i];
            e.src = kSrcEverything;   // 高亮色 + 描述 [E] 前缀
            e.evIndex = (int)i;       // 标记在 m_evCommands 中的索引
            m_entries.push_back(e);
        }
    }

    m_list.SetEntries(m_entries);
    DbgLog(_T("[MF] ApplyFilter done result=%d\n"), (int)m_entries.size());
}

void CMainFrame::UpdateStatusBar()
{
    InvalidateRect(GetStatusRect(), FALSE);
}

void CMainFrame::RefreshListIcons()
{
    BuildIconList();
    m_list.SetImageList(m_il);
    ApplyFilter();
}

// ============================================================
// 绘制
// ============================================================
BOOL CMainFrame::OnEraseBkgnd(CDCHandle /*dc*/)
{
    return TRUE;
}

void CMainFrame::DrawTitleBar(CDCHandle dc)
{
    CTheme& t = Theme::Get();
    CRect rc(0, 0, kWidth(), kTitleH());
    if (t.acrylic)
    {
        // 标题栏半透明（透出毛玻璃）+ 顶部强调光
        FillAlphaRect(dc.m_hDC, rc, t.bg, 110);
        CRect rcGlow(0, 0, kWidth(), Theme::S(2));
        FillAlphaRect(dc.m_hDC, rcGlow, t.accent, 72);
    }
    else
    {
        COLORREF top = t.topGlow;   // 顶部渐变顶色（皮肤派生 lighten(bg)）
        FillGradientRect(dc.m_hDC, rc, top, t.bg);
    }

    // Logo + 标题
    // 图标（皮肤指定 icondefault 时优先使用皮肤图标）
    HICON hLogo = t.skinIcon ? t.skinIcon : m_hIcon;
    if (hLogo)
        ::DrawIconEx(dc.m_hDC, Theme::S(16), (kTitleH() - Theme::S(22)) / 2,
                     hLogo, Theme::S(22), Theme::S(22), 0, NULL, DI_NORMAL);

    // 标题：用 titletextcolor(accentText) 强调 token + 半粗字重，与次级信息拉开层级；
    // 该 token 随皮肤 skin 的 titletextcolor 派生，深浅主题下均清晰（textDim 曾与描述同级）。
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(t.accentText);
    CFont f;
    Theme::CreateSkinFont(f, Theme::S(13), FW_SEMIBOLD, _T("Microsoft YaHei"));
    dc.SelectFont(f);
    CRect rcT(Theme::S(46), 0, Theme::S(200), kTitleH());
    dc.DrawText(_T("ALMRun 快速启动"), -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));

    // 三个按钮：rest / hover / pressed 三态反馈
    // pressed 用比 hover 更深的底色 + 轻微内缩，给用户明确的"已按下"确认。
    for (int btn = TBT_THEME; btn <= TBT_CLOSE; ++btn)
    {
        CRect rcBtn = GetTitleBtnRect(btn);
        bool bPressed = (btn == m_pressedBtn);
        bool bHover   = (btn == m_hoverBtn);
        if (bPressed || bHover)
        {
            // 关闭按钮：红系（hover 亮红 / pressed 暗红）；主题按钮：面板色系
            COLORREF fill;
            BYTE alpha;
            if (btn == TBT_CLOSE)
            {
                fill  = bPressed ? RGB(0xB0, 0x28, 0x34) : RGB(0xE0, 0x33, 0x40);
                alpha = bPressed ? 235 : 210;
            }
            else
            {
                fill  = bPressed ? t.bgSelected : t.bgHover;
                alpha = bPressed ? 190 : 110;
            }
            // pressed 时内缩 1px，制造"陷下去"的纵深感
            CRect rcFill = rcBtn;
            if (bPressed)
                rcFill.DeflateRect(Theme::S(1), Theme::S(1));
            HRGN rgn = ::CreateRoundRectRgn(rcFill.left, rcFill.top,
                                            rcFill.right, rcFill.bottom,
                                            Theme::S(8), Theme::S(8));
            ::SelectClipRgn(dc.m_hDC, rgn);
            if (t.acrylic)
                FillAlphaRect(dc.m_hDC, rcFill, fill, alpha);
            else
            {
                HBRUSH br = ::CreateSolidBrush(fill);
                ::FillRect(dc.m_hDC, &rcFill, br);
                ::DeleteObject(br);
            }
            ::SelectClipRgn(dc.m_hDC, NULL);
            ::DeleteObject(rgn);
        }
        if (btn == TBT_THEME)
        {
            // 主题切换：自绘调色板图标（不依赖 emoji 字体渲染，深浅主题下均清晰）
            DrawPaletteIcon(dc, rcBtn, t);
        }
        else
        {
            dc.SetTextColor((btn == TBT_CLOSE && (bHover || bPressed))
                                ? RGB(255, 255, 255) : t.textDim);
            dc.DrawText(_T("×"), -1, &rcBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

// 标题栏“主题切换”按钮：GDI 自绘调色板图标（圆盘 + 拇指孔 + 彩色色点）
void CMainFrame::DrawPaletteIcon(CDCHandle dc, const CRect& rcBtn, const CTheme& t)
{
    int cx = rcBtn.CenterPoint().x;
    int cy = rcBtn.CenterPoint().y + Theme::S(1);
    int r  = Theme::S(10);           // 圆盘半径（实测更大更清晰）
    int s  = Theme::S(3);            // 色点半径（实测更醒目）

    // 圆盘主体（面板色填充 + 描边）
    HPEN pen = ::CreatePen(PS_SOLID, 1, t.textDim);
    HBRUSH br = ::CreateSolidBrush(t.bgPanel);
    HPEN oldPen = (HPEN)::SelectObject(dc.m_hDC, pen);
    HBRUSH oldBr = (HBRUSH)::SelectObject(dc.m_hDC, br);
    ::Ellipse(dc.m_hDC, cx - r, cy - r, cx + r, cy + r);

    // 拇指孔（背景色挖孔）
    HBRUSH hole = ::CreateSolidBrush(t.bg);
    ::SelectObject(dc.m_hDC, hole);
    ::Ellipse(dc.m_hDC, cx + Theme::S(3) - s, cy - Theme::S(4) - s,
              cx + Theme::S(3) + s, cy - Theme::S(4) + s);
    ::SelectObject(dc.m_hDC, oldBr);
    ::DeleteObject(hole);

    // 彩色色点（圆盘上部弧线）
    const COLORREF dots[] = { RGB(0xE0, 0x33, 0x40), RGB(0x2F, 0xC4, 0x8A),
                              RGB(0x3F, 0xA9, 0xFF), RGB(0xFF, 0xA2, 0x3A) };
    const double angles[] = { -2.5, -1.6, -0.7, 0.2 };   // 上部弧线
    for (int i = 0; i < 4; ++i)
    {
        int px = cx + (int)((r - s - Theme::S(1)) * cos(angles[i]));
        int py = cy + (int)((r - s - Theme::S(1)) * sin(angles[i]));
        HBRUSH dot = ::CreateSolidBrush(dots[i]);
        ::SelectObject(dc.m_hDC, dot);
        ::Ellipse(dc.m_hDC, px - s, py - s, px + s, py + s);
        ::SelectObject(dc.m_hDC, oldBr);
        ::DeleteObject(dot);
    }

    ::SelectObject(dc.m_hDC, oldPen);
    ::DeleteObject(pen);
    ::DeleteObject(br);
}

void CMainFrame::OnPaint(CDCHandle /*dc*/)
{
    static int s_cnt = 0;
    ++s_cnt;
    if (s_cnt <= 3 || s_cnt % 20 == 0)
        DbgLog(_T("[MF] OnPaint #%d\n"), s_cnt);
    CPaintDC dc(m_hWnd);
    CTheme& t = Theme::Get();

    CRect rcClient;
    GetClientRect(&rcClient);

    // 双缓冲
    CDC memDC = ::CreateCompatibleDC(dc.m_hDC);
    CBitmap bmp = ::CreateCompatibleBitmap(dc.m_hDC, rcClient.Width(),
                                           rcClient.Height());
    HBITMAP hOld = memDC.SelectBitmap(bmp);

    // 背景：Acrylic 用半透明深色遮罩（透出毛玻璃），否则渐变质感
    if (t.acrylic)
    {
        FillAlphaRect(memDC.m_hDC, rcClient, t.bg, 172);
    }
    else
    {
        COLORREF topCol = t.topGlow;   // 顶部渐变顶色（皮肤派生 lighten(bg)）
        FillGradientRect(memDC.m_hDC, rcClient, topCol, t.bg);
    }
    // 顶部微光（强调色细线，实色避免 alpha 合成）
    CRect rcGlow(0, 0, rcClient.Width(), Theme::S(2));
    HBRUSH brGlow = ::CreateSolidBrush(t.accent);
    ::FillRect(memDC.m_hDC, &rcGlow, brGlow);
    ::DeleteObject(brGlow);

    // 标题栏
    DrawTitleBar(memDC.m_hDC);

    DrawSearchPanel(memDC.m_hDC, GetSearchRect());

    DrawStatusPanel(memDC.m_hDC, GetStatusRect());

    dc.BitBlt(0, 0, rcClient.Width(), rcClient.Height(), memDC.m_hDC, 0, 0, SRCCOPY);

    memDC.SelectBitmap(hOld);
    bmp.DeleteObject();
    memDC.DeleteDC();
}

// 搜索框：圆角背景 + 半透明/纯色 + 聚焦光晕边框 + 空文本占位符
void CMainFrame::DrawSearchPanel(CDCHandle dc, const CRect& rcSearch)
{
    CTheme& t = Theme::Get();
    // 聚焦柔光晕：在面板外缘叠两圈低透明强调色，营造发光层次（交互反馈）。
    // 用基础 region + AlphaBlend(Win2000+，XP 同样支持)；不支持时仅少一层光晕，功能不变。
    // 面板背景随后盖住内部，只露出边框外的环形辉光。
    if (m_searchFocused)
    {
        // 收敛：原 {5,2}/alpha{26,46} 叠加成约 5px 硬边宽带，观感偏"警示框"。
        // 改为更窄的外扩与更低的透明度，贴合"柔光晕"定位（不喧宾夺主）。
        const int grow[2]  = { Theme::S(4), Theme::S(1) };
        const BYTE alpha[2] = { 20, 34 };   // 外淡内浓
        for (int i = 0; i < 2; ++i)
        {
            CRect rcG(rcSearch.left - grow[i], rcSearch.top - grow[i],
                      rcSearch.right + grow[i], rcSearch.bottom + grow[i]);
            HRGN rgn = ::CreateRoundRectRgn(rcG.left, rcG.top, rcG.right, rcG.bottom,
                                            t.searchRadius * 2 + grow[i] * 2,
                                            t.searchRadius * 2 + grow[i] * 2);
            ::SelectClipRgn(dc.m_hDC, rgn);
            FillAlphaRect(dc.m_hDC, rcG, t.accent, alpha[i]);
            ::SelectClipRgn(dc.m_hDC, NULL);
            ::DeleteObject(rgn);
        }
    }
    // 背景（圆角裁切）
    {
        HRGN rgn = ::CreateRoundRectRgn(rcSearch.left, rcSearch.top,
                                        rcSearch.right, rcSearch.bottom,
                                        t.searchRadius * 2, t.searchRadius * 2);
        ::SelectClipRgn(dc.m_hDC, rgn);
        if (t.acrylic)
            FillAlphaRect(dc.m_hDC, rcSearch, t.bgPanel, 130);
        else if (t.skinTileInput)
            Theme::TileBitmap(dc.m_hDC, t.skinTileInput, rcSearch, t.skinTileInputPos);
        else
        {
            HBRUSH brPanel = ::CreateSolidBrush(t.bgPanel);
            ::FillRect(dc.m_hDC, &rcSearch, brPanel);
            ::DeleteObject(brPanel);
        }
        ::SelectClipRgn(dc.m_hDC, NULL);
        ::DeleteObject(rgn);
    }
    // 聚焦边框（发光描边）：Executor 风格聚焦边框 = 输入文字色（与红字呼应，
    // 不再跟随 listfocustext 紫色，否则整套强调场景全被污染）
    {
        COLORREF borderCol = m_searchFocused ? t.text : t.border;
        // 线宽：皮肤配置了 bordersizewindow（>0）时按官方线宽，否则沿用自绘
        // 现状（非聚焦 1px / 聚焦 2px）。
        int penW = (t.borderSizeWindow > 0)
                       ? t.borderSizeWindow
                       : (m_searchFocused ? 2 : 1);
        HPEN pen = ::CreatePen(PS_SOLID, penW, borderCol);
        HPEN hOldPen = (HPEN)::SelectObject(dc.m_hDC, pen);
        HBRUSH hOldBr = (HBRUSH)::SelectObject(dc.m_hDC,
                                               (HBRUSH)GetStockObject(NULL_BRUSH));
        // 皮肤边框（bordersizewindow>0）向内收缩半线宽：GDI 粗 pen 以路径为中心
        // 绘制，不收缩则外侧一半落在面板矩形外被裁掉，视觉线宽只有一半。
        // 内置自绘（==0）保持原坐标，外观零变化。
        CRect rcB = rcSearch;
        if (t.borderSizeWindow > 0)
        {
            int o = (penW + 1) / 2;
            rcB.DeflateRect(o, o);
        }
        // bordertweaks=0（皮肤显式关闭圆角微调）时画直角单色矩形边框
        if (t.borderSizeWindow > 0 && !t.borderTweaks)
            ::Rectangle(dc.m_hDC, rcB.left, rcB.top, rcB.right, rcB.bottom);
        else
            ::RoundRect(dc.m_hDC, rcB.left, rcB.top, rcB.right, rcB.bottom,
                        t.searchRadius * 2, t.searchRadius * 2);
        ::SelectObject(dc.m_hDC, hOldPen);
        ::SelectObject(dc.m_hDC, hOldBr);
        ::DeleteObject(pen);
    }

    // 占位符（文本为空时绘制）
    CString txt;
    m_search.GetTextString(txt);
    if (txt.IsEmpty())
    {
        dc.SetBkMode(TRANSPARENT);
        dc.SetTextColor(t.textFaint);
        CRect rcPh = rcSearch;
        rcPh.left += Theme::S(14);
        // 占位符与输入文字同号：皮肤 fontsize 变化时一起缩放（InputFontPx 内部回退内置默认）
        CFont f;
        Theme::CreateSkinFont(f, Theme::InputFontPx(), FW_NORMAL, _T("Microsoft YaHei"));
        dc.SelectFont(f);
        dc.DrawText(m_search.GetPlaceholder(), -1, &rcPh,
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
    }
}

// 状态栏：圆角面板 + 选中命令路径 + 右侧操作提示
void CMainFrame::DrawStatusPanel(CDCHandle dc, const CRect& rcStatus)
{
    CTheme& t = Theme::Get();
    // 面板（圆角裁切）
    {
        HRGN rgn = ::CreateRoundRectRgn(rcStatus.left, rcStatus.top,
                                        rcStatus.right, rcStatus.bottom,
                                        Theme::S(8), Theme::S(8));
        ::SelectClipRgn(dc.m_hDC, rgn);
        if (t.acrylic)
            FillAlphaRect(dc.m_hDC, rcStatus, t.bgPanel, 120);
        else
        {
            HBRUSH brStatus = ::CreateSolidBrush(t.bgPanel);
            ::FillRect(dc.m_hDC, &rcStatus, brStatus);
            ::DeleteObject(brStatus);
        }
        ::SelectClipRgn(dc.m_hDC, NULL);
        ::DeleteObject(rgn);
    }

    // 内容：路径 + 提示（showCommandLine 关闭时不显示完整命令行，仅占位）
    const CCommand* sel = m_list.GetSelectedCommand();
    CString pathText = _T("—");
    if (sel && m_cfg.showCommandLine)
        pathText = _T("命令: ") + sel->GetCmdLine();
    dc.SetBkMode(TRANSPARENT);
    CFont fPath;
    Theme::CreateSkinFont(fPath, Theme::S(12), FW_NORMAL, _T("Cascadia Code"));
    dc.SelectFont(fPath);
    dc.SetTextColor(t.textDim);
    CRect rcPath = rcStatus;
    rcPath.left += Theme::S(12);
    rcPath.right -= Theme::S(220);
    dc.DrawText(pathText, -1, &rcPath,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));

    // 右侧提示：由 textFaint 提到 textDim。textFaint 在深(#6B7480)/浅(#8A94A3)
    // 主题下对比度都 < 3:1（低于 WCAG AA 4.5:1），作为常用操作指引可读性不足。
    dc.SetTextColor(t.textDim);
    CFont fHint;
    fHint.CreateFont(-Theme::S(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     CLEARTYPE_QUALITY, DEFAULT_PITCH, _T("Microsoft YaHei"));
    dc.SelectFont(fHint);
    CRect rcHint = rcStatus;
    rcHint.left = rcStatus.right - Theme::S(210);
    rcHint.right -= Theme::S(10);
    dc.DrawText(_T("↑↓选择  Enter启动  Tab参数  Esc隐藏"), -1, &rcHint,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
}

// ============================================================
// 鼠标 / 键盘
// ============================================================
void CMainFrame::OnLButtonDown(UINT /*nFlags*/, CPoint pt)
{
    DbgLog(_T("[MF] LButtonDown (%d,%d)\n"), pt.x, pt.y);
    // 标题栏按钮命中测试：按下态即时反馈（抬起时在 OnLButtonUp 处理点击）
    int btn = HitTestTitleBtn(pt);
    if (btn != TBT_NONE)
    {
        m_pressedBtn = btn;
        m_capturedBtn = btn;
        // 捕获鼠标：保证在窗口外释放也能收到 WM_LBUTTONUP，避免卡在 pressed 态
        SetCapture();
        InvalidateRect(CRect(0, 0, kWidth(), kTitleH()), FALSE);
        return;
    }

    // 标题栏拖动
    if (pt.y < kTitleH())
    {
        m_dragging = true;
        m_dragOffset = pt;   // 保持客户区坐标（按下点相对窗口的偏移）
        SetCapture();
    }
}

void CMainFrame::OnLButtonUp(UINT /*nFlags*/, CPoint pt)
{
    if (m_dragging)
    {
        m_dragging = false;
        ReleaseCapture();
        return;
    }
    // 标题栏按钮抬起：仅当在【按下的同一按钮】上释放才算点击，
    // 避免按下 A、移到 B 释放时误触发 B。
    int pressed = m_pressedBtn;
    int captured = m_capturedBtn;
    if (captured != TBT_NONE)
    {
        m_capturedBtn = TBT_NONE;
        // ReleaseCapture 会同步触发 WM_CAPTURECHANGED；此时 pressed 已清，
        // OnCaptureChanged 幂等，不会重复处理。
        ReleaseCapture();
    }
    // 清除按下态（无论是否仍悬停在按钮上），恢复 rest/hover 外观
    if (pressed != TBT_NONE)
    {
        m_pressedBtn = TBT_NONE;
        InvalidateRect(CRect(0, 0, kWidth(), kTitleH()), FALSE);
    }
    int btn = HitTestTitleBtn(pt);
    if (btn != TBT_NONE && btn == pressed)
        HandleTitleBtn(btn);
}

LRESULT CMainFrame::OnCaptureChanged(UINT /*uMsg*/, WPARAM /*wParam*/,
                                     LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    // 鼠标捕获被系统或其他窗口抢走（如 Alt+Tab、窗口外点击）：
    // 清掉按钮按下态，避免视觉卡 pressed；wm 内部 ReleaseCapture 也走这里，幂等。
    if (m_capturedBtn != TBT_NONE || m_pressedBtn != TBT_NONE)
    {
        m_capturedBtn = TBT_NONE;
        m_pressedBtn = TBT_NONE;
        InvalidateRect(CRect(0, 0, kWidth(), kTitleH()), FALSE);
    }
    return 0;
}

void CMainFrame::OnMouseMove(UINT /*nFlags*/, CPoint pt)
{
    if (m_dragging)
    {
        CPoint ptScreen = pt;
        ClientToScreen(&ptScreen);
        // 窗口新位置 = 鼠标屏幕坐标 - 按下点客户区偏移（保持按下点相对窗口不变）
        // 注意：不能加 rcWnd.left/top，否则每次移动叠加当前窗口位置导致累积误差“乱跳”
        int nx = ptScreen.x - m_dragOffset.x;
        int ny = ptScreen.y - m_dragOffset.y;

        // 限制在虚拟屏幕内，防止拖出屏幕后窗口“丢失”
        CRect rcWnd;
        GetWindowRect(&rcWnd);   // 仅取窗口宽高用于边界限制
        int vLeft = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vTop  = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vW    = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vH    = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
        int wW = rcWnd.Width(), wH = rcWnd.Height();
        if (nx < vLeft) nx = vLeft;
        if (ny < vTop)  ny = vTop;
        if (nx + wW > vLeft + vW) nx = vLeft + vW - wW;
        if (ny + wH > vTop + vH)  ny = vTop + vH - wH;

        SetWindowPos(NULL, nx, ny, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    // 标题栏按钮悬停高亮
    int btn = HitTestTitleBtn(pt);
    if (btn != m_hoverBtn)
    {
        m_hoverBtn = btn;
        InvalidateRect(CRect(0, 0, kWidth(), kTitleH()), FALSE);
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hWnd, 0 };
        ::TrackMouseEvent(&tme);
    }
}

void CMainFrame::OnMouseLeave()
{
    // 按钮捕获期间（按下后拖出窗口）不清 pressed——保留按下态直到
    // WM_LBUTTONUP / WM_CAPTURECHANGED 统一处理，否则拖回释放时点击丢失。
    bool clearPressed = (m_capturedBtn == TBT_NONE);
    if (m_hoverBtn != TBT_NONE || (clearPressed && m_pressedBtn != TBT_NONE))
    {
        m_hoverBtn = TBT_NONE;
        if (clearPressed)
            m_pressedBtn = TBT_NONE;
        InvalidateRect(CRect(0, 0, kWidth(), kTitleH()), FALSE);
    }
}

int CMainFrame::HitTestTitleBtn(CPoint pt) const
{
    for (int btn = TBT_THEME; btn <= TBT_CLOSE; ++btn)
    {
        if (GetTitleBtnRect(btn).PtInRect(pt))
            return btn;
    }
    return TBT_NONE;
}

void CMainFrame::HandleTitleBtn(int btn)
{
    DbgLog(_T("[MF] HandleTitleBtn btn=%d\n"), btn);
    switch (btn)
    {
    case TBT_THEME:
        // 主题切换（深/浅）直接生效：写入内置主题色并广播刷新所有窗口。
        // 不再重新加载皮肤覆盖——皮肤是设置里独立管理的视觉方案；
        // 否则启用皮肤后点主题按钮会被 .skn 颜色盖回原色（"颜色不生效"）。
        // 启用皮肤时点此按钮会切换为内置深/浅主题（即退出皮肤模式）。
        Theme::Toggle();
        Theme::NotifyChanged();
        ApplyTheme();
        break;
    case TBT_CLOSE: ShowWindow(SW_HIDE); break;
    }
    DbgLog(_T("[MF] HandleTitleBtn done\n"));
}

void CMainFrame::OnKeyDown(UINT nChar, UINT /*nRepCnt*/, UINT /*nFlags*/)
{
    switch (nChar)
    {
    case VK_ESCAPE:
        // 若搜索框有文字则清空（并退出参数模式）；否则隐藏
        {
            CString t;
            m_search.GetTextString(t);
            if (!t.IsEmpty())
            {
                m_search.SetWindowText(_T(""));
                ExitParamMode();
                OnSearchChanged();
            }
            else
            {
                ShowWindow(SW_HIDE);
            }
        }
        break;
    case VK_RETURN:
        LaunchSelected(m_cfg.hideOnStart);
        break;
    case VK_UP:
        m_list.MoveSelection(-1);
        UpdateStatusBar();
        break;
    case VK_DOWN:
        m_list.MoveSelection(1);
        UpdateStatusBar();
        break;
    case VK_TAB:
        OnTabParamMode();
        break;
    case VK_F1:
        RunAbout();
        break;
    case VK_F2:
        EditSelectedCommand();   // 编辑当前选中命令（与右键“编辑”一致）
        break;
    case VK_INSERT:
        AddNewCommand();         // 添加新命令（与右键“添加新命令”一致）
        break;
    case VK_SPACE:
        // 空格键启动选中项：SearchEdit 仅在 spaceKey 开启且非参数模式时转发
        LaunchSelected(m_cfg.hideOnStart);
        break;
    case VK_F5:
        ReloadScripts();   // 主动刷新：重载 Lua 脚本 + 重建命令（等价 ReConfig）
        break;
    default:
        // Ctrl 组合检测：GetKeyState（队列状态）与 GetAsyncKeyState（物理状态）互补
        if (IsCtrlPressed())
        {
            if (nChar == _T('D') || nChar == _T('d'))
            {
                if (IsAltPressed())
                {
                    // Ctrl+Alt+D：只打开 .lnk 文件所在位置（不解析目标）
                    DbgLog(_T("[MF] Ctrl+Alt+D pressed\n"));
                    OpenContainingFolder(false);
                }
                else
                {
                    // Ctrl+D：定位到目标程序位置（.lnk 会解析其指向）
                    DbgLog(_T("[MF] Ctrl+D pressed\n"));
                    OpenContainingFolder(true);
                }
                return;
            }
            // Ctrl+0..9 快捷启动（支持主键盘与数字键盘；相对可视顶部第一条命令）
            bool isNum = (nChar >= _T('0') && nChar <= _T('9')) ||
                         (nChar >= VK_NUMPAD0 && nChar <= VK_NUMPAD9);
            if (isNum)
            {
                int n = (nChar >= VK_NUMPAD0 && nChar <= VK_NUMPAD9)
                        ? nChar - VK_NUMPAD0 : nChar - _T('0');   // 0..9
                LaunchByNumberKey(n);
            }
        }
        break;
    }
}

// Ctrl+D（resolveLnk=true）：定位到目标程序位置，.lnk 解析其指向
// Ctrl+Alt+D（resolveLnk=false）：只打开 .lnk 文件所在位置，不解析目标
// （.lnk 目标解析复用 SystemServices::ResolveLnkTarget，与单实例检测共用）
void CMainFrame::OpenContainingFolder(bool resolveLnk)
{
    const CCommand* cmd = m_list.GetSelectedCommand();
    if (cmd == NULL || cmd->path.IsEmpty())
    {
        DbgLog(_T("[MF] Ctrl+D: no selection\n"));
        return;
    }
    CString full = cmd->path;
    // Lua 等特殊命令无法定位
    if (full.Left(5).CompareNoCase(_T("--LUA")) == 0)
        return;

    // 展开环境变量（%WINDIR% 等，双保险）
    ExpandEnvFull(full);
    DbgLog(_T("[MF] Ctrl+D: expanded -> '%ls'\n"), (LPCTSTR)full);

    DWORD attr = ::GetFileAttributes(full);
    // 路径不存在 → 尝试 SearchPath 解析系统命令
    if (attr == INVALID_FILE_ATTRIBUTES)
    {
        TCHAR found[MAX_PATH] = { 0 };
        if (::SearchPath(NULL, full, _T(".exe"), MAX_PATH, found, NULL) ||
            ::SearchPath(NULL, full, NULL, MAX_PATH, found, NULL))
        {
            full = found;
            attr = ::GetFileAttributes(full);
        }
    }

    // .lnk 快捷方式：resolveLnk=true 时解析目标程序，定位其所在目录
    //（而非 lnk 文件位置）；false 时保持 .lnk 本身，定位 lnk 文件所在处
    if (resolveLnk && attr != INVALID_FILE_ATTRIBUTES &&
        full.Right(4).CompareNoCase(_T(".lnk")) == 0)
    {
        CString tgt = SystemServices::ResolveLnkTarget(full);
        if (!tgt.IsEmpty())
        {
            full = tgt;
            // lnk 目标常含环境变量（如 %windir%\System32\...），需再次展开
            ExpandEnvFull(full);
            DbgLog(_T("[MF] Ctrl+D: lnk target -> '%ls'\n"), (LPCTSTR)full);
            attr = ::GetFileAttributes(full);
        }
    }

    if (attr == INVALID_FILE_ATTRIBUTES)
    {
        // 仍无法定位文件：尝试定位其所在目录
        int slash = full.ReverseFind(_T('\\'));
        if (slash > 0)
        {
            CString dir = full.Left(slash);
            if (::GetFileAttributes(dir) != INVALID_FILE_ATTRIBUTES)
            {
                ::ShellExecute(m_hWnd, _T("open"), dir, NULL, NULL,
                               SW_SHOWNORMAL);
                return;
            }
        }
        DbgLog(_T("[MF] Ctrl+D: cannot locate '%ls'\n"), (LPCTSTR)full);
        return;
    }

    if (attr & FILE_ATTRIBUTE_DIRECTORY)
    {
        // 目录：直接打开
        ::ShellExecute(m_hWnd, _T("open"), full, NULL, NULL, SW_SHOWNORMAL);
    }
    else
    {
        // 文件：explorer /select 定位并选中（快捷方式则定位其目标程序）
        CString params;
        params.Format(_T("/select,\"%s\""), (LPCTSTR)full);
        ::ShellExecute(m_hWnd, _T("open"), _T("explorer.exe"),
                       params, NULL, SW_SHOWNORMAL);
    }
    DbgLog(_T("[MF] Ctrl+D: opened '%ls'\n"), (LPCTSTR)full);
}

BOOL CMainFrame::OnMouseWheel(UINT /*nFlags*/, short zDelta, CPoint /*pt*/)
{
    m_list.ScrollBy(zDelta > 0 ? -2 : 2);
    return TRUE;
}

BOOL CMainFrame::OnSetCursor(CWindow /*wnd*/, UINT /*nHitTest*/, UINT /*message*/)
{
    ::SetCursor(::LoadCursor(NULL, IDC_ARROW));
    return TRUE;
}

HBRUSH CMainFrame::OnCtlColorEdit(CDCHandle dc, CEdit /*edit*/)
{
    static int s_ctl = 0;
    if ((++s_ctl) % 100 == 0)
        DbgLog(_T("[MF] OnCtlColorEdit #%d\n"), s_ctl);
    CTheme& t = Theme::Get();
    dc.SetTextColor(t.text);
    dc.SetBkColor(t.bgPanel);
    // 返回实心面板色画刷：EDIT 用面板色填充自身背景（稳定，避免透明背景残影/重绘异常）
    static HBRUSH s_br = NULL;
    static COLORREF s_color = (COLORREF)-1;
    if (s_color != t.bgPanel)
    {
        if (s_br) ::DeleteObject(s_br);
        s_br = ::CreateSolidBrush(t.bgPanel);
        s_color = t.bgPanel;
    }
    return s_br;
}

// ============================================================
// 程序内热键（仅本程序激活时有效）：Alt+配置 / Alt+命令管理器 / Alt+退出
// 由 CMessageLoop 的消息过滤器在每条消息分发前调用，无论焦点在哪个子控件
BOOL CMainFrame::PreTranslateMessage(MSG* pMsg)
{
    if (pMsg->message == WM_KEYDOWN || pMsg->message == WM_SYSKEYDOWN)
    {
        // 与配置的程序内热键（默认 Alt+C / Alt+S / Alt+X）精确匹配
        struct AppKey
        {
            UINT vk;
            UINT mod;
            void (CMainFrame::*fn)();
        };
        const AppKey keys[3] =
        {
            { m_cfg.hkConfigVk, m_cfg.hkConfigMod, &CMainFrame::RunConfig },
            { m_cfg.hkCmdMgrVk, m_cfg.hkCmdMgrMod, &CMainFrame::RunCommandManager },
            { m_cfg.hkExitVk,   m_cfg.hkExitMod,   &CMainFrame::ExitApp },
        };
        for (int i = 0; i < 3; ++i)
        {
            if (pMsg->wParam == (WPARAM)keys[i].vk &&
                IsAppHotkeyDown(keys[i].mod))
            {
                (this->*(keys[i].fn))();
                return TRUE;   // 已处理，不再继续分发
            }
        }
    }
    return FALSE;
}

// 当前键盘状态是否满足程序内热键的修饰符（Alt/Ctrl/Shift/Win 精确匹配）
bool CMainFrame::IsAppHotkeyDown(UINT mod)
{
    bool alt   = (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    bool ctrl  = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    bool win   = (::GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 ||
                 (::GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
    UINT want = mod & (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);
    return alt   == ((want & MOD_ALT) != 0) &&
           ctrl  == ((want & MOD_CONTROL) != 0) &&
           shift == ((want & MOD_SHIFT) != 0) &&
           win   == ((want & MOD_WIN) != 0);
}

// 全局热键
// ============================================================
void CMainFrame::OnHotKey(int idHotKey, UINT /*nMod*/, UINT /*nVK*/)
{
    // items 命令热键：HK_CMD_BASE + slot → 固定 dbId（移位/拖放后热键不漂移）
    if (idHotKey >= HK_CMD_BASE)
    {
        int slot = idHotKey - HK_CMD_BASE;
        if (slot >= 0 && slot < (int)m_cmdHotkeySlotDbId.size())
        {
            long long dbId = m_cmdHotkeySlotDbId[slot];
            const CCommand* cmd = m_cmdMgr.GetById(dbId);
            if (cmd)
            {
                DbgLog(_T("[MF] hotkey launch items #%d(id=%lld) '%ls'\n"),
                       slot, dbId, (LPCTSTR)cmd->name);
                LaunchCommand(cmd, true);
            }
        }
        return;
    }
    // Lua 命令热键：HK_LUA_BASE + luaIdx
    if (idHotKey >= HK_LUA_BASE)
    {
        int luaIdx = idHotKey - HK_LUA_BASE;
        CCommand luaCmd;
        if (m_cmdMgr.GetLuaCommandByIdx(luaIdx, luaCmd))
        {
            DbgLog(_T("[MF] hotkey launch lua #%d '%ls'\n"), luaIdx,
                   (LPCTSTR)luaCmd.name);
            LaunchCommand(&luaCmd, true);
        }
        return;
    }
    switch (idHotKey)
    {
    case HK_TOGGLE: ToggleMain(); break;
    case HK_LASTITEM: RunLastCommand(); break;
    // HK_CONFIG / HK_CMDMGR / HK_EXIT 已改为程序内热键（PreTranslateMessage），
    // 不再注册全局，故不会在此触发；保留 case 以防历史注册残留
    case HK_CONFIG: RunConfig(); break;
    case HK_CMDMGR: RunCommandManager(); break;
    case HK_EXIT:   ExitApp(); break;
    }
}

void CMainFrame::RegisterHotKeys()
{
    m_hotkeys.UnregisterAll();
    // 唤起/隐藏热键：全局（任意窗口下按 Alt+R 唤起）
    m_hotkeys.Register(m_hWnd, HK_TOGGLE, m_cfg.hkToggleVk, m_cfg.hkToggleMod);
    // 运行上一个命令：全局热键（任意窗口下 Alt+L 重跑上次命令）
    m_hotkeys.Register(m_hWnd, HK_LASTITEM,
                       m_cfg.hkLastItemVk, m_cfg.hkLastItemMod);
    // 参数配置/命令管理器/退出：程序内热键，由 PreTranslateMessage 处理，
    // 仅本程序激活时有效（不注册全局，避免抢占其它程序的热键）

    // 命令热键：items（HK_CMD_BASE+slot → 固定 id）+ Lua（HK_LUA_BASE+luaIdx）
    UnregisterCmdHotkeys();
    const std::vector<CCommand>& all = m_cmdMgr.GetAll();
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (all[i].hotkey.IsEmpty())
            continue;
        UINT vk = 0, mod = 0;
        if (CHotkeyManager::FromString(all[i].hotkey, vk, mod))
        {
            int slot = (int)m_cmdHotkeySlotDbId.size();
            // RegisterHotKey 要求 id ∈ [0x0000, 0xBFFF]；HK_CMD_BASE=0xB000，
            // 故 slot 上限为 0xFFF(4095)。超过后注册必然失败，继续循环只会
            // 在日志里刷满失败记录且静默丢热键，不如到此为止并明确提示。
            if (slot > (int)(0xBFFF - HK_CMD_BASE))
            {
                DbgLog(_T("[MF] cmd hotkey slot EXHAUSTED at #%d, stop registering\n"),
                       slot);
                ::MessageBox(m_hWnd,
                    _T("命令热键数量已达系统上限（4096 个），后续命令的热键将不会生效。"),
                    _T("ALMRun"), MB_OK | MB_ICONWARNING);
                break;
            }
            if (::RegisterHotKey(m_hWnd, HK_CMD_BASE + slot, mod, vk))
            {
                m_cmdHotkeySlotDbId.push_back(all[i].dbId);   // 注册成功才占 slot（OnHotKey 系统热键触发用）
                m_cmdHotkeyIds.push_back(HK_CMD_BASE + slot);
                DbgLog(_T("[MF] cmd hotkey #%d(id=%lld) '%ls' registered\n"),
                       slot, all[i].dbId, (LPCTSTR)all[i].hotkey);
            }
            else
            {
                DbgLog(_T("[MF] cmd hotkey #%d(id=%lld) '%ls' REGISTER FAILED\n"),
                       slot, all[i].dbId, (LPCTSTR)all[i].hotkey);
            }
        }
    }
    // Lua 命令热键（addCommand 注册的，运行时不落库）
    std::vector<CCommand> luas;
    m_cmdMgr.GetLuaCommands(luas);
    for (int i = 0; i < (int)luas.size(); ++i)
        if (!luas[i].hotkey.IsEmpty())
            RegisterLuaCmdHotkey(i);
}

void CMainFrame::UnregisterCmdHotkeys()
{
    for (size_t i = 0; i < m_cmdHotkeyIds.size(); ++i)
        ::UnregisterHotKey(m_hWnd, m_cmdHotkeyIds[i]);
    m_cmdHotkeyIds.clear();
    m_cmdHotkeySlotDbId.clear();
}

// 运行时为 Lua 命令注册系统级热键（luaIdx 为 AddLuaCommand 返回的下标）
void CMainFrame::RegisterLuaCmdHotkey(int luaIdx)
{
    // Lua 热键区间为 [HK_LUA_BASE, HK_CMD_BASE)，越界会占用 items 命令热键 id
    if (luaIdx < 0 || luaIdx >= (int)(HK_CMD_BASE - HK_LUA_BASE))
        return;
    CCommand cmd;
    if (!m_cmdMgr.GetLuaCommandByIdx(luaIdx, cmd) || cmd.hotkey.IsEmpty())
        return;
    UINT vk = 0, mod = 0;
    if (CHotkeyManager::FromString(cmd.hotkey, vk, mod))
    {
        int id = HK_LUA_BASE + luaIdx;
        // 先尝试注销同 id（避免重复注册失败），再注册
        ::UnregisterHotKey(m_hWnd, id);
        if (::RegisterHotKey(m_hWnd, id, mod, vk))
        {
            m_cmdHotkeyIds.push_back(id);
            DbgLog(_T("[MF] lua hotkey #%d '%ls' registered\n"),
                   luaIdx, (LPCTSTR)cmd.hotkey);
        }
        else
        {
            DbgLog(_T("[MF] lua hotkey #%d '%ls' REGISTER FAILED\n"),
                   luaIdx, (LPCTSTR)cmd.hotkey);
        }
    }
}

// 运行时注销指定 Lua 命令的热键
void CMainFrame::UnregisterLuaCmdHotkey(int luaIdx)
{
    // 与 RegisterLuaCmdHotkey 同区间约束，避免注销到 items 命令热键
    if (luaIdx < 0 || luaIdx >= (int)(HK_CMD_BASE - HK_LUA_BASE))
        return;
    int id = HK_LUA_BASE + luaIdx;
    ::UnregisterHotKey(m_hWnd, id);
    // 从已注册列表移除（若存在）
    for (size_t i = 0; i < m_cmdHotkeyIds.size(); ++i)
        if (m_cmdHotkeyIds[i] == (UINT)id)
        {
            m_cmdHotkeyIds.erase(m_cmdHotkeyIds.begin() + i);
            break;
        }
}

// 供 LuaApi 调用的自由函数（LuaApi.cpp 中 extern 声明）
void ALMRun_RegisterLuaCmdHotkey(int luaIdx)
{
    if (g_pMainFrame)
        g_pMainFrame->RegisterLuaCmdHotkey(luaIdx);
}
void ALMRun_UnregisterLuaCmdHotkey(int luaIdx)
{
    if (g_pMainFrame)
        g_pMainFrame->UnregisterLuaCmdHotkey(luaIdx);
}

// ---- Lua 定时器（setTimer / clearTimer）----
// 在主线程 WM_TIMER 中回调 Lua 函数；与主 Lua 同线程，调用安全。
void* CMainFrame::LuaSetTimer(int intervalMs, bool oneShot, int luaRef)
{
    if (luaRef <= 0 || intervalMs <= 0)
        return NULL;
    ++m_luaTimerNext;   // 从 1 起递增；0 保留表示无效 handler
    UINT_PTR timerId = kLuaTimerBase + m_luaTimerNext;
    if (!::SetTimer(m_hWnd, timerId, (UINT)intervalMs, NULL))
        return NULL;    // 注意：调用方需在 handler 为 NULL 时自行释放 luaRef
    m_luaTimerRefs[timerId] = luaRef;
    m_luaTimerOneShot[timerId] = oneShot;
    return (void*)(UINT_PTR)m_luaTimerNext;
}

void CMainFrame::LuaClearTimer(void* handler)
{
    if (handler == NULL)
        return;
    UINT_PTR timerId = kLuaTimerBase + (UINT_PTR)handler;
    auto it = m_luaTimerRefs.find(timerId);
    if (it == m_luaTimerRefs.end())
        return;
    ::KillTimer(m_hWnd, timerId);
    // 必须归还 registry 引用，否则每次 clearTimer 都永久泄漏一个 Lua 函数
    if (m_lua.IsReady())
        m_lua.ReleaseRef(it->second);
    m_luaTimerRefs.erase(it);
    m_luaTimerOneShot.erase(timerId);
}

// 注销全部 Lua 定时器并释放其 registry 引用（窗口销毁 / 脚本重载时调用）
void CMainFrame::LuaClearAllTimers()
{
    for (auto it = m_luaTimerRefs.begin(); it != m_luaTimerRefs.end(); ++it)
    {
        ::KillTimer(m_hWnd, it->first);
        if (m_lua.IsReady())
        {
            InvalidateLastRunRef(it->second);
            m_lua.ReleaseRef(it->second);
        }
    }
    m_luaTimerRefs.clear();
    m_luaTimerOneShot.clear();
}

void CMainFrame::InvalidateLastRunRef(int ref)
{
    if (ref <= 0 || !m_hasLastRun)
        return;
    if (m_lastRunCmd.luaRef != ref)
        return;
    // registry 槽位会被后续任意 luaL_ref 复用，此处必须让整条「上次运行」记录失效，
    // 否则 Alt+L / ToggleMerry 双击重跑会 CallRef 到一个已被复用的不相干 Lua 函数。
    DbgLog(_T("[MF] last-run cmd invalidated (luaRef=%d released)\n"), ref);
    m_lastRunCmd = CCommand();
    m_hasLastRun = false;
}

void CMainFrame::ToggleMerry()
{
    // 对齐原版 toggleMerry：隐藏/激活主窗口；隐藏后 300ms 内再次触发（双击）
    // 则重跑 LastCmd（重制版无 DoubleToggleFunc 配置，视为恒开启）
    static DWORD chktime = 0;
    if (::IsWindowVisible(m_hWnd))
    {
        ShowWindow(SW_HIDE);
        DWORD now = ::GetTickCount();
        if (m_hasLastRun && (now - chktime) <= 300)
            LaunchCommand(&m_lastRunCmd, m_cfg.hideOnStart);
    }
    else
    {
        chktime = ::GetTickCount();
        ShowWindow(SW_SHOW);
    }
}

void CMainFrame::ReloadScripts()
{
    if (m_lua.IsReady())
    {
        // 0) 先清空旧脚本 registerGesture 注册的手势（释放 registry 引用）。
        //    必须在 LoadConfigScripts 之前：新脚本加载时会重新注册，若放在
        //    成功分支清理会把新注册一并误杀。代价：脚本加载失败时旧手势
        //    不随命令一起恢复（引用已归还），重新执行正确脚本即可重建。
        LuaClearAllGestures();
        // 1) 取出旧 Lua 命令（暂不释放 luaRef，重载成功后再释放）
        std::vector<CCommand> oldLua;
        m_cmdMgr.ClearLuaCommands(oldLua);
        // 2) 重新加载 Lua 配置脚本（addCommand 重新注册运行时命令）
        bool ok = m_lua.LoadConfigScripts();
        if (!ok)
        {
            // 脚本加载/执行失败：恢复旧 Lua 命令（保留其 luaRef），避免命令全部丢失
            DbgLog(_T("[MF] ReloadScripts: load FAILED, restoring %d old lua cmds\n"),
                   (int)oldLua.size());
            for (size_t i = 0; i < oldLua.size(); ++i)
                m_cmdMgr.AddLuaCommand(oldLua[i]);
            MessageBox(_T("Lua 脚本重新加载失败，已恢复原有 Lua 命令。\n\n详见 almrun_debug.log"),
                       _T("ALMRun"), MB_OK | MB_ICONWARNING);
        }
        else
        {
            // 重载成功：释放旧 luaRef（新命令已用新 ref 注册）
            for (size_t i = 0; i < oldLua.size(); ++i)
            {
                if (oldLua[i].luaRef > 0)
                {
                    InvalidateLastRunRef(oldLua[i].luaRef);
                    m_lua.ReleaseRef(oldLua[i].luaRef);
                }
            }
            // LoadConfigScripts() 复用同一个 lua_State（不重建），旧脚本注册的
            // setTimer 会继续按原间隔触发；新脚本再注册一套 → 每重载一次定时器翻倍，
            // registry 引用永不归还，最终耗尽 USER timer。必须在此全部注销。
            LuaClearAllTimers();
        }
        m_cmdMgr.RequestRescan();   // 触发后台重建 final_items（含 Lua 命令）
    }
    // 无论 Lua 是否就绪，都刷新命令池/图标/状态栏/热键
    LoadCommands();
    BuildIconList();
    RefreshListIcons();
    UpdateStatusBar();
    RegisterHotKeys();   // 命令热键可能变化（含 Lua），重新注册
}

// ============================================================
// 托盘
// ============================================================
LRESULT CMainFrame::OnTrayMessage(UINT /*uMsg*/, WPARAM wParam, LPARAM lParam,
                                  BOOL& /*bHandled*/)
{
    DbgLog(_T("[MF] TrayMsg wParam=%u lParam=0x%X\n"),
           (unsigned)wParam, (unsigned)lParam);
    if (wParam != 1)
        return 0;
    switch (LOWORD(lParam))
    {
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
        DbgLog(_T("[MF] TrayMsg: left -> toggle\n"));
        ToggleMain();
        break;
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
        DbgLog(_T("[MF] TrayMsg: right -> menu\n"));
        {
            int cmd = m_tray.ShowMenu(m_hWnd);
            DbgLog(_T("[MF] TrayMsg: menu cmd=%d\n"), cmd);
            HandleTrayCommand(cmd);
        }
        break;
    }
    return 0;
}

void CMainFrame::HandleTrayCommand(int cmdId)
{
    switch (cmdId)
    {
    case IDM_TRAY_SHOW:   ShowMain(true); break;
    case IDM_TRAY_CMDMGR: RunCommandManager(); break;
    case IDM_TRAY_CONFIG: RunConfig(); break;
    case IDM_TRAY_REFRESH: ReloadScripts(); break;   // 主动刷新：重载 Lua + 重建命令
    case IDM_TRAY_EXIT:   ExitApp(); break;
    }
}

// ============================================================
// 主窗口显隐 / 动作
// ============================================================
void CMainFrame::ShowMain(bool show)
{
    DbgLog(show ? _T("[MF] ShowMain(true)\n") : _T("[MF] ShowMain(false)\n"));
    if (show)
    {
        // 若窗口不在任何屏幕可视区域内（如曾被拖出屏外），恢复居中
        CRect rcWnd;
        GetWindowRect(&rcWnd);
        int vLeft = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vTop  = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vW    = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vH    = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
        bool offscreen = (rcWnd.right  < vLeft || rcWnd.left  > vLeft + vW ||
                          rcWnd.bottom < vTop  || rcWnd.top   > vTop  + vH);
        if (offscreen)
            CenterWindow();
        // 弹出提示音（原版 PlayPopupNotify）
        if (m_cfg.playPopupNotify)
            ::MessageBeep((UINT)-1);   // 默认系统提示音
        // 唤起时自动清空输入框与参数模式，方便直接输入新命令
        ClearSearchBox();
        ShowWindow(SW_SHOW);
        SetForegroundWindow(m_hWnd);
        m_search.SetFocus();
    }
    else
    {
        ShowWindow(SW_HIDE);
    }
    // 通知 Lua
    if (m_lua.IsReady())
        m_lua.CallHook(show ? "toggleMerry" : "onClose");
    DbgLog(_T("[MF] ShowMain done\n"));
}

void CMainFrame::ToggleMain()
{
    DbgLog(_T("[MF] ToggleMain visible=%d\n"), IsWindowVisible() ? 1 : 0);
    ShowMain(!IsWindowVisible());
}

void CMainFrame::LaunchSelected(bool hideAfter)
{
    const CCommand* cmd = m_list.GetSelectedCommand();
    LaunchCommand(cmd, hideAfter);
}

// 用户输入参数 = 搜索框文本第一个空格之后的内容（原版 EnterArgs 语义：
// 输入“命令名 参数”时，空格后的部分作为 {%p}/{%p+} 的替换值）
CString CMainFrame::GetUserArg() const
{
    CString searchText;
    m_search.GetWindowText(searchText);
    CString userArg;
    int sp = searchText.Find(_T(' '));
    if (sp >= 0)
        userArg = searchText.Mid(sp + 1);
    userArg.Trim();
    return userArg;
}

// 优先取 Tab 参数模式 ">>" 之后的内容作为用户参数，否则用空格分隔
CString CMainFrame::GetEffectiveUserArg()
{
    int argPos = m_search.GetArgPos();
    if (argPos > 0)
    {
        CString full;
        m_search.GetWindowText(full);
        CString arg = full.Mid(argPos);
        arg.Trim();
        return arg;
    }
    return GetUserArg();
}

// Tab 参数模式（原版兼容）：选中命令名 + ">>" 填入输入框，光标停在参数起点
void CMainFrame::OnTabParamMode()
{
    const CCommand* cmd = m_list.GetSelectedCommand();
    CString text;
    m_search.GetTextString(text);

    if (cmd != NULL)
    {
        // 已选中命令：填入命令名 + ">>",锁定列表只显示该命令
        CString name = cmd->name.IsEmpty() ? FileNameOf(cmd->path)
                                           : cmd->name;
        CString s = name + _T(">>");
        // 深拷贝锁定对象：m_entries 重建会释放插件命令的 ownedCmd（shared_ptr），
        // 直接保存裸指针会在下一次 ApplyFilter 时悬垂崩溃；副本生命周期独立稳定。
        m_paramLockCmdCopy = *cmd;
        m_paramLockCmd = &m_paramLockCmdCopy; // 先锁定，EN_CHANGE 触发 ApplyFilter 走锁定分支
        // 若锁定的是插件动态命令（luaRef 来自 m_pluginCommands）：把引用从
        // m_pluginCommands 中摘除（置 0），避免 ApplyFilter 清理循环 luaL_unref
        // 使副本的 luaRef 变成死引用；退出参数模式时由 ExitParamMode 归还。
        if (cmd->luaRef > 0)
        {
            for (size_t i = 0; i < m_pluginCommands.size(); ++i)
                if (m_pluginCommands[i].luaRef == cmd->luaRef)
                {
                    m_pluginCommands[i].luaRef = 0;
                    m_paramLockRef = cmd->luaRef;
                    break;
                }
        }
        m_search.SetWindowText(s);
        m_search.SetArgPos(s.GetLength());    // 参数起点 = ">>" 之后
        m_search.SetSelRange(s.GetLength(), s.GetLength());   // 光标到末尾
        m_search.SetFocus();
    }
    else if (!text.IsEmpty() && m_search.GetArgPos() < 0)
    {
        // 无选中但已有输入：末尾追加 ">>" 进入参数模式
        CString s = text + _T(">>");
        m_search.SetWindowText(s);
        m_search.SetArgPos(s.GetLength());
        m_search.SetSelRange(s.GetLength(), s.GetLength());
        m_search.SetFocus();
    }
    else
    {
        m_search.SetFocus();
    }
}

// 退出 Tab 参数模式（清除搜索框参数状态并解除列表锁定）
void CMainFrame::ExitParamMode()
{
    m_search.ResetArgMode();
    m_paramLockCmd = NULL;
    // 归还锁定时从插件动态命令接管的 luaRef（命令已执行或用户放弃输入）
    if (m_paramLockRef > 0)
    {
        InvalidateLastRunRef(m_paramLockRef);
        m_lua.ReleaseRef(m_paramLockRef);
        m_paramLockRef = 0;
    }
}

// 清空搜索框并退出参数模式（唤起 / 启动程序后自动清空，方便下次直接输入）
void CMainFrame::ClearSearchBox()
{
    m_search.SetWindowText(_T(""));
    ExitParamMode();
}

// Ctrl+数字 快捷启动：按 indexFrom0to9 映射到可视顶部第 n 条命令
// n = 0..9（主键盘与数字键盘统一转成 0..9）
void CMainFrame::LaunchByNumberKey(int n)
{
    // indexFrom0to9: 0=1..9,0（1键=第1条, 0键=第10条） 1=0..9（0键=第1条）
    int item;
    if (m_cfg.indexFrom0to9)
        item = n;                      // 0..9 → 相对顶部第 n 条命令
    else
        item = (n == 0) ? 9 : n - 1;   // 1..9,0 → 0键=第10条
    DbgLog(_T("[MF] Ctrl+%d pressed -> item=%d\n"), n, item);
    // 从可视顶部第一条命令起，定位第 item 条命令启动
    int topIdx = m_list.GetTopCommandIndex();
    if (topIdx < 0)
        return;
    // 扁平列表：从可视顶部起第 item 条即目标（无分组头需跳过）
    int target = topIdx + item;
    if (target >= 0 && target < static_cast<int>(m_entries.size()))
        LaunchCommand(m_entries[target].cmd, m_cfg.hideOnStart);
}

void CMainFrame::LaunchCommand(const CCommand* cmd, bool hideAfter)
{
    if (cmd == NULL)
        return;

    // Tab 参数模式：优先取 ">>" 后的内容为参数；执行后清除参数模式
    CString userArg = GetEffectiveUserArg();
    // 借用锁定时接管的插件命令 luaRef：ExitParamMode 会归还 m_paramLockRef，
    // 但 Lua 函数回调命令需要引用存活到下方 CallRef 执行之后；先取出暂存，
    // 执行完成后再由本函数归还（其余分支 borrowedRef==0 无需处理）。
    int borrowedRef = m_paramLockRef;
    if (borrowedRef > 0)
        m_paramLockRef = 0;
    if (m_search.GetArgPos() > 0)
        ExitParamMode();

    // Lua 脚本命令（cmd 以 --LUA 开头）
    if (cmd->path.Left(5).CompareNoCase(_T("--LUA")) == 0)
    {
        LaunchLuaCommand(cmd, hideAfter);
        return;
    }

    // Lua 函数回调命令（addCommand 以 cmd=function() 注册）：执行 Lua 回调而非启动程序
    if (cmd->luaRef > 0)
    {
        m_lastRunCmd = *cmd;
        m_hasLastRun = true;
        RecordRun(cmd);
        ClearSearchBox();
        if (hideAfter)
            ShowWindow(SW_HIDE);
        // 参数在调用前求值（luaRef/dbId 拷贝进栈），CallRef 执行 Lua 期间即使
        // 脚本触发 ReloadItems 重建 m_items，cmd 指针也不会再被解引用
        if (m_lua.IsReady())
            m_lua.CallRef(cmd->luaRef, userArg, (int)cmd->dbId);
        else
            ::MessageBox(m_hWnd,
                         _T("此命令为 Lua 函数回调，但 Lua 引擎未就绪。"),
                         _T("ALMRun"), MB_ICONERROR | MB_OK);
        // 回调已执行（或引擎未就绪），归还借用的插件命令引用
        if (borrowedRef > 0)
        {
            InvalidateLastRunRef(borrowedRef);
            m_lua.ReleaseRef(borrowedRef);
        }
        m_lua.CallHook("onRun");
        return;
    }

    // 外置插件回调命令（PCF_COMMANDS 提供，path 为空）：分发回插件执行。
    // 静态插件命令（path 非空）不走此分支，与普通命令同样落入下方 Launch。
    if (cmd->fromExtPlugin && cmd->path.IsEmpty())
    {
        m_lastRunCmd = *cmd;
        m_hasLastRun = true;
        RecordRun(cmd);
        ClearSearchBox();
        if (hideAfter)
            ShowWindow(SW_HIDE);
        if (!CPluginHost::Get().ExecuteExtCommand(cmd->extPlugin, cmd->extCmdId))
        {
            ::MessageBox(m_hWnd,
                         CString(_T("插件命令无法执行：插件 [")) + cmd->extPlugin +
                         _T("] 未加载或未处理该命令。"),
                         _T("ALMRun"), MB_ICONERROR | MB_OK);
        }
        if (borrowedRef > 0)
        {
            InvalidateLastRunRef(borrowedRef);
            m_lua.ReleaseRef(borrowedRef);
        }
        m_lua.CallHook("onRun");
        return;
    }

    // 预处理（前缀剥离 / 单实例检查 / {%p} 系列替换 / 环境变量展开 /
    // 工作目录推导 / 显示方式解析）；单实例命中与参数框取消在钩子之前短路
    SystemServices::PreparedLaunch prep;
    SystemServices::PrepareResult pr = SystemServices::PrepareLaunch(
        *cmd, userArg, m_hWnd, NULL, CString(), cmd->workdir,
        m_cfg.expandEnvVars, prep);
    if (pr == SystemServices::PR_SingleProcHandled)
    {
        // '?' 唯一进程命中：不重复启动，不记录 lastRun/fav（对齐原版）
        ClearSearchBox();
        if (hideAfter)
            ShowWindow(SW_HIDE);
        return;
    }
    if (pr == SystemServices::PR_Builtin)
    {
        // 内置命令（{win}d/{win}l）已执行：跳过钩子与再执行，
        // 自然落入下方成功路径记录（对齐原版 Launch 返回 true）
    }
    else if (pr != SystemServices::PR_Ok)
    {
        return;   // {%p+} 强制参数框被取消：静默（对齐原版）
    }
    else
    {
        // CmdCallFunc 钩子：主程序统一完成变量替换等预处理后，把成品交给
        // 脚本决定接管（返回 true，脚本自行执行）或放行（false/nil → 执行）
        if (m_lua.IsReady() && m_lua.CallCmdCallFunc(prep.exe, prep.args,
                                                     prep.workDir, prep.show))
        {
            m_lastRunCmd = *cmd;
            m_hasLastRun = true;
            RecordRun(cmd);
            ClearSearchBox();
            if (hideAfter)
                ShowWindow(SW_HIDE);
            m_lua.CallHook("onRun");
            return;
        }
    }

    bool launchOk = true;
    if (pr == SystemServices::PR_Ok)
        launchOk = SystemServices::ExecutePrepared(prep, m_cfg.disableWow64);
    if (launchOk)
    {
        m_lastRunCmd = *cmd;   // 记录上次成功运行的命令（Alt+L 重跑）
        m_hasLastRun = true;
        // RecordRun 之后 cmd 指针不得再解引用（RecordRun/后续 DB 写入或 Lua
        // 钩子理论上可能触发 ReloadItems 重建 m_items 使指针失效），先取值
        const CString cmdName = cmd->name;
        RecordRun(cmd);        // 使用频率 +1
        // 最常用/收藏（原版 RememberFavouratMatch）：记录“输入首字符 -> 命令名”
        if (m_cfg.rememberFavourite)
        {
            CString key;
            m_search.GetTextString(key);
            key.Trim();
            if (!key.IsEmpty())
            {
                m_cmdMgr.Db().FavSet(key.Left(1), cmdName);
            }
        }
        ClearSearchBox();   // 启动后自动清空
        if (hideAfter)
            ShowWindow(SW_HIDE);
        m_lua.CallHook("onRun");
    }
    else
    {
        // 启动失败：弹出原因提示（用户取消强制参数输入时无错误文本，静默）
        CString err = SystemServices::GetLastErrorText();
        if (!err.IsEmpty())
            ::MessageBox(m_hWnd, err, _T("ALMRun"), MB_ICONERROR | MB_OK);
        // 仅当“命令/文件/路径不存在”时才尝试 Lua onUndefinedCommand（对齐原版：
        // onUndefinedCommand 用于未找到命令；其它启动失败如权限/关联问题不触发）
        int errCode = SystemServices::GetLastErrorCode();
        if ((errCode == ERROR_FILE_NOT_FOUND || errCode == ERROR_PATH_NOT_FOUND) &&
            m_lua.IsReady())
            m_lua.CallUndefinedCommand(cmd->path, userArg);
    }
}

// 执行 Lua 脚本命令（--LUA 开头，其后为 Lua 代码）
// 回收 Lua 脚本命令的工作线程。
// joinAll=false：只回收已结束的线程（WaitForSingleObject 0ms 探测），常规调用零阻塞。
// joinAll=true：退出前等待全部结束；单个线程最多等 5 秒，超时则 detach 放行——
// 死循环脚本不能把退出流程一起拖死，这是必要的兜底。
void CMainFrame::ReapLuaWorkers(bool joinAll)
{
    std::lock_guard<std::mutex> lk(m_luaWorkersMtx);
    // 退出等待总预算（不是每线程一份）：死循环脚本不能把退出流程一直拖死，
    // 预算耗尽后一律 detach 放行，这是必要的兜底。
    const DWORD deadline = ::GetTickCount() + 5000;
    for (size_t i = 0; i < m_luaWorkers.size(); )
    {
        std::thread& th = m_luaWorkers[i];
        if (!th.joinable())
        {
            m_luaWorkers.erase(m_luaWorkers.begin() + i);
            continue;
        }
        DWORD ms = 0;
        if (joinAll)
        {
            DWORD now = ::GetTickCount();
            ms = (now >= deadline) ? 0 : (deadline - now);
        }
        if (::WaitForSingleObject(th.native_handle(), ms) == WAIT_OBJECT_0)
        {
            th.join();   // 已结束：立即返回
            m_luaWorkers.erase(m_luaWorkers.begin() + i);
        }
        else if (joinAll && ms == 0)
        {
            DbgLog(_T("[MF] ReapLuaWorkers: budget exhausted -> detach\n"));
            th.detach();
            m_luaWorkers.erase(m_luaWorkers.begin() + i);
        }
        else
        {
            ++i;   // 仍在运行且未到预算：保留，下次再回收
        }
    }
}

void CMainFrame::LaunchLuaCommand(const CCommand* cmd, bool hideAfter)
{
    // 先完成 UI 收尾：记录上次运行、清空输入、隐藏主窗口（与普通命令一致）
    m_lastRunCmd = *cmd;   // 记录上次成功运行的命令（Alt+L 重跑）
    m_hasLastRun = true;
    RecordRun(cmd);
    ClearSearchBox();
    if (hideAfter)
        ShowWindow(SW_HIDE);

    if (!m_lua.IsReady())
    {
        CString msg;
        if (CLuaApi::LastErrText().IsEmpty())
            msg = _T("此命令为 Lua 脚本命令，但 Lua 引擎未就绪。\n")
                  _T("请将匹配位数的 lua51.dll 放到程序目录后重试。");
        else
            msg.Format(_T("此命令为 Lua 脚本命令，但 Lua 引擎未就绪：\n%s\n\n")
                       _T("详细原因见 almrun_debug.log（需设置 ALMRUN_DEBUG 环境变量）"),
                       (LPCTSTR)CLuaApi::LastErrText());
        ::MessageBox(m_hWnd, msg, _T("ALMRun"),
                     MB_ICONINFORMATION | MB_OK);
    }
    else
    {
        // 注入 args / cmdID 全局变量后，在工作线程执行 Lua，避免阻塞主线程 UI
        CString escArgs = cmd->args;
        escArgs.Replace(_T("\\"), _T("\\\\"));
        escArgs.Replace(_T("'"), _T("\\'"));
        CString luaCode;
        luaCode.Format(_T("args='%s'\ncmdID=0\n%s"),
                       (LPCTSTR)escArgs, (LPCTSTR)cmd->path.Mid(5));

        // 先回收已结束的工作线程，避免容器随命令执行次数无限增长
        ReapLuaWorkers(false);
        // 保留 joinable 句柄：退出前统一等待，避免 detach 线程在进程退出时
        // 仍在运行（静态析构/CRT 终止期的未定义行为）。
        std::lock_guard<std::mutex> lk(m_luaWorkersMtx);
        m_luaWorkers.emplace_back([luaCode]() {
            CLuaEngine engine;   // 独立 Lua state，不影响主线程引擎
            if (engine.Init())
            {
                if (!engine.RunString(luaCode))
                    DbgLog(_T("[MF] Lua cmd exec error\n"));
            }
            else
            {
                DbgLog(_T("[MF] Lua cmd: engine init failed: %ls\n"),
                       (LPCTSTR)CLuaApi::LastErrText());
            }
        });
    }
}

void CMainFrame::RunCommandManager()
{
    CCmdManagerDlg dlg(m_cmdMgr, m_cfg.duplicateCmd);
    dlg.DoModal();
    // 关闭后刷新
    LoadCommands();
    BuildIconList();
    RefreshListIcons();
    ApplyTheme();
    RegisterHotKeys();   // 命令热键可能变化，重新注册
}

// Alt+L：重跑上次成功运行的命令（含参数）
void CMainFrame::RunLastCommand()
{
    if (!m_hasLastRun || m_lastRunCmd.path.IsEmpty())
        return;
    DbgLog(_T("[MF] run last command '%ls'\n"),
           (LPCTSTR)m_lastRunCmd.GetCmdLine());
    LaunchCommand(&m_lastRunCmd, m_cfg.hideOnStart);
}

// 使用频率统计：启动成功后 +1（key 见 BuildRunKey）。
// 无条件记录（UPSERT 单条小写、启动属低频，无性能压力）：即使当前关闭
// orderByFrequency 也照常累计，用户之后打开开关即可立刻获得完整历史。
// DB 不可用/失败静默忽略，绝不影响启动流程。
void CMainFrame::RecordRun(const CCommand* cmd)
{
    if (cmd == NULL || !m_cmdMgr.Db().IsOpen())
        return;
    m_cmdMgr.Db().RunOnce(BuildRunKey(*cmd));
}

// F1：关于窗口
void CMainFrame::RunAbout()
{
    CAboutDlg dlg;
    dlg.DoModal();
}

// 应用行为配置（托盘显隐 / 窗口置顶）
void CMainFrame::ApplyConfig()
{
    if (m_cfg.showTrayIcon && !m_tray.IsAdded())
        m_tray.Add(m_hWnd, m_hIcon, _T("ALMRun 快速启动  ·  Alt+R 唤起"));
    else if (!m_cfg.showTrayIcon && m_tray.IsAdded())
        m_tray.Remove();
    ::SetWindowPos(m_hWnd, m_cfg.stayOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                   0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void CMainFrame::RunConfig()
{
    // 配置/插件管理/插件设置对话框打开期间抑制插件自动 Rescan（避免把正弹着
    // 对话框的插件模块 FreeLibrary）；关闭后恢复，未决变化由轮询线程自动补做。
    CPluginHost::Get().SetUiBusy(true);
    CConfigDlg dlg;
    dlg.DoModal();
    CPluginHost::Get().SetUiBusy(false);
    // 重新加载配置并重注册热键 / 应用行为配置
    m_cfg.Load();
    RegisterHotKeys();
    BuildGestureMap();                // 命令数据可能变化：先刷新宿主映射
    // 插件启用位本会话有变更时做完整卸载+重扫（即时生效），否则维持原语义
    // 只 ApplyAll（配置变化时插件重读自身 ini / 重装钩子）
    CPluginHost::Get().ReloadIfDirty(m_hWnd);
    RefreshExtCommands();             // 插件命令集可能变化：重收集并重建 final 池
    ApplyTheme();
    ApplyConfig();   // 托盘显隐 / 窗口置顶即时生效
    // 数字索引模式可能变化，同步到列表角标显示
    m_list.SetIndexFrom0to9(m_cfg.indexFrom0to9 != 0);
    m_list.Invalidate();
    // 空格键启动开关可能变化，同步到搜索框
    m_search.SetSpaceLaunch(m_cfg.spaceKey);
}

// ---- 列表右键菜单动作 ----

// 以管理员身份运行选中命令（保留 @隐藏 等前缀修饰）
void CMainFrame::RunAsSelectedCommand()
{
    const CCommand* cmd = m_list.GetSelectedCommand();
    if (cmd == NULL || cmd->path.IsEmpty())
        return;
    if (cmd->path.Left(5).CompareNoCase(_T("--LUA")) == 0)
        return;   // Lua 脚本命令不支持以管理员身份运行
    // 参数模式（">>" 后）与空格分隔都支持
    CString userArg = GetEffectiveUserArg();
    SystemServices::CmdModifier mod;
    CString exe = SystemServices::ParsePrefix(cmd->path, mod);
    CString args;
    // 特殊参数替换（path 与 args 都支持；exe 会被原地替换）
    if (!SystemServices::PrepareArgs(cmd->args, exe, userArg, mod.forceArgs,
                                     cmd->name, args, m_hWnd))
        return;   // 用户取消强制参数输入
    exe = SystemServices::ExpandEnv(exe);
    if (m_cfg.expandEnvVars)
        args = SystemServices::ExpandEnv(args);
    ::ShellExecute(m_hWnd, _T("runas"), exe, args, NULL,
                   mod.hideWindow ? SW_HIDE : SW_SHOWNORMAL);
}

// 编辑选中命令：打开编辑框，确认后写回配置并刷新（自动扫描命令编辑后转为用户命令）
void CMainFrame::EditSelectedCommand()
{
    const CCommand* cmd = m_list.GetSelectedCommand();
    if (cmd == NULL)
        return;
    if (cmd->autoScan)
        return;   // 扫描命令只读，不可编辑
    long long dbId = cmd->dbId;
    const CCommand* src = m_cmdMgr.GetById(dbId);
    if (src == NULL)
        return;
    CAddCmdDlg dlg;
    dlg.SetCommand(*src);
    if (dlg.DoModal() == IDOK)
    {
        CCommand newCmd = dlg.GetCommand();
        newCmd.autoScan = false;   // 编辑后视为用户命令，写回配置
        // 检查写回结果：UpdateById 可能因 SQLITE_BUSY / 约束冲突失败，
        // 忽略返回值会让用户以为已保存（下次启动即丢失修改）。
        if (!m_cmdMgr.UpdateById(dbId, newCmd))   // 保留固定 id 与 sortId，写库+刷新
        {
            MessageBox(_T("保存命令失败：数据库写入被拒绝。\n\n请重试；若其它实例正在写入，稍候再试。"),
                       _T("编辑命令"), MB_OK | MB_ICONERROR);
            return;
        }
        RefreshCommands();
    }
}

// 删除选中命令（自动扫描 / Lua 命令不可删）
void CMainFrame::DeleteSelectedCommand()
{
    const CCommand* cmd = m_list.GetSelectedCommand();
    if (cmd == NULL || cmd->autoScan ||
        cmd->path.Left(5).CompareNoCase(_T("--LUA")) == 0)
        return;   // ALTRun 导入的命令只读，不可删除
    if (::MessageBox(m_hWnd, _T("确定删除该命令？"), _T("ALMRun"),
                     MB_YESNO | MB_ICONQUESTION) != IDYES)
        return;
    if (!m_cmdMgr.RemoveById(cmd->dbId))   // 按固定 items.id 删除，写库+刷新
        return;
    RefreshCommands();
}

// 添加新命令
void CMainFrame::AddNewCommand()
{
    // 新命令写入 SQLite almrun.db（独立存储），ALTRun 只读源不受影响
    CAddCmdDlg dlg;
    // 以当前选中（右键点击）的命令为模板预填新命令表单
    const CCommand* src = m_list.GetSelectedCommand();
    if (src != NULL)
    {
        CCommand tpl = *src;
        tpl.hotkey.Empty();   // 清空热键：避免与源命令热键重复冲突
        tpl.gesture.Empty();  // 同理：清空鼠标手势（全局唯一，避免与源命令冲突）
        tpl.autoScan = false; // 扫描命令仅作模板，新命令是用户命令
        dlg.SetCommand(tpl);
    }
    if (dlg.DoModal() == IDOK)
    {
        CCommand nc = dlg.GetCommand();
        // 对齐原版 DuplicateCMD：重名/热键重复检查（含 Lua 命令）
        std::vector<CCommand> all = m_cmdMgr.GetAll();
        std::vector<CCommand> lua;
        m_cmdMgr.GetLuaCommands(lua);
        all.insert(all.end(), lua.begin(), lua.end());
        CString err = CCommandManager::CheckAddConflict(all, nc, m_cfg.duplicateCmd);
        if (!err.IsEmpty())
        {
            MessageBox(err, _T("添加命令"), MB_OK | MB_ICONWARNING);
            return;
        }
        m_cmdMgr.Add(nc);   // Add 已写 DB + 刷新缓存 + 重建
        RefreshCommands();
    }
}

void CMainFrame::RefreshCommands()
{
    // 命令列表重建会失效 m_paramLockCmd 指针，退出参数模式
    ExitParamMode();
    LoadCommands();
    BuildIconList();
    RefreshListIcons();
    UpdateStatusBar();
    RegisterHotKeys();   // 命令热键可能变化，重新注册
}

void CMainFrame::ExitApp()
{
    m_quitting = true;
    // items 改动已通过 Add/RemoveById/UpdateById/SaveItems 即时落库，退出无需再保存
    m_tray.Remove();
    m_hotkeys.UnregisterAll();
    DestroyWindow();
}

// ============================================================
// IPC / 拖放
// ============================================================
void CMainFrame::AddPendingPaths(const std::vector<std::wstring>& paths)
{
    if (paths.empty())
        return;
    // 单个文件：弹出"添加命令"窗口，确认/编辑后添加（预填路径与名称）
    if (paths.size() == 1)
    {
        CCommand cmd;
        cmd.path = paths[0].c_str();
        CString p = cmd.path;
        int pos = p.ReverseFind(_T('\\'));
        if (pos >= 0) p = p.Mid(pos + 1);
        int dot = p.ReverseFind(_T('.'));
        if (dot > 0) p = p.Left(dot);
        cmd.name = p;
        cmd.isDir = (::GetFileAttributes(cmd.path) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        CAddCmdDlg dlg;
        dlg.SetCommand(cmd);
        if (dlg.DoModal() != IDOK)
            return;   // 取消则不添加
        CCommand nc = dlg.GetCommand();
        // 对齐原版 DuplicateCMD：重名/热键重复检查（含 Lua 命令）
        std::vector<CCommand> all = m_cmdMgr.GetAll();
        std::vector<CCommand> lua;
        m_cmdMgr.GetLuaCommands(lua);
        all.insert(all.end(), lua.begin(), lua.end());
        CString err = CCommandManager::CheckAddConflict(all, nc, m_cfg.duplicateCmd);
        if (!err.IsEmpty())
        {
            MessageBox(err, _T("添加命令"), MB_OK | MB_ICONWARNING);
            return;
        }
        m_cmdMgr.Add(nc);
        LoadCommands();
        BuildIconList();
        RefreshListIcons();
        return;
    }
    // 多个文件：直接添加（批量场景避免逐个弹窗）
    for (size_t i = 0; i < paths.size(); ++i)
    {
        CCommand cmd;
        cmd.path = paths[i].c_str();
        CString p = cmd.path;
        int pos = p.ReverseFind(_T('\\'));
        if (pos >= 0) p = p.Mid(pos + 1);
        int dot = p.ReverseFind(_T('.'));
        if (dot > 0) p = p.Left(dot);
        cmd.name = p;
        cmd.isDir = (::GetFileAttributes(cmd.path) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        m_cmdMgr.Add(cmd);
    }
    LoadCommands();   // Add 已即时落库，仅刷新缓存
    BuildIconList();
    RefreshListIcons();
}

void CMainFrame::OnDropFiles(HDROP hDrop)
{
    UINT count = ::DragQueryFile(hDrop, 0xFFFFFFFF, NULL, 0);
    std::vector<std::wstring> paths;
    for (UINT i = 0; i < count; ++i)
    {
        TCHAR buf[MAX_PATH] = { 0 };
        ::DragQueryFile(hDrop, i, buf, MAX_PATH);
        paths.push_back(buf);
    }
    ::DragFinish(hDrop);
    AddPendingPaths(paths);   // 不唤起主窗口：单文件弹添加窗、多文件直接添加
}

// WM_COPYDATA：第二实例把"发送到"的文件路径传过来（kCopyDataCmdArgs，\n 分隔）
LRESULT CMainFrame::OnCopyData(UINT /*uMsg*/, WPARAM /*wParam*/,
                               LPARAM lParam, BOOL& /*bHandled*/)
{
    const COPYDATASTRUCT* pcds = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
    if (pcds == NULL || pcds->dwData != kCopyDataCmdArgs || pcds->lpData == NULL)
        return TRUE;
    // 数据为以 \n 分隔的命令行参数（宽字符）
    std::wstring payload(reinterpret_cast<const wchar_t*>(pcds->lpData),
                         pcds->cbData / sizeof(wchar_t));
    std::vector<std::wstring> paths;
    size_t pos = 0;
    while (pos < payload.size())
    {
        size_t nl = payload.find(L'\n', pos);
        if (nl == std::wstring::npos)
            nl = payload.size();
        std::wstring item = payload.substr(pos, nl - pos);
        // 去掉尾部 \0（cbData 含结尾空字符）
        while (!item.empty() && item[item.size() - 1] == L'\0')
            item.pop_back();
        if (!item.empty())
            paths.push_back(item);
        pos = nl + 1;
    }
    if (!paths.empty())
        AddPendingPaths(paths);   // 单文件弹窗、多文件直接添加；不唤起主窗口
    return TRUE;
}

// 主窗口获得焦点（点击空白、右键菜单关闭等）时，输入焦点始终保持在搜索框
void CMainFrame::OnSetFocus(CWindow /*wndOld*/)
{
    if (m_search.m_hWnd)
        m_search.SetFocus();
}

void CMainFrame::OnActivateApp(BOOL bActive, DWORD /*dwThreadID*/)
{
    // 失去应用激活（焦点切到其他程序）时自动隐藏主界面（对齐原版 EvtActive；可配置）
    if (!bActive && m_cfg.hideOnDeactivate)
        ShowWindow(SW_HIDE);
}

LRESULT CMainFrame::OnActivate(UINT, WPARAM, LPARAM, BOOL&)
{
    ShowMain(true);
    return 0;
}

LRESULT CMainFrame::OnQuit(UINT, WPARAM, LPARAM, BOOL&)
{
    ExitApp();
    return 0;
}

LRESULT CMainFrame::OnEditFocus(UINT, WPARAM wParam, LPARAM, BOOL&)
{
    m_searchFocused = (wParam != 0);
    InvalidateRect(GetSearchRect(), FALSE);
    return 0;
}

LRESULT CMainFrame::OnListSelChanged(UINT, WPARAM, LPARAM, BOOL&)
{
    UpdateStatusBar();
    RequestIconsForVisible();   // 选择/滚动变化时渐进补 Everything 图标
    return 0;
}

LRESULT CMainFrame::OnListActivate(UINT, WPARAM, LPARAM, BOOL&)
{
    LaunchSelected(m_cfg.hideOnStart);
    return 0;
}

LRESULT CMainFrame::OnThemeChanged(UINT, WPARAM, LPARAM, BOOL&)
{
    ApplyTheme();
    return 0;
}

// ============================================================
// 命令行动态处理 / 计时器 / 关闭
// ============================================================
void CMainFrame::ProcessCommandLine(LPCTSTR lpCmdLine)
{
    if (lpCmdLine == NULL || lpCmdLine[0] == 0)
        return;

    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(lpCmdLine, &argc);
    if (argv == NULL || argc == 0)
        return;

    std::vector<std::wstring> paths;
    bool min = false;
    for (int i = 0; i < argc; ++i)
    {
        if (_wcsicmp(argv[i], L"-min") == 0 || _wcsicmp(argv[i], L"/min") == 0)
            min = true;
        else
            paths.push_back(argv[i]);
    }
    ::LocalFree(argv);

    if (min)
        ShowWindow(SW_HIDE);

    if (!paths.empty())
        AddPendingPaths(paths);
}

void CMainFrame::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == kTimerEverythingDebounce)
    {
        // 防抖到点：真正发起 Everything 查询（后台线程执行）
        ::KillTimer(m_hWnd, kTimerEverythingDebounce);
        if (!m_pendingEvQuery.IsEmpty())
            m_evSearch.Search(m_pendingEvQuery, 200,
                              m_cfg.everythingMatchPath
                                  ? EVERYTHING_IPC_MATCHPATH : 0,
                              m_cfg.everythingIconCount);
        return;
    }
    // Lua 定时器：若有与本次 nIDEvent 对应的回调则执行
    auto it = m_luaTimerRefs.find(nIDEvent);
    if (it != m_luaTimerRefs.end() && m_lua.IsReady())
    {
        // 防重入：Lua 回调内部若弹出模态框（message()）会另起一层消息循环，
        // 同一 WM_TIMER 可能再次进入本分支，造成回调交错执行、
        // 引用被重复释放。执行期间直接丢弃重入的定时器消息。
        if (m_luaTimerBusy)
            return;
        m_luaTimerBusy = true;
        const int  ref     = it->second;
        auto       itOne   = m_luaTimerOneShot.find(nIDEvent);
        const bool oneShot = (itOne != m_luaTimerOneShot.end()) && itOne->second;
        m_lua.CallRef(ref);
        // 一次性定时器：执行后自动注销。
        // 回调期间 Lua 可能已自行 clearTimer（表项被删），故需重查后再清理，
        // 避免对已失效迭代器 / 已释放引用做二次操作。
        if (oneShot)
        {
            auto it2 = m_luaTimerRefs.find(nIDEvent);
            if (it2 != m_luaTimerRefs.end() && it2->second == ref)
            {
                ::KillTimer(m_hWnd, nIDEvent);
                m_lua.ReleaseRef(ref);   // 归还 registry 引用
                m_luaTimerRefs.erase(it2);
                m_luaTimerOneShot.erase(nIDEvent);
            }
        }
        m_luaTimerBusy = false;
        return;
    }
}

LRESULT CMainFrame::OnCommand(UINT /*uMsg*/, WPARAM wParam, LPARAM /*lParam*/,
                              BOOL& /*bHandled*/)
{
    DbgLog(_T("[MF] OnCommand wParam=0x%X hi=0x%X\n"),
           (unsigned)LOWORD(wParam), (unsigned)HIWORD(wParam));
    // 搜索框内容变化 → 实时过滤
    if (LOWORD(wParam) == 1 && HIWORD(wParam) == EN_CHANGE)
        OnSearchChanged();

    // 列表右键菜单命令
    switch (LOWORD(wParam))
    {
    case IDM_CMD_RUN:
        LaunchCommand(m_list.GetSelectedCommand(), m_cfg.hideOnStart);
        break;
    case IDM_CMD_RUNAS:
        RunAsSelectedCommand();
        break;
    case IDM_CMD_OPENDIR:
        OpenContainingFolder();
        break;
    case IDM_CMD_EDIT:
        EditSelectedCommand();
        break;
    case IDM_CMD_DEL:
        DeleteSelectedCommand();
        break;
    case IDM_CMD_ADD:
        AddNewCommand();
        break;
    case IDM_TRAY_CMDMGR:
        RunCommandManager();
        break;
    case IDM_TRAY_CONFIG:
        RunConfig();
        break;
    case IDM_TRAY_REFRESH:
        ReloadScripts();   // 主动刷新：重载 Lua 脚本 + 重建命令（等价 ReConfig）
        break;
    case IDM_TRAY_EXIT:
        ExitApp();
        break;
    }
    return 0;
}

void CMainFrame::OnClose()
{
    // 点击关闭 = 隐藏（托盘常驻）
    if (!m_quitting)
    {
        ShowWindow(SW_HIDE);
        return;
    }
    DestroyWindow();
}

void CMainFrame::OnDestroy()
{
    DbgLog(_T("[MF] OnDestroy enter\n"));
    // 插件卸载（含 gesture 的 WH_MOUSE_LL 摘钩）必须排在最前：
    // 低级鼠标钩子装在 UI 线程，回调靠该线程泵消息驱动。退出期下面的
    // ReapLuaWorkers / StopBackgroundScan / 各路 join 都会让主线程长时间
    // 不泵消息，期间每个系统鼠标事件都要等 LowLevelHooksTimeout 才放行 ——
    // 表现为"退出时整个系统卡一下"。先摘钩再收尾，主线程阻塞就不再影响
    // 全局输入。
    CPluginHost::Get().UnloadAll();
    CPluginHost::Get().StopAutoRescan();   // 停插件轮询线程并 join（已无插件可加载）
    // 记忆窗口位置（原版 SaveWinPos）
    if (m_cfg.saveWinPos)
    {
        CRect rc;
        GetWindowRect(&rc);
        CString ini = CCommandManager::GetConfigIniPathForWrite();
        ::IniWriteInt(_T("window"), _T("WinLeft"), rc.left, ini);
        ::IniWriteInt(_T("window"), _T("WinTop"), rc.top, ini);
    }
    m_tray.Remove();
    m_hotkeys.UnregisterAll();
    UnregisterCmdHotkeys();
    LuaClearAllTimers();   // 归还全部 Lua 定时器回调的 registry 引用
    ReapLuaWorkers(true);  // 等待 Lua 脚本命令线程结束（避免 detach 线程在退出期运行）
    if (m_il)   // 系统图标列表不销毁，仅置空
        m_il = NULL;
    if (m_hIcon)
        ::DestroyIcon(m_hIcon);
    DbgLog(_T("[MF] OnDestroy before StopBackgroundScan\n"));
    m_cmdMgr.StopBackgroundScan();   // 停止后台扫描线程并 join
    DbgLog(_T("[MF] OnDestroy after StopBackgroundScan\n"));
    m_evSearch.Uninit();
    // 丢弃队列中尚未派发的后台结果（Everything 结果 / 图标 / Lua 测试），
    // 这些消息携带堆负载；窗口销毁后消息会被系统直接丢弃，必须先释放。
    DrainPostedPayloads();
    LuaClearAllGestures();
    ::PostQuitMessage(0);
    DbgLog(_T("[MF] OnDestroy exit\n"));
}

// ============================================================
// 鼠标手势
// ============================================================

// 遍历 items 缓存构建「手势序列 → 命令 dbId」。
// 存 dbId 而非指针：m_items 是 vector，命令编辑保存会重建缓存使指针失效。
void CMainFrame::BuildGestureMap()
{
    m_gestureMap.clear();
    const std::vector<CCommand>& all = m_cmdMgr.GetAll();
    for (size_t i = 0; i < all.size(); ++i)
    {
        CString g = all[i].gesture;
        g.Trim();
        g.MakeUpper();
        if (g.IsEmpty() || !GestureIsValid(g))
            continue;
        m_gestureMap[g] = all[i].dbId;
    }
    DbgLog(_T("[MF] gesture map built: %d\n"), (int)m_gestureMap.size());
}

// 拖动中实时查找当前序列对应的命令名（gesture 插件轨迹提示用；
// 优先级与 ExecGestureRoute 分派一致：脚本手势 > 命令绑定 > addCommand）。
// 空串 = 无匹配（插件据此不显示提示文字）。
CString CMainFrame::FindGestureHint(const CString& seq)
{
    CString key = seq;
    key.MakeUpper();

    // 1) Lua registerGesture 注册的手势：函数回调无显示名，给固定标识
    if (m_luaGestures.find(key) != m_luaGestures.end())
        return _T("[Lua 脚本手势]");

    // 2) 命令绑定的手势（与 BuildGestureMap 同源）
    const CCommand* cmd = NULL;
    if (FindGestureTarget(seq, cmd) && cmd != NULL)
        return cmd->name.IsEmpty() ? cmd->path : cmd->name;

    // 3) addCommand{gesture=} 注册的 Lua 动态命令
    int luaIdx = m_cmdMgr.FindLuaCommandByGesture(key);
    if (luaIdx >= 0)
    {
        CCommand lc;
        if (m_cmdMgr.GetLuaCommandByIdx(luaIdx, lc))
            return lc.name;
    }
    return CString();
}

// 插件识别出序列后的执行路由（HostApi.ExecGesture 服务实现）。
// 与轨迹提示的优先级一致：脚本手势 → DB 命令绑定 → addCommand 命令。
// 返回是否命中执行（FALSE = 未绑定，插件据此让轨迹闪红提示）。
bool CMainFrame::ExecGestureRoute(const CString& seq)
{
    if (seq.IsEmpty())
        return false;

    // 1) Lua 注册的手势优先（脚本级，与原版「Lua 配置优先」一致）
    auto itLua = m_luaGestures.find(seq);
    if (itLua != m_luaGestures.end())
    {
        // 与命令分支一致：脚本常用 {%p} 取当前输入，残留搜索文本会被当成参数
        ClearSearchBox();
        if (m_lua.IsReady())
            m_lua.CallRef(itLua->second, CString(), 0);
        return true;
    }

    // 2) 命令绑定的手势（与热键同级：直接走 LaunchCommand）
    const CCommand* cmd = NULL;
    if (FindGestureTarget(seq, cmd) && cmd != NULL)
    {
        // 必须清空搜索框：否则残留文本会被当作 {%p} 用户参数污染手势命令
        ClearSearchBox();
        LaunchCommand(cmd, true);
        return true;
    }

    // 3) addCommand{gesture=} 注册的 Lua 动态命令（精确匹配；luaRef 归命令所有）
    int luaIdx = m_cmdMgr.FindLuaCommandByGesture(seq);
    if (luaIdx >= 0)
    {
        CCommand lc;
        if (m_cmdMgr.GetLuaCommandByIdx(luaIdx, lc) && lc.luaRef > 0 && m_lua.IsReady())
        {
            ClearSearchBox();
            LaunchCommand(&lc, true);   // LaunchCommand 内部 CallRef；拷贝保证指针有效
            return true;
        }
    }

    DbgLog(_T("[MF] gesture '%s' not bound\n"), (LPCTSTR)seq);
    return false;
}

bool CMainFrame::FindGestureTarget(const CString& seq, const CCommand*& cmd) const
{
    CString key = seq;
    key.MakeUpper();

    auto it = m_gestureMap.find(key);
    // 宽松匹配开关在 gesture 插件的 ini 里，宿主经 PluginHost 缓存读取
    if (it == m_gestureMap.end() && CPluginHost::Get().GestureMatchMode() == 1)
    {
        // 宽松匹配：输入是某绑定序列的前缀时，取最短的那条
        CString best;
        for (auto it2 = m_gestureMap.begin(); it2 != m_gestureMap.end(); ++it2)
        {
            if (it2->first.Find(key) != 0)
                continue;
            if (best.IsEmpty() || it2->first.GetLength() < best.GetLength())
                best = it2->first;
        }
        if (!best.IsEmpty())
            it = m_gestureMap.find(best);
    }
    if (it == m_gestureMap.end())
        return false;
    cmd = m_cmdMgr.GetById(it->second);
    return cmd != NULL;
}

bool CMainFrame::LuaRegisterGesture(const CString& seq, int luaRef)
{
    CString key = GestureNormalize(seq);
    if (!GestureIsValid(key))
    {
        if (m_lua.IsReady())
            m_lua.ReleaseRef(luaRef);
        return false;
    }
    auto it = m_luaGestures.find(key);
    if (it != m_luaGestures.end() && m_lua.IsReady())
        m_lua.ReleaseRef(it->second);   // 同序列重复注册：释放旧回调
    m_luaGestures[key] = luaRef;
    return true;
}

void CMainFrame::LuaClearAllGestures()
{
    if (m_lua.IsReady())
    {
        for (auto it = m_luaGestures.begin(); it != m_luaGestures.end(); ++it)
            m_lua.ReleaseRef(it->second);
    }
    m_luaGestures.clear();
}
