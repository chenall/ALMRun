// CmdSample.cpp - 命令/查询/内嵌配置页插件示例
//   ALMRUN_PCF_COMMANDS + ALMRUN_PCF_QUERY + ALMRUN_PCF_PAGE（v3）
//
// 向主列表/搜索注入 3 条常驻演示命令，并演示两种执行模型：
//   · 静态命令（path 非空）：宿主复用现有启动路由（SystemServices::Launch）；
//   · 回调命令（path 空）：宿主执行时回调 ExecuteCommand(id)。
// 同时声明 PCF_QUERY（每次输入把原文分发回来做动态匹配 → 「插件查询」组）
// 与 PCF_PAGE（v3：在宿主「插件设置」对话框的容器里创建内嵌配置页 —— 不再
// 自弹模态框、不需要自己的 rc/对话框模板，根治资源实例/自带对话框缺陷）。
//
// v3 契约演示点（对照 AlmrunPluginApi.h）：
//   · apiVer = ALMRUN_PLUGIN_API_VER（=3），pluginVer = 3；
//   · CreateConfigPage(hwndPage, theme)：在容器内建自绘 root 子窗口 + 控件，
//     控件变更即时写 plugins\cmdsample\cmdsample.ini（沿用插件自持配置约定）。
//
// 特意保持最小依赖：不用 WTL/STL 跨界对象、不带 rc —— 一个新插件该有的
// 宿主交互都在这一个文件里，可作为开发模板。
#include "stdafx.h"
#include <stdio.h>   // _snwprintf_s (diagnostic logging)

namespace {

AlmrunHostApi  g_host = NULL;
AlmrunHostCtx  g_hostCtx = NULL;
wchar_t        g_iniPath[MAX_PATH] = { 0 };   // plugins\cmdsample\cmdsample.ini

// 命令集（PCF_COMMANDS）：静态数组即可；v3 强绑定按 sizeof(AlmrunExtCmd) 定长
AlmrunExtCmdT s_cmds[] =
{
    { L"demo-notepad", L"示例：记事本",
      L"cmdsample 静态命令（走宿主启动路由）", L"notepad.exe", NULL,
      L"notepad.exe", 0 },
    { L"demo-about", L"示例：关于插件",
      L"cmdsample 回调命令（插件自执行）", NULL, NULL, NULL, 0 },
    { L"demo-log", L"示例：写调试日志",
      L"cmdsample 回调命令（HostApi.Log 演示）", NULL, NULL, NULL, 0 },
};

// 动态查询池（PCF_QUERY）+ Query 输出缓冲（命中 + 哨兵 id==NULL）
AlmrunExtCmdT s_queryPool[] =
{
    { L"q-notepad", L"记事本（查询）",
      L"PCF_QUERY 动态命中 · 静态命令 notepad.exe", L"notepad.exe", NULL,
      L"notepad.exe", 90 },
    { L"q-calc", L"计算器（查询）",
      L"PCF_QUERY 动态命中 · 静态命令 calc.exe", L"calc.exe", NULL,
      L"calc.exe", 70 },
    { L"q-about", L"关于插件（查询）",
      L"PCF_QUERY 动态命中 · 回调命令（ExecuteCommand）", NULL, NULL, NULL, 20 },
    { L"q-log", L"写调试日志（查询）",
      L"PCF_QUERY 动态命中 · 回调命令（ExecuteCommand）", NULL, NULL, NULL, 10 },
};
AlmrunExtCmdT s_qbuf[sizeof(s_queryPool) / sizeof(s_queryPool[0]) + 1];

// ---- PCF_PAGE 内嵌配置页（纯 Win32：自绘 root + 控件）----

const int kCtlGreeting = 100;          // 演示复选框控件 ID
const wchar_t kPageClass[] = L"ALMRun.SamplePage.Root";
AlmrunPageTheme g_pageTheme;           // 宿主主题板（仅本页存活期有效）
float  g_dpiScale = 1.0f;              // 页面 DPI 缩放（容器坐标 × 缩放）
HBRUSH g_pageBg = NULL;                // 主题背景画刷（root 绘制/CTLCOLOR 用）
HWND   g_pageRoot = NULL;              // 最近一次创建的页面 root

// 大小写不敏感子串匹配（ASCII 小写化；中文等 >=0x80 字节原样比较）。
bool WcsIStr(const wchar_t* hay, const wchar_t* needle)
{
    if (hay == NULL || needle == NULL || needle[0] == 0)
        return true;
    for (const wchar_t* p = hay; *p; ++p)
    {
        const wchar_t* h = p;
        const wchar_t* n = needle;
        while (*n && *h)
        {
            wchar_t hc = *h, nc = *n;
            if (hc >= L'A' && hc <= L'Z') hc = (wchar_t)(hc - L'A' + L'a');
            if (nc >= L'A' && nc <= L'Z') nc = (wchar_t)(nc - L'A' + L'a');
            if (hc != nc)
                break;
            ++h; ++n;
        }
        if (*n == 0)
            return true;
    }
    return false;
}

// 复选框点击 → 即时写 ini（演示「页面改动即生效、插件自持配置」）
static void OnGreetingToggled(HWND hRoot)
{
    HWND chk = ::GetDlgItem(hRoot, kCtlGreeting);
    if (chk == NULL || g_iniPath[0] == 0)
        return;
    const BOOL on = ::SendMessage(chk, BM_GETCHECK, 0, 0) == BST_CHECKED;
    ::WritePrivateProfileStringW(L"demo", L"ShowGreeting",
                                 on ? L"1" : L"0", g_iniPath);
    if (g_host && g_host->Log)
        g_host->Log(g_hostCtx,
                    on ? L"cmdsample: page ShowGreeting=1" :
                         L"cmdsample: page ShowGreeting=0");
}

static LRESULT CALLBACK PageWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
    {
        RECT rc;
        ::GetClientRect(h, &rc);
        HBRUSH br = g_pageBg ? g_pageBg
                             : ::GetSysColorBrush(COLOR_WINDOW);
        ::FillRect((HDC)wp, &rc, br);
        return 1;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORDLG:
        ::SetBkMode((HDC)wp, TRANSPARENT);
        ::SetTextColor((HDC)wp, g_pageTheme.textDim);
        return (LRESULT)(g_pageBg ? g_pageBg : ::GetSysColorBrush(COLOR_WINDOW));
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
        ::SetBkMode((HDC)wp, TRANSPARENT);
        ::SetTextColor((HDC)wp, g_pageTheme.text);
        return (LRESULT)(g_pageBg ? g_pageBg : ::GetSysColorBrush(COLOR_WINDOW));
    case WM_COMMAND:
        if (LOWORD(wp) == kCtlGreeting && HIWORD(wp) == BN_CLICKED)
        {
            OnGreetingToggled(h);
            return 0;
        }
        break;
    case WM_DESTROY:
        g_pageRoot = NULL;
        break;
    }
    return ::DefWindowProc(h, msg, wp, lp);
}

static void RegisterPageClass()
{
    static bool done = false;
    if (done)
        return;
    WNDCLASSEXW wc = { 0 };
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = PageWndProc;
    wc.hInstance     = (HINSTANCE)::GetModuleHandleW(NULL);
    wc.hCursor       = ::LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = kPageClass;
    wc.hbrBackground = NULL;   // 背景走 WM_ERASEBKGND（主题色）
    ::RegisterClassExW(&wc);
    done = true;
}

BOOL WINAPI Sample_Init(AlmrunPluginApiT*, AlmrunHostApi host, AlmrunHostCtx ctx)
{
    g_host = host;
    g_hostCtx = ctx;
    // 数据目录（plugins\cmdsample\）→ 自持 ini 路径
    if (g_host && g_host->GetPluginDataDir)
    {
        wchar_t dir[MAX_PATH] = { 0 };
        g_host->GetPluginDataDir(g_hostCtx, L"cmdsample", dir, MAX_PATH);
        _snwprintf_s(g_iniPath, MAX_PATH, _TRUNCATE, L"%scmdsample.ini", dir);
    }
    RegisterPageClass();
    if (g_host && g_host->Log)
        g_host->Log(g_hostCtx, L"cmdsample: initialized (v3, page/query/commands)");
    return TRUE;
}

void WINAPI Sample_Apply()
{
    // 命令集静态不变，无需重建；真实插件在这里重读 ini 并重建等价物
}

// [PCF_PAGE] 宿主「插件设置」容器 hwndPage 内创建本插件配置页（v3）。
// 页面 = 自绘 root 子窗口 + 控件；控件变更即时写 ini。root 随容器销毁，
// 宿主不再回调清理。返回 FALSE = 创建失败（宿主会提示）。
BOOL WINAPI Sample_CreateConfigPage(HWND hwndPage, const AlmrunPageTheme* theme)
{
    if (hwndPage == NULL)
        return FALSE;
    // 主题板（只读拷贝到本插件的全局，供 root 绘制期间使用；宿主总是填满）
    if (theme != NULL)
    {
        g_pageTheme = *theme;
    }
    else
    {
        g_pageTheme.bg      = RGB(0x20, 0x20, 0x20);
        g_pageTheme.bgPanel = RGB(0x2b, 0x2b, 0x2b);
        g_pageTheme.text    = RGB(0xf0, 0xf0, 0xf0);
        g_pageTheme.textDim = RGB(0xb0, 0xb0, 0xb0);
    }
    if (g_pageBg)
    {
        ::DeleteObject(g_pageBg);
        g_pageBg = NULL;
    }
    g_pageBg = ::CreateSolidBrush(g_pageTheme.bg);

    // DPI 缩放（Win7 兼容：GetDeviceCaps 兜底）
    {
        HDC dc = ::GetDC(hwndPage);
        int dpi = dc ? ::GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc) ::ReleaseDC(hwndPage, dc);
        if (dpi <= 0) dpi = 96;
        g_dpiScale = dpi / 96.0f;
    }
    auto S = [](int v) { return (int)(v * g_dpiScale + 0.5f); };

    // 容器尺寸 → root 铺满
    RECT rcHost;
    ::GetClientRect(hwndPage, &rcHost);
    HWND root = ::CreateWindowExW(0, kPageClass, L"",
                                  WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                                  0, 0, rcHost.right, rcHost.bottom,
                                  hwndPage, NULL,
                                  (HINSTANCE)::GetModuleHandleW(NULL), NULL);
    if (root == NULL)
        return FALSE;
    g_pageRoot = root;

    // 控件（坐标按容器 DPI 缩放）
    const int x0 = S(18), wFull = rcHost.right - x0 - S(18);
    HWND title = ::CreateWindowExW(0, L"STATIC",
        L"cmdsample 内嵌配置页（PCF_PAGE，v3 契约）", WS_CHILD | WS_VISIBLE | SS_LEFT,
        x0, S(18), wFull, S(24), root, NULL,
        (HINSTANCE)::GetModuleHandleW(NULL), NULL);
    HWND info = ::CreateWindowExW(0, L"STATIC",
        L"页面控件直接建在宿主提供的容器里，插件不需要自己的 rc / 对话框模板。\r\n"
        L"改动即时写入本插件 ini：plugins\\cmdsample\\cmdsample.ini。",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        x0, S(48), wFull, S(64), root, NULL,
        (HINSTANCE)::GetModuleHandleW(NULL), NULL);
    HWND chk = ::CreateWindowExW(0, L"BUTTON",
        L"演示选项：启动问候（切换即写 cmdsample.ini [demo] ShowGreeting）",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
        x0, S(140), wFull, S(26), root,
        (HMENU)(INT_PTR)kCtlGreeting,
        (HINSTANCE)::GetModuleHandleW(NULL), NULL);
    if (chk == NULL)
        return FALSE;

    // 初始勾选来自 ini
    const bool on = g_iniPath[0]
        ? ::GetPrivateProfileIntW(L"demo", L"ShowGreeting", 0, g_iniPath) != 0
        : false;
    ::SendMessage(chk, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);

    // 控件字体：与系统一致即可（宿主容器字体由本插件不接管）
    HFONT hf = (HFONT)::GetStockObject(DEFAULT_GUI_FONT);
    if (hf == NULL)
        hf = (HFONT)::GetStockObject(SYSTEM_FONT);
    ::SendMessage(title, WM_SETFONT, (WPARAM)hf, TRUE);
    ::SendMessage(info,  WM_SETFONT, (WPARAM)hf, TRUE);
    ::SendMessage(chk,   WM_SETFONT, (WPARAM)hf, TRUE);
    return TRUE;
}

DWORD WINAPI Sample_GetCommands(const AlmrunExtCmd** items)
{
    if (items != NULL)
        *items = s_cmds;
    return (DWORD)(sizeof(s_cmds) / sizeof(s_cmds[0]));
}

BOOL WINAPI Sample_Query(const wchar_t* text, const AlmrunExtCmd** items)
{
    if (items == NULL)
        return FALSE;
    *items = NULL;
    if (text == NULL || text[0] == 0)
        return FALSE;
    size_t n = 0;
    const size_t poolN = sizeof(s_queryPool) / sizeof(s_queryPool[0]);
    for (size_t i = 0; i < poolN; ++i)
    {
        const AlmrunExtCmdT& e = s_queryPool[i];
        if (WcsIStr(e.name, text) || WcsIStr(e.desc, text) || WcsIStr(e.id, text))
            s_qbuf[n++] = e;
    }
    s_qbuf[n].id = NULL;   // 哨兵：id==NULL（宿主读到即停）
    *items = s_qbuf;
    return TRUE;
}

BOOL WINAPI Sample_ExecuteCommand(const wchar_t* id)
{
    if (id == NULL)
        return FALSE;
    HWND hMain = (g_host && g_host->MainWnd) ? g_host->MainWnd(g_hostCtx) : NULL;
    if (wcscmp(id, L"demo-about") == 0 || wcscmp(id, L"q-about") == 0)
    {
        ::MessageBox(hMain,
                     _T("这条命令由外置插件 cmdsample 回调执行（ExecuteCommand）。\n\n")
                     _T("命令/查询插件（PCF_COMMANDS + PCF_QUERY）演示：\n")
                     _T("静态命令走宿主启动路由，回调命令分发回插件。"),
                     _T("cmdsample"), MB_OK | MB_ICONINFORMATION);
        return TRUE;
    }
    if (wcscmp(id, L"demo-log") == 0 || wcscmp(id, L"q-log") == 0)
    {
        if (g_host && g_host->Log)
            g_host->Log(g_hostCtx, L"cmdsample: demo-log executed");
        ::MessageBox(hMain, _T("已写入调试日志（DebugView / 调试输出可见）。"),
                     _T("cmdsample"), MB_OK | MB_ICONINFORMATION);
        return TRUE;
    }
    return FALSE;   // 未知 id：宿主提示插件未处理
}

void WINAPI Sample_Shutdown()
{
    if (g_pageBg)
    {
        ::DeleteObject(g_pageBg);
        g_pageBg = NULL;
    }
    g_pageRoot = NULL;
    if (g_host && g_host->Log)
        g_host->Log(g_hostCtx, L"cmdsample: shutdown");
    g_host = NULL;
    g_hostCtx = NULL;
}

AlmrunPluginApiT s_pluginApi =
{
    ALMRUN_PLUGIN_API_VER,               // apiVer = 3（版本强绑定：须 == ALMRUN_PLUGIN_API_VER）
    ALMRUN_PCF_COMMANDS | ALMRUN_PCF_QUERY | ALMRUN_PCF_PAGE,   // 弹窗式 CONFIG 已被内嵌页取代
    L"cmdsample",
    L"示例插件",
    &Sample_Init,
    &Sample_Apply,
    NULL,               // ShowConfig：不再声明弹窗式 PCF_CONFIG（改用 PCF_PAGE 内嵌页）
    NULL,               // RecordGesture：未声明 ALMRUN_PCF_GESTURE
    &Sample_GetCommands,
    &Sample_ExecuteCommand,
    &Sample_Shutdown,
    3,                  // pluginVer：插件自身版本
    &Sample_Query,      // Query（v2）
    &Sample_CreateConfigPage,   // CreateConfigPage（v3，PCF_PAGE 内嵌配置页）
};

}   // namespace

extern "C" __declspec(dllexport)
AlmrunPluginApi* __cdecl AlmrunGetPlugin()
{
    return &s_pluginApi;
}
