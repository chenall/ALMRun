// [插件本地副本] 与 src\Theme.h 保持同步；独立于宿主 stdafx，保证 gesture.dll 自包含。
// Theme.h - 深浅主题引擎（A4/E1）
// 颜色取值对齐 UI 原型: 深色 #1E2126, 强调 #3FA9FF 等
// E1 皮肤系统将把 .skn 的颜色映射覆盖到本主题变量
#pragma once

#include "stdafx.h"

// 主题变化时各窗口应重绘（广播消息）
#define WM_ALMRUN_THEMECHANGED  (WM_APP + 20)

// 主题
struct CTheme
{
    bool  dark = true;          // 是否深色主题

    // ---- 窗口（.skin [skinvalues] 段 -> 字段映射；"派生"= Skin::Load 从已映射色计算）----
    COLORREF bg        = 0x1E2126;   // <- textbackcolor：输入框 + 结果列表整体背景
    COLORREF bgPanel   = 0x262A31;   // 派生 lighten(bg)：输入框/状态栏面板、设置对话框列表背景
    COLORREF bgHover   = 0x262B33;   // 派生 lighten(bgSelected)：结果列表悬停行背景
    COLORREF bgSelected= 0x2B4666;   // <- listfocusbgcolor：结果列表选中行背景
    COLORREF border    = 0x3A404A;   // <- inputwindowcolor：输入框描边（未配置时继承 windowcolor）
    COLORREF borderList = 0x3A404A;  // <- windowcolor：结果列表外框（executor 语义为 2px 边框）
    COLORREF topGlow   = 0x2A3038;   // 派生 lighten(bg)：主窗口顶部渐变顶色

    // ---- 文字 ----
    COLORREF text        = 0xE8EAED; // <- textcolor：输入框文字；快捷键徽标背景（派生强调）
    COLORREF textDim     = 0x9AA3AF; // <- listtextcolor：列表普通名称；状态栏文字
    COLORREF textFaint   = 0x6B7480; // <- failcolor：无结果/失败提示文字
    COLORREF descText     = 0x6B7480; // <- listtitlecolor：列表项描述文字（弱化层级）
    COLORREF textSelected = 0xE8EAED; // <- listfocustextcolor：列表选中项文字（与输入文字分离）
    COLORREF accentText   = 0x7CC0FF; // <- titletextcolor：标题/描述强调字
    COLORREF everythingText = 0x7FD88A; // 保留内置：Everything 搜索结果高亮绿（不随皮肤）

    // ---- 强调 ----
    COLORREF accent      = 0x3FA9FF; // 派生 t.text：选中行左侧强调条、输入框聚焦光晕、模式按钮
    COLORREF accentShadow= 0x2B4A66; // 派生 darken(text)：选中行快捷键徽标背景
    COLORREF accentGlow  = 0x20507A; // 派生 darken(text)：选中项外发光

    // ---- 分组标签 ----
    COLORREF groupLabel  = 0x6B7480; // 派生 textFaint：描述行次级文字（与主标题形成层级）
    COLORREF groupHeader = 0x6B7480; // 派生 lighten(textDim)：分组头标题（ALMRun 特有 UI，如"应用程序"/"插件"）
    COLORREF groupSep    = 0x2A2F38; // 派生 border：分组间分隔线

    // ---- 快捷键徽标 ----
    COLORREF keyBadgeBg  = 0x2C313A; // 派生 t.text：快捷键徽标背景（统一强调色）
    COLORREF keyBadgeText= 0x8A94A3; // 派生 bg：徽标文字（与背景强对比）

    // ---- 皮肤字体（executor skinvalues 二期；空=未指定，沿用内置雅黑）----
    // 字段语义对齐老版 ALMRun/Executor 皮肤规范：
    //   fontsize     = 输入框文字字号（skin.txt: "主界面字体大小 主要是输入窗口的字体大小"）
    //   listfontsize = 列表框文字字号（名称基准；描述/组头等按相对层级等比缩放）
    //   只配置 fontsize 的老皮肤：列表缺省跟随 fontsize（ListFontPx 内回退）
    CString skinFontName;          // <- fontname：输入框字体族（空=默认字体）
    CString skinListFontName;      // <- listfontname：列表字体族（空=跟随 fontname/默认字体）
    int     skinFontSize = 0;      // <- fontsize：输入框文字字号（0=未指定 → 内置 18px）
    int     skinListFontSize = 0;  // <- listfontsize：列表"名称"字号基准（描述/组头按层级等比缩放；0=跟随 fontsize）
    bool    skinFontBold = false;  // <- fontbold：全局加粗（输入框+列表）

    // ---- 皮肤背景平铺图（executor skintilepicture / listtilepicture）----
    Gdiplus::Bitmap* skinTileInput = nullptr;   // <- skintilepicture：输入区背景平铺图（路径相对 .skn 目录）
    Gdiplus::Bitmap* skinTileList  = nullptr;   // <- listtilepicture：列表区背景平铺图（路径相对 .skn 目录）
    int skinTileInputPos = 0;      // <- skintilepictureposition：输入区（0=左上平铺，1=center 居中平铺）
    int skinTileListPos  = 0;      // <- listtilepictureposition：列表区（0=左上，1=center，2=cover 等比缩放铺满）
    HICON  skinIcon = NULL;            // <- icondefault：无图标命令项的默认图标（路径相对 .skn 目录）

    // 释放皮肤资源（背景图）并复位皮肤字体（切换内置主题 / 清除皮肤时调用）
    void ClearSkinAssets();

    // ---- 尺寸（基准值，DPI 感知下按 dpiScale 缩放）----
    int  cornerRadius = 20;          // 窗口圆角
    int  itemHeight   = 48;          // <- listrowheight：列表项高度
    int  groupHeight  = 26;          // 分组头高度
    int  searchRadius = 12;          // 搜索框圆角

    // ---- 边框（executor bordersizewindow / bordertweaks）----
    // 0 = .skn 未配置边框宽度且未配任何边框颜色 → 沿用 ALMRun 自绘现状
    //     （输入框非聚焦 1px、聚焦 2px；列表区无外框），保证内置主题零变化。
    // >0 = 按 executor 语义绘制输入框与列表外框的线宽（未配宽但配了边框色则取官方默认 2）。
    int  borderSizeWindow = 0;       // <- bordersizewindow：输入框+列表边框像素宽（unscaled）
    bool borderTweaks     = true;    // <- bordertweaks：输入框边框圆角微调（false=直角单色矩形）

    // ---- 皮肤几何（executor minimumwidth / listitems，均为 unscaled 基准值）----
    // 0 = .skn 未配置 → 沿用 ALMRun 固定尺寸（基准宽 660 / 高 452），内置外观零变化。
    int  skinMinWidth  = 0;          // <- minimumwidth：官方默认 0=禁用，<250 无效；ALMRun 窗口
                                     //    不可缩放，故取 max(基准宽, 该值) 作为窗口宽度
    int  skinListItems = 0;          // <- listitems：可见列表项数（每项高=listrowheight）；
                                     //    >0 时窗口高度=N 行刚好完整显示，列表不再滚动

    // ---- DPI ----

    // 系统 DPI 缩放系数（96 = 1.0，150% = 1.5）；用于硬编码像素布局的等比缩放
    float dpiScale = 1.0f;

    // ---- 毛玻璃 ----
    bool acrylic = false;            // 是否已启用系统 Acrylic（Win10 1803+）

    // 加载浅色主题变量
    void LoadLight();
    // 加载深色主题变量
    void LoadDark();
    // 按方向加载
    void Load(bool isDark);
};

// 主题访问
namespace Theme
{
    CTheme& Get();
    // 切换并广播刷新（返回是否切换）
    bool Toggle();
    void SetDark(bool dark);
    bool IsDark();
    // 检测系统深浅主题（Win10/11；Win7 返回 false 即使用深色）
    bool SystemPrefersDark();
    // 广播主题变更给所有顶层窗口
    void NotifyChanged();
    // 检测系统是否支持 Acrylic（Win10 1803+ build 17134）
    bool CanAcrylic();
    // 启用/关闭窗口 Acrylic 毛玻璃；返回是否成功（Win7 返回 false）
    bool EnableAcrylic(HWND hWnd, bool enable);
    // 按 DPI 缩放像素值（四舍五入），供硬编码布局等比适配
    int  S(int v);
    // 当前缩放系数（96 = 1.0）
    float Scale();
    // 按窗口所在显示器 DPI 设置缩放（Per-Monitor；Win7 回退系统 DPI）
    void SetScaleFor(HWND hWnd);
    // 直接设置缩放系数（对话框关闭后恢复主窗口用）
    void SetScale(float scale);
    // 输入框文字像素字号：皮肤 fontsize>0 时按其值 × DPI；否则内置默认 18px。
    // 输入框 EDIT 与占位符共用，保证两处文字同号。
    int InputFontPx();
    // 列表文字像素字号：皮肤 listfontsize>0 时按"名称=该值"等比换算 basePx 对应的
    // 层级字号（basePx 为 96DPI 下的默认字号，如名称 15/描述 12/组头 12/徽标 14）；
    // 未指定 listfontsize 时回退 fontsize，仍未指定则用 S(basePx)。
    int ListFontPx(int basePx);
    // 创建主题字体：皮肤指定 fontname/fontbold 时生效；字号由调用方传入（皮肤 fontsize 仅输入框用）
    bool CreateSkinFont(CFont& font, int sizePx, int weight, LPCTSTR defaultFace,
                        bool isList = false);
    // 以平铺方式绘制皮肤背景图（bmp 为 null 时不操作；GDI+，需 gdiplus 初始化）
    void TileBitmap(HDC hdc, Gdiplus::Bitmap* bmp, const RECT& rc, int position = 0);
    // 运行中系统 DPI 变化时重新检测（WM_DPICHANGED 后调用），更新 dpiScale 与尺寸
    void RefreshDpi();
}

// 绘制辅助：创建圆角区域
HRGN CreateRoundRectRgn2(int left, int top, int right, int bottom, int r);

// 以带透明度颜色填充矩形（AlphaBlend，需 msimg32.lib）
void FillAlphaRect(HDC hdc, const RECT& rc, COLORREF rgb, BYTE alpha);

// 以两色水平渐变填充矩形（近似渐变，逐行混合）
void FillGradientRect(HDC hdc, const RECT& rc, COLORREF top, COLORREF bottom);

