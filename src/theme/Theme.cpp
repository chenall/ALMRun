// Theme.cpp - 主题引擎实现
#include "stdafx.h"
#include "Theme.h"

namespace
{
    // 读取 HKCU 的 AppsUseLightTheme（0=深色 1=浅色；不存在则用深色）
    bool ReadAppsUseLightTheme()
    {
        DWORD value = 0;
        DWORD size = sizeof(value);
        LONG hr = ::RegGetValueW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &value, &size);
        return (hr == ERROR_SUCCESS) ? (value != 0) : false;
    }
}

void CTheme::LoadLight()
{
    dark = false;
    bg         = 0xF4F6F9;
    bgPanel    = 0xFFFFFF;
    bgHover    = 0xE8EEF5;
    bgSelected = 0xD7E8F8;
    border     = 0xD0D7E0;
    borderList = 0xD0D7E0;
    topGlow    = 0xFFFFFF;

    text        = 0x1C2430;
    textDim     = 0x5A6675;
    textFaint   = 0x8A94A3;
    descText    = 0x8A94A3;
    textSelected= 0x1C2430;
    accentText  = 0x0F6DC4;

    accent      = 0x1A7FDD;
    accentShadow= 0xD0E6F8;
    accentGlow  = 0xB8DAF7;

    groupLabel  = 0x8A94A3;
    groupSep    = 0xE0E6EE;

    keyBadgeBg  = 0xEDF1F6;
    keyBadgeText= 0x66707F;

    everythingText = 0x2E8B57;   // 浅色背景下的高亮绿（海绿）
}

void CTheme::LoadDark()
{
    dark = true;
    bg         = 0x1E2126;
    bgPanel    = 0x262A31;
    bgHover    = 0x262B33;
    bgSelected = 0x2B4666;
    border     = 0x3A404A;
    borderList = 0x3A404A;
    topGlow    = 0x2A3038;

    text        = 0xE8EAED;
    textDim     = 0x9AA3AF;
    textFaint   = 0x6B7480;
    descText    = 0x6B7480;
    textSelected= 0xE8EAED;
    accentText  = 0x7CC0FF;

    accent      = 0x3FA9FF;
    accentShadow= 0x2B4A66;

    groupLabel  = 0x6B7480;
    groupSep    = 0x2A2F38;

    keyBadgeBg  = 0x2C313A;
    keyBadgeText= 0x8A94A3;

    everythingText = 0x7FD88A;   // 深色背景下的高亮绿

    accentGlow  = 0x20507A;   // 深色选中发光
}

void CTheme::Load(bool isDark)
{
    ClearSkinAssets();   // 切换内置主题前释放皮肤背景图并复位皮肤字体
    isDark ? LoadDark() : LoadLight();
}

// 释放皮肤资源（背景平铺图）并复位皮肤字体
void CTheme::ClearSkinAssets()
{
    if (skinTileInput)
    {
        delete skinTileInput;
        skinTileInput = nullptr;
    }
    if (skinTileList)
    {
        delete skinTileList;
        skinTileList = nullptr;
    }
    if (skinIcon)
    {
        ::DestroyIcon(skinIcon);
        skinIcon = NULL;
    }
    skinFontName.Empty();
    skinListFontName.Empty();
    skinFontSize = 0;
    skinListFontSize = 0;
    skinFontBold = false;
    skinTileInputPos = 0;
    skinTileListPos  = 0;
    borderSizeWindow = 0;
    borderTweaks     = true;
    skinMinWidth     = 0;
    skinListItems    = 0;
    // 复位皮肤可能覆盖的行高（listrowheight → itemHeight）
    itemHeight = (int)(48 * dpiScale + 0.5f);
}

namespace
{
    // 应用缩放系数到主题尺寸（96 DPI 基准；不缩小低于 100%）
    void ApplyScale(CTheme& t, float scale)
    {
        if (scale < 1.0f)
            scale = 1.0f;
        t.dpiScale = scale;
        t.cornerRadius = (int)(20 * scale + 0.5f);
        t.itemHeight   = (int)(48 * scale + 0.5f);
        t.searchRadius = (int)(12 * scale + 0.5f);
    }

    // 系统 DPI（GetDeviceCaps；System DPI Aware / Win7 回退用）
    int SystemDpi()
    {
        HDC hdc = ::GetDC(NULL);
        int dpi = hdc ? ::GetDeviceCaps(hdc, LOGPIXELSX) : 96;
        if (hdc)
            ::ReleaseDC(NULL, hdc);
        return dpi;
    }

    // 窗口所在显示器的 DPI（Win10 1607+ 用 GetDpiForWindow，否则回退系统 DPI）
    int WindowDpi(HWND hWnd)
    {
        static UINT(WINAPI* pGetDpiForWindow)(HWND) = NULL;
        static bool s_tried = false;
        if (!s_tried)
        {
            HMODULE hUser = ::GetModuleHandleW(L"user32.dll");
            if (hUser)
                pGetDpiForWindow = (UINT(WINAPI*)(HWND))::GetProcAddress(
                                       hUser, "GetDpiForWindow");
            s_tried = true;
        }
        if (pGetDpiForWindow)
            return (int)pGetDpiForWindow(hWnd);
        return SystemDpi();
    }
}

namespace Theme
{
    CTheme& Get()
    {
        static CTheme s_theme;
        // 首次访问时初始化 DPI 缩放（须在 SetupDpiAwareness 之后）
        static bool s_dpiInit = false;
        if (!s_dpiInit)
        {
            ApplyScale(s_theme, SystemDpi() / 96.0f);
            s_dpiInit = true;
        }
        return s_theme;
    }

    // 当前缩放系数（96 = 1.0）
    float Scale()
    {
        return Get().dpiScale;
    }

    // 按窗口所在显示器 DPI 设置缩放（Per-Monitor；Win7 回退系统 DPI）
    void SetScaleFor(HWND hWnd)
    {
        ApplyScale(Get(), WindowDpi(hWnd) / 96.0f);
    }

    // 直接设置缩放系数（对话框关闭后恢复主窗口用）
    void SetScale(float scale)
    {
        ApplyScale(Get(), scale);
    }

    // 运行中系统 DPI 变化时重新检测（Win7 System 感知下的回退路径）
    void RefreshDpi()
    {
        ApplyScale(Get(), SystemDpi() / 96.0f);
    }

    // 按 DPI 缩放像素值（四舍五入）
    int S(int v)
    {
        return (int)(Get().dpiScale * v + 0.5f);
    }

    // 输入框文字像素字号（皮肤 fontsize > 0 时按其值 × DPI；否则内置默认 18px）
    int InputFontPx()
    {
        const CTheme& t = Get();
        return t.skinFontSize > 0
                   ? (int)(t.skinFontSize * t.dpiScale + 0.5f)
                   : S(18);
    }

    // 列表文字像素字号。皮肤 listfontsize 表示"名称"在 96DPI 下的字号；
    // 描述/组头/徽标等按各自默认字号与名称默认 15px 的比值等比缩放，
    // 保证设置任意列表字号后文字层级关系不变。未指定 listfontsize 时
    // 回退 fontsize（兼容只配置 fontsize 的旧皮肤让列表整体跟随）；
    // 两者均未指定则用内置默认（S(basePx)）。
    int ListFontPx(int basePx)
    {
        const CTheme& t = Get();
        int ref = t.skinListFontSize > 0 ? t.skinListFontSize
                                         : t.skinFontSize;
        if (ref > 0)
        {
            int px = (int)(ref * t.dpiScale * basePx / 15.0 + 0.5);
            if (px < 8)   // 下限保护，避免字号过小不可读
                px = 8;
            return px;
        }
        return S(basePx);
    }

    // 创建主题字体：皮肤指定 fontname/fontbold 时生效；字号由调用方传入
    bool CreateSkinFont(CFont& font, int sizePx, int weight, LPCTSTR defaultFace,
                        bool isList)
    {
        const CTheme& t = Get();
        // 列表优先使用 listfontname；空则回退 fontname / 默认字体
        LPCTSTR face = defaultFace;
        if (isList && !t.skinListFontName.IsEmpty())
            face = (LPCTSTR)t.skinListFontName;
        else if (!t.skinFontName.IsEmpty())
            face = (LPCTSTR)t.skinFontName;
        int w = t.skinFontBold ? FW_BOLD : weight;
        return font.CreateFont(-sizePx, 0, 0, 0, w, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH, face) != FALSE;
    }

    // 以平铺方式绘制皮肤背景图（循环 DrawImage 填满区域）
    // position：0=从左上角平铺；1=先居中定位再向四周平铺（executor center）
    void TileBitmap(HDC hdc, Gdiplus::Bitmap* bmp, const RECT& rc, int position)
    {
        if (!bmp || !hdc)
            return;
        INT w = (INT)bmp->GetWidth();
        INT h = (INT)bmp->GetHeight();
        if (w == 0 || h == 0)
            return;
        const INT rw = rc.right - rc.left;
        const INT rh = rc.bottom - rc.top;
        Gdiplus::Graphics g(hdc);
        if (position == 2)   // cover：等比缩放铺满本区域（取较大缩放比），溢出部分裁剪
        {
            float sx = (float)rw / (float)w;
            float sy = (float)rh / (float)h;
            float sc = (sx > sy) ? sx : sy;
            INT dw = (INT)(w * sc + 0.5f);
            INT dh = (INT)(h * sc + 0.5f);
            INT dx = rc.left + (rw - dw) / 2;
            INT dy = rc.top + (rh - dh) / 2;
            // IntersectClip：与 DC 已有裁剪求交（DrawSearchPanel 先设了圆角
            // 裁剪区，SetClip 会整体替换掉它，导致 cover 溢出圆角）
            g.IntersectClip(Gdiplus::Rect(rc.left, rc.top, rw, rh));
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(bmp, dx, dy, dw, dh);
            return;
        }
        INT startX = rc.left, startY = rc.top;
        if (position == 1)
        {
            startX = rc.left + ((rc.right - rc.left) - w) / 2;
            startY = rc.top + ((rc.bottom - rc.top) - h) / 2;
            while (startX > rc.left) startX -= w;  // 向左回退铺满左侧
            while (startY > rc.top)  startY -= h;  // 向上回退铺满上侧
        }
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        for (INT y = startY; y < rc.bottom; y += h)
            for (INT x = startX; x < rc.right; x += w)
                g.DrawImage(bmp, x, y, w, h);
    }

    bool Toggle()
    {
        CTheme& t = Get();
        t.Load(!t.dark);
        NotifyChanged();
        return t.dark;
    }

    void SetDark(bool dark)
    {
        CTheme& t = Get();
        t.Load(dark);
    }

    bool IsDark()
    {
        return Get().dark;
    }

    bool SystemPrefersDark()
    {
        // Win7 无系统深色模式（注册表无此键 → 深色）；Win10/11 跟随系统
        return !ReadAppsUseLightTheme();
    }

    void NotifyChanged()
    {
        // 仅向同进程顶层窗口非阻塞广播，避免跨进程 SendMessage 卡死
        ::EnumWindows([](HWND hWnd, LPARAM) -> BOOL {
            DWORD pid = 0;
            ::GetWindowThreadProcessId(hWnd, &pid);
            if (pid == ::GetCurrentProcessId())
                ::PostMessage(hWnd, WM_ALMRUN_THEMECHANGED, 0, 0);
            return TRUE;
        }, 0);
    }

    // 检测系统是否支持 Acrylic（Win10 1803+ = build 17134）
    bool CanAcrylic()
    {
        typedef LONG(WINAPI* pfnRtlGetVersion)(void*);
        HMODULE hNt = ::GetModuleHandleW(L"ntdll.dll");
        if (hNt == NULL)
            return false;
        auto RtlGetVersion = (pfnRtlGetVersion)::GetProcAddress(hNt, "RtlGetVersion");
        if (RtlGetVersion == NULL)
            return false;

        struct OSVER
        {
            ULONG dwOSVersionInfoSize;
            ULONG dwMajorVersion;
            ULONG dwMinorVersion;
            ULONG dwBuildNumber;
            ULONG dwPlatformId;
            WCHAR szCSDVersion[128];
        } ver;
        memset(&ver, 0, sizeof(ver));
        ver.dwOSVersionInfoSize = sizeof(ver);
        if (RtlGetVersion(&ver) != 0)
            return false;
        if (ver.dwMajorVersion > 10)
            return true;
        if (ver.dwMajorVersion == 10 && ver.dwBuildNumber >= 17134)
            return true;
        return false;
    }

    // 启用/关闭窗口 Acrylic 毛玻璃；Win7/不支持返回 false
    bool EnableAcrylic(HWND hWnd, bool enable)
    {
        typedef BOOL(WINAPI* pfnSetWCA)(HWND, void*);
        static pfnSetWCA pSetWCA = NULL;
        if (pSetWCA == NULL)
        {
            HMODULE hUser = ::GetModuleHandleW(L"user32.dll");
            if (hUser)
                pSetWCA = (pfnSetWCA)::GetProcAddress(hUser,
                                                      "SetWindowCompositionAttribute");
            if (pSetWCA == NULL)
                return false;   // Win7 及更早
        }

        struct AccentPolicy
        {
            int   state;
            DWORD flags;
            DWORD color;
            DWORD animationId;
        };
        struct WinCompositionAttrData
        {
            int   attrib;
            void* data;
            SIZE_T size;
        };

        AccentPolicy policy;
        memset(&policy, 0, sizeof(policy));
        if (enable)
        {
            policy.state = 4;   // ACCENT_ENABLE_ACRYLICBLURBEHIND
            // GradientColor: 0xAABBGGRR（深色蓝 tint，半透明）
            policy.color = 0x802A2620;
        }
        WinCompositionAttrData data;
        data.attrib = 19;   // WCA_ACCENT_POLICY
        data.data = &policy;
        data.size = sizeof(policy);
        return pSetWCA(hWnd, &data) != FALSE;
    }
}

// 创建圆角区域（统一半径）
HRGN CreateRoundRectRgn2(int left, int top, int right, int bottom, int r)
{
    return ::CreateRoundRectRgn(left, top, right, bottom, r * 2, r * 2);
}

// 以带透明度颜色填充矩形（32bpp DIB + AlphaBlend；需 msimg32.lib）
void FillAlphaRect(HDC hdc, const RECT& rc, COLORREF rgb, BYTE alpha)
{
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;   // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC memDC = ::CreateCompatibleDC(hdc);
    HBITMAP bmp = ::CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (bmp == NULL)
    {
        ::DeleteDC(memDC);
        return;
    }
    HBITMAP hOld = (HBITMAP)::SelectObject(memDC, bmp);

    BYTE r = GetRValue(rgb), g = GetGValue(rgb), b = GetBValue(rgb);
    BYTE* p = (BYTE*)bits;
    int total = w * h;
    for (int i = 0; i < total; ++i)
    {
        int j = i * 4;
        p[j]     = b;
        p[j + 1] = g;
        p[j + 2] = r;
        p[j + 3] = alpha;
    }

    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    ::AlphaBlend(hdc, rc.left, rc.top, w, h, memDC, 0, 0, w, h, bf);

    ::SelectObject(memDC, hOld);
    ::DeleteObject(bmp);
    ::DeleteDC(memDC);
}

// 两色垂直渐变填充（逐行插值，近似渐变）
void FillGradientRect(HDC hdc, const RECT& rc, COLORREF top, COLORREF bottom)
{
    int h = rc.bottom - rc.top;
    if (h <= 0)
        return;
    int r0 = GetRValue(top),  g0 = GetGValue(top),  b0 = GetBValue(top);
    int r1 = GetRValue(bottom), g1 = GetGValue(bottom), b1 = GetBValue(bottom);
    // 逐行插值。原实现每行 CreatePen/DeleteObject：一次窗口高度的渐变要创建
    // 上百个 GDI 对象，且 GDI 对象在换肤/拖动时反复创建销毁，是明显的性能热点。
    // 改为直接写位图（每行一个像素宽的扫描线），全程零 GDI 对象分配。
    int w = rc.right - rc.left;
    if (w <= 0)
        return;
    // 构造 1×h 的 32bpp 位图：每行一个像素，绘制时纵向拉伸到目标高度
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = 1;
    bi.bmiHeader.biHeight      = -h;          // 负值 = 自上而下（top-down）
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP bmp = ::CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bmp || !bits)
    {
        if (bmp)
            ::DeleteObject(bmp);
        return;
    }
    BYTE* p = static_cast<BYTE*>(bits);
    for (int y = 0; y < h; ++y)
    {
        double t = (h <= 1) ? 0.0 : (double)y / (h - 1);
        // DIB 为 BGRA 顺序
        p[(size_t)y * 4 + 0] = (BYTE)(int)(b0 + (b1 - b0) * t);
        p[(size_t)y * 4 + 1] = (BYTE)(int)(g0 + (g1 - g0) * t);
        p[(size_t)y * 4 + 2] = (BYTE)(int)(r0 + (r1 - r0) * t);
        p[(size_t)y * 4 + 3] = 0xFF;
    }
    HDC memDC = ::CreateCompatibleDC(hdc);
    if (memDC)
    {
        HGDIOBJ hOld = ::SelectObject(memDC, bmp);
        // 横向 1px 拉伸到 w：必须显式用 COLORONCOLOR。默认的 BLACKONWHITE
        // 会做"或"运算降采样，在源宽度只有 1 像素时可能产生非预期的色偏。
        // 先取旧模式再设置，改完恢复：GetStretchBltMode 才是可靠取旧值的途径
        int oldMode = ::GetStretchBltMode(hdc);
        ::SetStretchBltMode(hdc, COLORONCOLOR);
        ::StretchBlt(hdc, rc.left, rc.top, w, h, memDC, 0, 0, 1, h, SRCCOPY);
        ::SetStretchBltMode(hdc, oldMode);
        ::SelectObject(memDC, hOld);
        ::DeleteDC(memDC);
    }
    ::DeleteObject(bmp);
}

// ListView 不走 WM_CTLCOLOR，需显式设置背景/文字/文字底色。
// 原先 ConfigDlg / PluginMgrDlg / PluginPageDlg 各有一份逐字节相同的副本，提取共用。
void Theme::ApplyListColors(HWND hList)
{
    if (!::IsWindow(hList))
        return;
    const CTheme& t = Theme::Get();
    if (t.dark)
    {
        ListView_SetBkColor(hList, t.bgPanel);
        ListView_SetTextColor(hList, t.text);
        ListView_SetTextBkColor(hList, t.bgPanel);
    }
    else
    {
        ListView_SetBkColor(hList, ::GetSysColor(COLOR_WINDOW));
        ListView_SetTextColor(hList, ::GetSysColor(COLOR_WINDOWTEXT));
        ListView_SetTextBkColor(hList, CLR_NONE);
    }
}


