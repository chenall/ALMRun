// GesturePage.cpp - gesture 插件 PCF_PAGE 内嵌配置页（v4）
//
// 把原 CGestureCfgDlg（弹窗式 PCF_CONFIG）的控件布局搬到宿主容器 hwndPage 内：
//   - 由宿主「插件设置」对话框右侧 ALMRun_PluginPagePane 承载
//   - 控件值变化即时落 g_cfg + Save(ini) + ApplyGesture()（替代原 OK 写回）
//   - 例外程序按钮仍弹 CGestureRulesDlg 嵌套弹窗（DoModal(hwndPage)）
//   - 主题色来自 AlmrunPageTheme（bg/bgPanel/text/textDim）
//
// 与 Plugin.cpp 共享：g_cfg / g_host / g_hostCtx / g_hSelf（全局 extern）
//   Plugin.cpp 在 InitPlugin 把 _Module.SetResourceInstance(g_hSelf) 钉回本 dll，
//   GestureRulesDlg 才能找到 IDD_GESTURE_RULES。
#include "stdafx.h"
#include "resource.h"
#include "GestureConfig.h"
#include "MouseGesture.h"
#include "GestureRulesDlg.h"

extern "C"
{
#include "../../plugin_api/AlmrunPluginApi.h"
}

// 与 Plugin.cpp 共享（见 Plugin.cpp 顶部全局声明）
extern HMODULE          g_hSelf;
extern AlmrunHostApi    g_host;
extern AlmrunHostCtx    g_hostCtx;
extern GestureConfig    g_cfg;
extern void             ApplyGesture();

namespace
{

const TCHAR* kPageClass = _T("ALMRun.GesturePage.Root");

// 控件 ID（插件页面内 ID 段 200..299 避开宿主对话框段）
enum
{
    IDC_GP_CHK_ENABLE   = 201,
    IDC_GP_LBL_TRIG     = 202,
    IDC_GP_CMB_BTN      = 203,
    IDC_GP_LBL_MOD      = 204,
    IDC_GP_CMB_MOD      = 205,
    IDC_GP_LBL_DIST     = 206,
    IDC_GP_EDT_DIST     = 207,
    IDC_GP_LBL_TO       = 208,
    IDC_GP_EDT_TIMEOUT  = 209,
    IDC_GP_CHK_TRAIL    = 210,
    IDC_GP_SWATCH       = 211,
    IDC_GP_BTN_COLOR    = 212,
    IDC_GP_CMB_WIDTH    = 213,
    IDC_GP_CMB_MATCH    = 214,
    IDC_GP_CHK_MAINWND  = 215,
    IDC_GP_BTN_RULES    = 216,
};

const TCHAR* kBtnNames[]   = { _T("右键"), _T("中键"), _T("左键") };
const TCHAR* kModNames[]   =
{
    _T("无"), _T("Ctrl"), _T("Alt"), _T("Shift"), _T("Win"),
    _T("左键"), _T("中键"), _T("侧键X1"), _T("侧键X2")
};
const TCHAR* kMatchNames[] = { _T("精确匹配"), _T("宽松匹配（支持前缀）") };

// 页面状态（attach 后挂到 root window）
struct PageState
{
    HWND          root        = NULL;
    AlmrunPageTheme theme;    // 宿主主题板（按值拷贝，页面存活期内有效）
    bool          themeReady  = false;   // 已成功拷贝主题（CreateConfigPage 收到非 NULL 指针）
    HBRUSH        brBg        = NULL;    // root 背景画刷（theme.bg）
    HBRUSH        brInput     = NULL;    // 输入框/下拉列表背景画刷（theme.bgPanel）
    HBRUSH        brPanel     = NULL;    // 色块画刷（当前 trail color）
    COLORREF      color       = 0;
    bool          colorTouched = false;
    bool          ready       = false;   // 所有控件已创建并初始化值
};
PageState g_st;

// 即时落 ini（与 Plugin.cpp::Gesture_ShowConfig IDOK 路径等价）
void SaveAndApply()
{
    wchar_t dir[MAX_PATH] = { 0 };
    if (g_host && g_host->GetPluginDataDir)
        g_host->GetPluginDataDir(g_hostCtx, L"gesture", dir, MAX_PATH);
    CString pluginIni(dir);
    pluginIni += _T("gesture.ini");
    g_cfg.Save(pluginIni);
    ApplyGesture();
}

// 从 g_cfg.trailColor 同步 g_st.color；空 = 跟随宿主主题强调色（来自 AlmrunPageTheme
// 的 text 用于强调——本插件 Theme::Get() 也提供 .accent，但与宿主 color 不通用，
// 因此这里直接用 theme->text 作为后备；这是 gesture 内嵌页特性：宿主给主题，插件
// 不应再读插件本地 Theme）
COLORREF CurrentColorFromCfg()
{
    if (!g_cfg.trailColor.IsEmpty())
    {
        unsigned r = 0, g = 0, b = 0;
        if (_stscanf_s(g_cfg.trailColor, _T("%2x%2x%2x"), &r, &g, &b) >= 3)
            return RGB((byte)r, (byte)g, (byte)b);
    }
    return g_st.themeReady ? g_st.theme.text : RGB(0x3F, 0xA9, 0xFF);
}

// 由 Theme::S 等价的"按 DPI 缩放像素值"工具——PLUGIN 进程内 DPI 取决于 hwndPage
// 所在显示器。直接用 Theme::S(g_cfg.minDist) 在 ApplyGesture 跑，与原 GestureCfgDlg
// 一致；这里控件坐标用本地 D DPI 计算（gesture 内嵌页与 cmdsample 一致方案）。
static int S(int v)
{
    HDC dc = ::GetDC(NULL);
    int dpi = dc ? ::GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ::ReleaseDC(NULL, dc);
    return (int)((double)v * dpi / 96.0 + 0.5);
}

HWND MakeCtrl(LPCTSTR cls, LPCTSTR text, DWORD style, DWORD exStyle,
              int x, int y, int w, int h, UINT id)
{
    return ::CreateWindowEx(exStyle, cls, text,
                             WS_CHILD | WS_VISIBLE | style,
                             S(x), S(y), S(w), S(h),
                             g_st.root, reinterpret_cast<HMENU>((UINT_PTR)id),
                             g_hSelf, NULL);
}

// MakeLabelW：显式宽度版（110 固定宽放不下长中文说明）
HWND MakeLabelW(int x, int y, int w, LPCTSTR text)
{
    return ::CreateWindowEx(0, _T("STATIC"), text,
                             WS_CHILD | WS_VISIBLE | SS_LEFT,
                             S(x), S(y + 2), S(w), S(18),
                             g_st.root, NULL, g_hSelf, NULL);
}

void FillCombo(UINT id, const TCHAR** names, int count, int sel)
{
    HWND h = ::GetDlgItem(g_st.root, id);
    if (!h) return;
    CComboBox cb(h);
    for (int i = 0; i < count; ++i) cb.AddString(names[i]);
    if (sel < 0) sel = 0;
    if (sel > count - 1) sel = count - 1;
    cb.SetCurSel(sel);
}

int ComboSel(UINT id, int def)
{
    int sel = (int)::SendDlgItemMessage(g_st.root, id, CB_GETCURSEL, 0, 0);
    return sel < 0 ? def : sel;
}

int GetEditInt(UINT id, int def)
{
    TCHAR buf[32] = { 0 };
    ::GetDlgItemText(g_st.root, id, buf, 32);
    if (buf[0] == 0) return def;
    return _ttoi(buf);
}

// 子控件命令处理：每个控件变化 → 同步到 g_cfg → SaveAndApply
LRESULT HandleCommand(WORD id, WORD code)
{
    switch (id)
    {
    case IDC_GP_CHK_ENABLE:
        if (code == BN_CLICKED)
        {
            g_cfg.enabled = (::SendDlgItemMessage(g_st.root, id, BM_GETCHECK, 0, 0) == BST_CHECKED);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_CMB_BTN:
        if (code == CBN_SELCHANGE)
        {
            g_cfg.button = ComboSel(id, 0);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_CMB_MOD:
        if (code == CBN_SELCHANGE)
        {
            g_cfg.modifier = ComboSel(id, 0);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_EDT_DIST:
        if (code == EN_CHANGE)
        {
            int v = GetEditInt(id, g_cfg.minDist);
            g_cfg.minDist = v < 4 ? 4 : (v > 200 ? 200 : v);
            // EN_CHANGE 频度太高不每次 Save；写一次到成员，关闭时落
            // 但宿主容器切换 plugin 项会触发 ShowPage→旧页销毁（再调用
            // CreateConfigPage），所以"切换前最后一次"写就够了；这里即写
            // 也会被 SaveAndApply 接受——先节流：仅在失焦（EN_KILLFOCUS）
            // 时写。当前 EN_CHANGE 立即更新 cfg，不调 Save：
            return 0;
        }
        if (code == EN_KILLFOCUS)
        {
            g_cfg.minDist = GetEditInt(id, g_cfg.minDist);
            g_cfg.minDist = g_cfg.minDist < 4 ? 4 : (g_cfg.minDist > 200 ? 200 : g_cfg.minDist);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_EDT_TIMEOUT:
        if (code == EN_CHANGE)
        {
            g_cfg.timeoutMs = GetEditInt(id, g_cfg.timeoutMs);
            return 0;
        }
        if (code == EN_KILLFOCUS)
        {
            int v = GetEditInt(id, g_cfg.timeoutMs);
            g_cfg.timeoutMs = v < 0 ? 0 : (v > 600000 ? 600000 : v);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_CHK_TRAIL:
        if (code == BN_CLICKED)
        {
            g_cfg.showTrail = (::SendDlgItemMessage(g_st.root, id, BM_GETCHECK, 0, 0) == BST_CHECKED);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_BTN_COLOR:
        if (code == BN_CLICKED)
        {
            static COLORREF custom[16] = { 0 };
            CHOOSECOLOR cc = { sizeof(cc) };
            cc.hwndOwner = g_st.root;
            cc.rgbResult = g_st.color;
            cc.lpCustColors = custom;
            cc.Flags = CC_FULLOPEN | CC_RGBINIT;
            if (!::ChooseColor(&cc)) return 0;
            g_st.color = cc.rgbResult;
            g_st.colorTouched = true;
            if (g_st.brPanel) ::DeleteObject(g_st.brPanel);
            g_st.brPanel = ::CreateSolidBrush(g_st.color);
            g_cfg.trailColor.Format(_T("%02X%02X%02X"),
                                   GetRValue(g_st.color), GetGValue(g_st.color), GetBValue(g_st.color));
            ::InvalidateRect(::GetDlgItem(g_st.root, IDC_GP_SWATCH), NULL, TRUE);
            SaveAndApply();
            return 0;
        }
        break;
    case IDC_GP_CMB_WIDTH:
        if (code == CBN_SELCHANGE)
        {
            g_cfg.trailWidth = ComboSel(id, 0) + 1;
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_CMB_MATCH:
        if (code == CBN_SELCHANGE)
        {
            g_cfg.matchMode = ComboSel(id, 0);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_CHK_MAINWND:
        if (code == BN_CLICKED)
        {
            g_cfg.inMainWnd = (::SendDlgItemMessage(g_st.root, id, BM_GETCHECK, 0, 0) == BST_CHECKED);
            SaveAndApply(); return 0;
        }
        break;
    case IDC_GP_BTN_RULES:
        if (code == BN_CLICKED)
        {
            // 先把当前 combo 写回（防「例外」基于过期值）
            g_cfg.button   = ComboSel(IDC_GP_CMB_BTN, 0);
            g_cfg.modifier = ComboSel(IDC_GP_CMB_MOD, 0);
            // 嵌套弹窗：DoModal 阻塞到 OK/Cancel；OK 时 GestureRulesDlg
            // 直接通过 ref 写回 g_cfg.rules + ruleMode
            if (g_hSelf)
                _Module.SetResourceInstance(g_hSelf);
            CGestureRulesDlg dlg(g_cfg);
            dlg.DoModal(g_st.root);
            SaveAndApply();
            return 0;
        }
        break;
    }
    return 0;
}

// 销毁当前 page（root + 子控件 + 画刷）。宿主切页时只 DestroyWindow 容器，
// 不会回调本函数；画刷已由 root 的 WM_NCDESTROY 即时清理。本函数主要供
// CreateConfigPage 重建前 defensively 清一次残留（正常情况下均幂等空操作）。
void DestroyPage()
{
    if (!g_st.ready) return;
    if (g_st.brBg)    { ::DeleteObject(g_st.brBg);    g_st.brBg    = NULL; }
    if (g_st.brInput) { ::DeleteObject(g_st.brInput); g_st.brInput = NULL; }
    if (g_st.brPanel) { ::DeleteObject(g_st.brPanel); g_st.brPanel = NULL; }
    if (g_st.root && ::IsWindow(g_st.root))
        ::DestroyWindow(g_st.root);
    g_st = PageState();   // 重置
}

// Root 窗口过程：处理子控件命令（WM_COMMAND）+ 背景绘制（WM_ERASEBKGND/WM_PAINT）
LRESULT CALLBACK PageWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_COMMAND:
        if (lParam != LLONG_MAX)   // 来自菜单或加速键时为 0，来自控件为控件 hwnd
            return HandleCommand(LOWORD(wParam), HIWORD(wParam));
        return 0;

    case WM_CTLCOLORSTATIC:
    {
        HDC dc = (HDC)wParam;
        HWND child = (HWND)lParam;
        if (::GetDlgCtrlID(child) == IDC_GP_SWATCH && g_st.brPanel)
        {
            ::SetBkMode(dc, TRANSPARENT);
            return (LRESULT)g_st.brPanel;
        }
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, g_st.themeReady ? g_st.theme.text : RGB(0xE8, 0xEA, 0xED));
        if (g_st.brBg)
            return (LRESULT)g_st.brBg;
        return (LRESULT)::GetStockObject(NULL_BRUSH);
    }

    case WM_CTLCOLORBTN:
    {
        HDC dc = (HDC)wParam;
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, g_st.themeReady ? g_st.theme.text : RGB(0xE8, 0xEA, 0xED));
        if (g_st.brBg)
            return (LRESULT)g_st.brBg;
        return (LRESULT)::GetStockObject(NULL_BRUSH);
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    {
        HDC dc = (HDC)wParam;
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, g_st.themeReady ? g_st.theme.text : RGB(0xE8, 0xEA, 0xED));
        if (g_st.brInput)
        {
            ::SetBkColor(dc, g_st.themeReady ? g_st.theme.bgPanel : RGB(0x26, 0x2A, 0x31));
            return (LRESULT)g_st.brInput;
        }
        return (LRESULT)::GetStockObject(NULL_BRUSH);
    }

    case WM_ERASEBKGND:
    {
        if (!g_st.brBg) return 0;
        HDC dc = (HDC)wParam;
        RECT rc;
        ::GetClientRect(hwnd, &rc);
        ::FillRect(dc, &rc, g_st.brBg);
        return 1;
    }

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = ::BeginPaint(hwnd, &ps);
        ::EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_SIZE:
    {
        // root 是子窗口，宿主 resize 时跟随
        return 0;
    }

    case WM_NCDESTROY:
        // 宿主 ShowPage 切走时直接 DestroyWindow(m_pane)，root 作为子窗口随之
        // 销毁，但不回调 DestroyPage。在这里立即释放画刷，避免 GDI 对象延迟到
        // 下次 CreateConfigPage 才清理。只清画刷与 root 句柄，不重置整个 g_st
        //（显式 DestroyPage 路径仍会走自身清理，两路幂等）。
        if (g_st.brBg)    { ::DeleteObject(g_st.brBg);    g_st.brBg    = NULL; }
        if (g_st.brInput) { ::DeleteObject(g_st.brInput); g_st.brInput = NULL; }
        if (g_st.brPanel) { ::DeleteObject(g_st.brPanel); g_st.brPanel = NULL; }
        if (g_st.root == hwnd)
            g_st.root = NULL;
        return 0;
    }
    return ::DefWindowProc(hwnd, msg, wParam, lParam);
}

BOOL RegisterPageClass()
{
    WNDCLASS wc = { 0 };
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = PageWndProc;
    wc.hInstance     = g_hSelf;
    wc.hCursor       = ::LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = kPageClass;
    if (::RegisterClass(&wc)) return TRUE;
    // 已注册（再次打开页面）：ERROR_CLASS_ALREADY_EXISTS 视为成功
    return ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

// 构造页面 root + 所有子控件，初始化自 g_cfg
void BuildPage()
{
    // g_st.root / g_st.theme 已在 CreateConfigPage 设置完毕
    // 主题背景画刷（页整体背景 = 宿主主题 bg）
    COLORREF bg = g_st.themeReady ? g_st.theme.bg : RGB(0x20, 0x22, 0x26);
    if (g_st.brBg == NULL)
        g_st.brBg = ::CreateSolidBrush(bg);

    COLORREF inputBg = g_st.themeReady ? g_st.theme.bgPanel : RGB(0x26, 0x2A, 0x31);
    if (g_st.brInput == NULL)
        g_st.brInput = ::CreateSolidBrush(inputBg);

    // ===== 布局按宿主 pane 客户区 370 逻辑宽排布（原 540 宽 → 右溢出被裁）=====
    // 行1：总开关
    MakeCtrl(_T("BUTTON"), _T("启用鼠标手势"), BS_AUTOCHECKBOX, 0,
             16, 12, 150, 20, IDC_GP_CHK_ENABLE);
    ::SendDlgItemMessage(g_st.root, IDC_GP_CHK_ENABLE, BM_SETCHECK,
                         g_cfg.enabled ? BST_CHECKED : BST_UNCHECKED, 0);

    // 行2：触发键 + 辅助键（两对 label+combo，右界 340 < 370）
    MakeLabelW(16, 52, 48, _T("触发键"));
    MakeCtrl(_T("COMBOBOX"), _T(""), CBS_DROPDOWNLIST | WS_VSCROLL, 0,
             64, 50, 84, 160, IDC_GP_CMB_BTN);
    FillCombo(IDC_GP_CMB_BTN, kBtnNames, 3, g_cfg.button);
    MakeLabelW(182, 52, 48, _T("辅助键"));
    MakeCtrl(_T("COMBOBOX"), _T(""), CBS_DROPDOWNLIST | WS_VSCROLL, 0,
             230, 50, 110, 160, IDC_GP_CMB_MOD);
    FillCombo(IDC_GP_CMB_MOD, kModNames, GMOD_XBTN2 + 1, g_cfg.modifier);

    // 行3：识别参数（阈值 / 超时）
    MakeLabelW(16, 94, 92, _T("识别阈值(px)"));
    MakeCtrl(_T("EDIT"), _T(""), ES_NUMBER, WS_EX_CLIENTEDGE,
             112, 92, 52, 22, IDC_GP_EDT_DIST);
    { CString s; s.Format(_T("%d"), g_cfg.minDist);
      ::SetDlgItemText(g_st.root, IDC_GP_EDT_DIST, s); }
    MakeLabelW(196, 94, 64, _T("超时(ms)"));
    MakeCtrl(_T("EDIT"), _T(""), ES_NUMBER, WS_EX_CLIENTEDGE,
             260, 92, 60, 22, IDC_GP_EDT_TIMEOUT);
    { CString s; s.Format(_T("%d"), g_cfg.timeoutMs);
      ::SetDlgItemText(g_st.root, IDC_GP_EDT_TIMEOUT, s); }

    // 行4：轨迹外观（开关 / 色块 / 颜色 / 线宽）
    MakeCtrl(_T("BUTTON"), _T("显示轨迹"), BS_AUTOCHECKBOX, 0,
             16, 132, 90, 20, IDC_GP_CHK_TRAIL);
    ::SendDlgItemMessage(g_st.root, IDC_GP_CHK_TRAIL, BM_SETCHECK,
                         g_cfg.showTrail ? BST_CHECKED : BST_UNCHECKED, 0);
    // 色块
    ::CreateWindowEx(WS_EX_CLIENTEDGE, _T("STATIC"), _T(""),
                     WS_CHILD | WS_VISIBLE,
                     S(112), S(130), S(36), S(20),
                     g_st.root, reinterpret_cast<HMENU>((UINT_PTR)IDC_GP_SWATCH),
                     g_hSelf, NULL);
    MakeCtrl(_T("BUTTON"), _T("颜色..."), BS_PUSHBUTTON, 0,
             152, 130, 58, 22, IDC_GP_BTN_COLOR);
    MakeLabelW(224, 132, 36, _T("线宽"));
    MakeCtrl(_T("COMBOBOX"), _T(""), CBS_DROPDOWNLIST | WS_VSCROLL, 0,
             260, 130, 76, 160, IDC_GP_CMB_WIDTH);
    {
        CComboBox cb(::GetDlgItem(g_st.root, IDC_GP_CMB_WIDTH));
        for (int i = 1; i <= 8; ++i)
        {
            CString s; s.Format(_T("%d px"), i);
            cb.AddString(s);
        }
        int wSel = g_cfg.trailWidth;
        if (wSel < 1) wSel = 1;
        if (wSel > 8) wSel = 8;
        cb.SetCurSel(wSel - 1);
    }

    // 行5：例外匹配模式（精确 / 宽松前缀）
    MakeLabelW(16, 174, 64, _T("例外匹配"));
    MakeCtrl(_T("COMBOBOX"), _T(""), CBS_DROPDOWNLIST | WS_VSCROLL, 0,
             80, 172, 258, 160, IDC_GP_CMB_MATCH);
    FillCombo(IDC_GP_CMB_MATCH, kMatchNames, 2, g_cfg.matchMode);

    // 行6：主窗口内启用手势
    MakeCtrl(_T("BUTTON"), _T("主窗口内也启用手势"), BS_AUTOCHECKBOX, 0,
             16, 214, 180, 20, IDC_GP_CHK_MAINWND);
    ::SendDlgItemMessage(g_st.root, IDC_GP_CHK_MAINWND, BM_SETCHECK,
                         g_cfg.inMainWnd ? BST_CHECKED : BST_UNCHECKED, 0);

    // 行7：例外程序按钮 + 右侧短说明
    MakeCtrl(_T("BUTTON"), _T("例外程序..."), BS_PUSHBUTTON, 0,
             16, 246, 94, 24, IDC_GP_BTN_RULES);
    MakeLabelW(122, 248, 240, _T("对自带手势/右键特殊语义程序让位"));

    // 色块初始
    g_st.color = CurrentColorFromCfg();
    g_st.colorTouched = !g_cfg.trailColor.IsEmpty();
    g_st.brPanel = ::CreateSolidBrush(g_st.color);

    g_st.ready = true;
}

}   // namespace

// PCF_PAGE 入口（Plugin.cpp 导出表引用）
extern "C" BOOL WINAPI Gesture_CreateConfigPage(HWND hwndPage, const AlmrunPageTheme* theme)
{
    if (hwndPage == NULL) return FALSE;

    // 若宿主页内还残留旧 page（极少见；正常 ShowPage 会先 DestroyPage）
    DestroyPage();

    // 注册 root 窗口类（首次需要；再次打开时类已存在会返回 ERROR_CLASS_ALREADY_EXISTS）
    if (!RegisterPageClass())
        return FALSE;

    // 方案：root 作为 hwndPage 的子窗口（自注册类 ALMRun.GesturePage.Root +
    // PageWndProc），避免 subclass 宿主 m_pane 的窗口过程（CWindowImpl 已注册
    // 自己的 WndProc，重设会与 SubclassWindow 冲突）。
    HWND root = ::CreateWindowEx(0, kPageClass, NULL,
                                 WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                                 0, 0, 100, 100,
                                 hwndPage, NULL, g_hSelf, NULL);
    if (root == NULL) return FALSE;

    // root 占满 hwndPage 客户区
    RECT rc;
    ::GetClientRect(hwndPage, &rc);
    ::SetWindowPos(root, NULL, 0, 0, rc.right, rc.bottom, SWP_NOZORDER);

    // 重置全局状态并指向新 root
    if (g_st.brBg)    ::DeleteObject(g_st.brBg);
    if (g_st.brInput) ::DeleteObject(g_st.brInput);
    if (g_st.brPanel) ::DeleteObject(g_st.brPanel);
    g_st = PageState();
    g_st.root = root;
    // 按值拷贝宿主主题板：宿主传的是栈上临时 AlmrunPageTheme，CreateConfigPage
    // 返回后该栈帧即销毁；若只存指针，异步 WM_CTLCOLOR 绘制时会解引用悬垂指针
    // 读出垃圾色（常为 0=黑），表现为「进设置界面是旧/未主题样式，切插件再切回
    // 才正常」。参考 cmdsample 的正确范式：g_pageTheme = *theme。
    if (theme)
    {
        g_st.theme = *theme;
        g_st.themeReady = true;
    }
    else
    {
        g_st.themeReady = false;
    }

    // 在 root 内建控件（g_st.root / g_st.theme 已在外层设置）
    g_st.ready = false;     // BuildPage 完成前 HandleCommand 不应被调用
    BuildPage();
    g_st.ready = true;
    return TRUE;
}