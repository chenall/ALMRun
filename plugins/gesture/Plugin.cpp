// Plugin.cpp - gesture 插件入口：导出表 + 内部消息窗口 + 生命周期
//
// 原宿主 MainFrame 的手势消息处理（Sample/Done/Cancel/Replay/超时）全部
// 迁入本插件的内部隐藏窗口；钩子识别出序列后通过宿主服务 ExecGesture
// 执行绑定命令（路由优先级 Lua > 命令绑定 > addCommand 仍在宿主）。
#include "stdafx.h"
#include "resource.h"

#include "GestureConfig.h"
#include "MouseGesture.h"
#include "GestureTrail.h"
#include "GestureCtrl.h"
// GestureCfgDlg.h 已删除（v4 改 PCF_PAGE 内嵌页：GesturesPage.cpp 实现）

// 前向声明：匿名 namespace 内的 InitPlugin 用 &Gesture_Init 做
// GetModuleHandleEx(FROM_ADDRESS) 取 DLL 自身 HMODULE，而定义在文件尾 ——
// 跨区引用必须先声明（C2065）
static BOOL WINAPI Gesture_Init(AlmrunPluginApiT*, AlmrunHostApi host, AlmrunHostCtx ctx);

// 插件内部私有消息 GRMSG_*（SAMPLE/DONE/CANCEL/REPLAY）定义在
// MouseGesture.h —— 钩子 Notify 与本窗口 MESSAGE_HANDLER 共用
#define GRK_TIMER_TIMEOUT  2   // 手势超时计时器

// 全局状态（GesturePage.cpp 通过 extern 访问）
//   g_cfg:      配置读写对象；GesturePage 即时写 ini；ApplyGesture 重装钩子
//   g_host/ctx: 宿主服务（ExecGesture/MainWnd/GetPluginDataDir 等）
//   g_hSelf:    插件 DLL 自身 HINSTANCE（GestureRulesDlg 等依赖资源实例的
//               子窗口创建用——ATL _Module.SetResourceInstance 必须钉回本 dll）
HMODULE          g_hSelf  = NULL;
AlmrunHostApi    g_host   = NULL;
AlmrunHostCtx    g_hostCtx = NULL;
GestureConfig    g_cfg;

namespace
{

// 本插件 DLL 自身的 HMODULE（随 InitPlugin / ShowConfig 反复取用）
HMODULE SelfModule()
{
    HMODULE hSelf = NULL;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                         GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&Gesture_Init), &hSelf);
    return hSelf;
}

CGestureHook  g_hook;
CGestureTrail g_trail;
HWND          g_hWnd = NULL;       // 内部消息窗口
bool          g_active = false;    // 手势进行中（超时计时用）
ULONG_PTR     g_gdiplusToken = 0;

// 轨迹配色：未配置时跟随宿主主题强调色（Theme 编入插件，读到同一主题）
void ApplyTrailStyle()
{
    COLORREF color = Theme::Get().accent;
    if (!g_cfg.trailColor.IsEmpty())
    {
        unsigned r = 0, g = 0, b = 0;
        if (_stscanf_s(g_cfg.trailColor, _T("%2x%2x%2x"), &r, &g, &b) >= 3)
            color = RGB((BYTE)r, (BYTE)g, (BYTE)b);
    }
    g_trail.SetStyle(color, g_cfg.trailWidth);
}

void EndGesture(bool miss)
{
    g_active = false;
    if (g_hWnd)
        ::KillTimer(g_hWnd, GRK_TIMER_TIMEOUT);
    if (g_cfg.showTrail)
        g_trail.End(!miss);   // miss 时轨迹变红并短暂停留
    else
        g_trail.Hide();
}

// 补发一次完整单击。button 由钩子随消息带来（0=右 1=中 2=左），
// 必须与触发键同一映射表（GestureButtonFlags），不能硬编码右键。
void ReplayMouseClick(int x, int y, int button)
{
    const int vsX = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vsY = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vsW = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vsH = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vsW <= 0 || vsH <= 0)
        return;
    LONG ax = (LONG)(((long long)(x - vsX) * 65535L) / vsW);
    LONG ay = (LONG)(((long long)(y - vsY) * 65535L) / vsH);

    DWORD downFlag = MOUSEEVENTF_RIGHTDOWN, upFlag = MOUSEEVENTF_RIGHTUP;
    GestureButtonFlags(button, downFlag, upFlag);

    INPUT in;
    memset(&in, 0, sizeof(in));
    in.type          = INPUT_MOUSE;
    in.mi.dx         = ax;
    in.mi.dy         = ay;
    in.mi.dwFlags    = MOUSEEVENTF_ABSOLUTE | downFlag;
    in.mi.dwExtraInfo = GESTURE_MAGIC_EXTRAINFO;   // 钩子据此放行，避免递归
    ::SendInput(1, &in, sizeof(INPUT));
    in.mi.dwFlags    = MOUSEEVENTF_ABSOLUTE | upFlag;
    ::SendInput(1, &in, sizeof(INPUT));
}

class CPluginWnd : public CWindowImpl<CPluginWnd>
{
public:
    DECLARE_WND_CLASS(_T("ALMRun_GesturePluginWnd"))

    BEGIN_MSG_MAP(CPluginWnd)
        MESSAGE_HANDLER(GRMSG_SAMPLE, OnSample)
        MESSAGE_HANDLER(GRMSG_DONE, OnDone)
        MESSAGE_HANDLER(GRMSG_CANCEL, OnCancel)
        MESSAGE_HANDLER(GRMSG_REPLAY, OnReplay)
        MSG_WM_TIMER(OnTimer)
    END_MSG_MAP()

    LRESULT OnSample(UINT, WPARAM, LPARAM, BOOL&)
    {
        if (!g_active)
        {
            g_active = true;
            if (g_cfg.showTrail)
                g_trail.Begin();
            if (g_cfg.timeoutMs > 0 && g_hWnd)
                ::SetTimer(g_hWnd, GRK_TIMER_TIMEOUT, (UINT)g_cfg.timeoutMs, NULL);
        }
        if (g_cfg.showTrail)
        {
            const CGestureRecognizer& rec = g_hook.Rec();
            const CString seq = rec.Seq();
            // 拖动中实时提示：宿主路由层按同优先级回答（Lua/命令名）
            wchar_t hint[128] = { 0 };
            CString sHint;
            if (g_host && g_host->HintGesture &&
                g_host->HintGesture(g_hostCtx, seq.GetString(), hint, 128))
            {
                sHint = hint;
            }
            g_trail.Update(rec.Points(), GestureToArrows(seq), sHint);
        }
        return 0;
    }

    LRESULT OnDone(UINT, WPARAM wParam, LPARAM, BOOL&)
    {
        const CString seq = GestureDecode(wParam);
        if (g_hWnd)
            ::KillTimer(g_hWnd, GRK_TIMER_TIMEOUT);
        g_active = false;

        if (seq.IsEmpty())
        {
            g_trail.Hide();
            return 0;
        }

        // 路由在宿主（Lua registerGesture > 命令绑定 > addCommand{gesture=}）。
        // 返回 FALSE = 无绑定：轨迹闪红提示。
        bool executed = g_host && g_host->ExecGesture &&
                        g_host->ExecGesture(g_hostCtx, seq.GetString()) != FALSE;
        EndGesture(!executed);
        return 0;
    }

    LRESULT OnCancel(UINT, WPARAM, LPARAM, BOOL&)
    {
        g_active = false;
        if (g_hWnd)
            ::KillTimer(g_hWnd, GRK_TIMER_TIMEOUT);
        g_trail.Hide();
        return 0;
    }

    LRESULT OnReplay(UINT, WPARAM wParam, LPARAM lParam, BOOL&)
    {
        int x = 0, y = 0;
        GestureUnpackPoint(wParam, x, y);
        ReplayMouseClick(x, y, (int)lParam);
        return 0;
    }

    void OnTimer(UINT_PTR nIDEvent)
    {
        if (nIDEvent == GRK_TIMER_TIMEOUT)
        {
            ::KillTimer(m_hWnd, GRK_TIMER_TIMEOUT);
            if (g_active)
            {
                g_hook.Cancel();   // 超时取消：钩子吞掉后续抬起
                EndGesture(false); // 不闪红（超时不是未匹配）
            }
            return;
        }
        SetMsgHandled(FALSE);
    }
};

CPluginWnd g_wnd;

void ApplyGestureImpl()
{
    if (!g_hWnd)
        return;

    if (!g_cfg.enabled)
    {
        g_hook.Uninstall();
        g_trail.Hide();
        return;
    }

    ApplyTrailStyle();

    CGestureHook::Params p;
    p.button       = g_cfg.button;
    p.modifier     = g_cfg.modifier;
    p.minDist      = Theme::S(g_cfg.minDist);   // 阈值随 DPI 缩放
    p.enableInMain = g_cfg.inMainWnd;
    p.ruleMode     = g_cfg.ruleMode;
    p.rules        = g_cfg.rules;
    p.hMainWnd     = (g_host && g_host->MainWnd) ? g_host->MainWnd(g_hostCtx) : NULL;
    // Notify 目标 = 插件内部窗口（SAMPLE/DONE/CANCEL/REPLAY 全在插件内闭环）
    if (!g_hook.Install(g_hWnd, p))
        DbgLog(_T("[GS] gesture hook install FAILED\n"));
}

BOOL InitPlugin()
{
    // 插件私有 CAppModule：必须以 gesture.dll 自身的 HMODULE 初始化 ——
    // 对话框 DoModal 按资源实例找 IDD 模板，指向宿主 exe 会找不到插件 rc 里的资源。
    HMODULE hSelf = SelfModule();
    _Module.Init(NULL, hSelf);
    // 关键：ATL/WTL 的 CDialogImpl::DoModal 取的是
    //   ::DialogBoxParam(_AtlBaseModule.GetResourceInstance(), MAKEINTRESOURCE(IDD), ...)
    // 而 _AtlBaseModule（每个模块一份 selectany 副本）在构造时被初始化成
    // GetModuleHandle(NULL) —— 即宿主 exe，CComModule::Init 不会改写它。
    // 不显式把资源实例钉到本 DLL，插件 rc 里的 IDD_GESTURE_RULES 查不到，
    // GestureRulesDlg::DoModal 静默返回 -1。
    _Module.SetResourceInstance(hSelf);
    g_hSelf = hSelf;   // 暴露给 GesturePage.cpp（子窗口创建时用）

    Gdiplus::GdiplusStartupInput gdiplusInput;
    if (Gdiplus::GdiplusStartup(&g_gdiplusToken, &gdiplusInput, NULL) != Gdiplus::Ok)
        g_gdiplusToken = 0;   // 已被宿主启动等情况：容错继续

    // 用左值 RECT 而不是 CRect 临时对象：临时对象无法绑定到 ATL::_U_RECT 的
    // RECT& 重载，在 /permissive- 下会报 C2664。
    RECT rcHidden = { 0, 0, 0, 0 };
    if (g_wnd.Create(NULL, rcHidden, NULL, WS_POPUP) == NULL)
        return FALSE;
    g_hWnd = g_wnd.m_hWnd;
    ::ShowWindow(g_hWnd, SW_HIDE);

    // ---- 配置：插件 ini + 宿主旧段自动迁移 ----
    wchar_t dir[MAX_PATH] = { 0 };
    if (g_host && g_host->GetPluginDataDir)
        g_host->GetPluginDataDir(g_hostCtx, L"gesture", dir, MAX_PATH);
    CString pluginIni(dir);
    pluginIni += _T("gesture.ini");

    // 宿主 ini 路径：exe\config\ALMRun.ini（与宿主同源）
    TCHAR exePath[MAX_PATH] = { 0 };
    ::GetModuleFileName(NULL, exePath, MAX_PATH);
    LPTSTR slash = _tcsrchr(exePath, _T('\\'));
    if (slash)
        *slash = 0;
    CString hostIni(exePath);
    hostIni += _T("\\config\\ALMRun.ini");

    GestureConfig::MigrateFromHostIni(hostIni, pluginIni);
    g_cfg.Load(pluginIni);
    ApplyGestureImpl();
    return TRUE;
}

void ShutdownPlugin()
{
    g_hook.Uninstall();
    g_trail.DestroyTrail();
    if (g_hWnd && ::IsWindow(g_hWnd))
        ::DestroyWindow(g_hWnd);
    g_hWnd = NULL;
    if (g_gdiplusToken)
    {
        Gdiplus::GdiplusShutdown(g_gdiplusToken);
        g_gdiplusToken = 0;
    }
    _Module.Term();
}

}   // namespace

// PCF_PAGE 内嵌页（GesturePage.cpp）是独立 TU，而上面的实现在匿名
// namespace 内（内部链接，跨文件不可见）→ 提供全局转发入口：重装钩子
// + 应用配置。Gesture_Apply（下方导出表）与 GesturePage 均走此入口。
void ApplyGesture()
{
    ApplyGestureImpl();
}

// ------------------------------------------------------------------
// 插件导出表
// ------------------------------------------------------------------
// Gesture_Init 前向声明已在文件头（匿名 namespace 内 InitPlugin 引用）

static BOOL WINAPI Gesture_Init(AlmrunPluginApiT*, AlmrunHostApi host, AlmrunHostCtx ctx)
{
    g_host = host;
    g_hostCtx = ctx;
    return InitPlugin();
}

static void WINAPI Gesture_Apply()
{
    // 配置/命令映射变化：重读 ini、重装钩子（幂等）
    wchar_t dir[MAX_PATH] = { 0 };
    if (g_host && g_host->GetPluginDataDir)
        g_host->GetPluginDataDir(g_hostCtx, L"gesture", dir, MAX_PATH);
    CString pluginIni(dir);
    pluginIni += _T("gesture.ini");
    g_cfg.Load(pluginIni);
    ApplyGesture();
}

// PCF_PAGE 内嵌配置页入口（在 GesturePage.cpp 中实现）。
// 取代 v3 的 Gesture_ShowConfig 弹窗式 CONFIG：宿主「插件设置」对话框的
// 右侧容器承载本入口创建的控件，按主题色绘制，即时落 ini。
extern "C" BOOL WINAPI Gesture_CreateConfigPage(HWND hwndPage, const AlmrunPageTheme* theme);

static BOOL WINAPI Gesture_RecordGesture(HWND parent, wchar_t* buf, DWORD cchBuf)
{
    if (buf == NULL || cchBuf == 0)
        return FALSE;
    buf[0] = 0;
    GestureUI::CRecordOverlay overlay;
    if (!overlay.CreateOverlay(parent, Theme::S(g_cfg.minDist)))
        return FALSE;
    overlay.RunModal();
    const CString& seq = overlay.Result();
    if (seq.IsEmpty())
        return FALSE;
    _tcsncpy_s(buf, cchBuf, seq, _TRUNCATE);
    return TRUE;
}

static void WINAPI Gesture_Shutdown()
{
    ShutdownPlugin();
}

static AlmrunPluginApiT s_pluginApi =
{
    ALMRUN_PLUGIN_API_VER,               // apiVer = 3（版本强绑定；须 == ALMRUN_PLUGIN_API_VER）
    ALMRUN_PCF_PAGE | ALMRUN_PCF_GESTURE,    // 能力位：内嵌配置页 + 手势（v4 移除弹窗式 CONFIG）
    L"gesture",
    L"鼠标手势",
    &Gesture_Init,
    &Gesture_Apply,
    NULL,               // ShowConfig：v4 移除（用 CreateConfigPage 替代，宿主按 PAGE 入口调用）
    &Gesture_RecordGesture,
    NULL,               // GetCommands：未声明 ALMRUN_PCF_COMMANDS
    NULL,               // ExecuteCommand：未声明 ALMRUN_PCF_COMMANDS
    &Gesture_Shutdown,
    4,                  // pluginVer：v4（PCF_PAGE 内嵌页迁移）
    NULL,               // Query：未声明 ALMRUN_PCF_QUERY
    &Gesture_CreateConfigPage,
};

extern "C" __declspec(dllexport)
AlmrunPluginApi* __cdecl AlmrunGetPlugin()
{
    return &s_pluginApi;
}
