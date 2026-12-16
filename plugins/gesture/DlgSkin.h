// [插件本地副本] 与 src\DlgSkin.h 保持同步；独立于宿主 stdafx，保证 gesture.dll 自包含。
// DlgSkin.h - 对话框深色换肤辅助（背景 + 子控件配色 + 可选毛玻璃）
#pragma once

#include "stdafx.h"
#include "Theme.h"

// 用法：对话框类加成员 CDlgSkin m_skin;
//   - OnInitDialog: m_skin.EnableAcrylicFor(m_hWnd); m_skin.BeginDpi(m_hWnd);
//     （BeginDpi 必须在创建代码控件之前调用，对话框按所在显示器 DPI 缩放）
//   - 消息映射: MSG_WM_ERASEBKGND(OnEraseBkgnd) +
//     MESSAGE_HANDLER(WM_CTLCOLORSTATIC/BTN/EDIT/DLG, OnCtlColor)
//   - OnEraseBkgnd 转发 m_skin.OnEraseBkgnd(dc); OnCtlColor 转发 m_skin.OnCtlColor(uMsg, wParam)
//   - 对话框关闭后由析构自动恢复主窗口的 DPI 缩放（无需手动 EndDpi）
class CDlgSkin
{
public:
    HWND m_hWnd = NULL;   // 关联的对话框窗口（EnableAcrylicFor / BeginDpi 时记录）
    bool acrylic = false;
    HBRUSH hBg = NULL, hPanel = NULL;
    COLORREF bgColor, panelColor, textColor, dimColor;

    CDlgSkin()
    {
        CTheme& t = Theme::Get();
        bgColor = t.bg;
        panelColor = t.bgPanel;
        textColor = t.text;
        dimColor = t.textDim;
        hBg = ::CreateSolidBrush(bgColor);
        hPanel = ::CreateSolidBrush(panelColor);
    }

    ~CDlgSkin()
    {
        // 对话框关闭后恢复主窗口的 DPI 缩放（BeginDpi 已保存）
        if (m_beganDpi)
            Theme::SetScale(m_savedScale);
        if (hBg)  ::DeleteObject(hBg);
        if (hPanel) ::DeleteObject(hPanel);
    }

    // 启用窗口 Acrylic 毛玻璃（Win10 1803+；失败无副作用）
    // 默认关闭：半透明背景会使 GDI 文字产生彩色杂边，改用不透明深色背景
    void EnableAcrylicFor(HWND hWnd)
    {
        m_hWnd = hWnd;
        const bool kAllowAcrylic = false;   // 如需毛玻璃改为 true（需处理文字抗锯齿）
        if (kAllowAcrylic && Theme::CanAcrylic() && Theme::EnableAcrylic(hWnd, true))
            acrylic = true;
    }

    // 对话框按所在显示器 DPI 缩放：保存主窗口缩放，切到本窗口的 DPI。
    // 必须在对话框创建代码控件之前调用（创建坐标用 Theme::S() 取当前缩放）。
    void BeginDpi(HWND hWnd)
    {
        m_hWnd = hWnd;
        m_savedScale = Theme::Scale();
        Theme::SetScaleFor(hWnd);
        m_beganDpi = true;
    }

    // 显式恢复主窗口缩放（通常由析构自动调用，无需手动）
    void EndDpi()
    {
        if (m_beganDpi)
        {
            Theme::SetScale(m_savedScale);
            m_beganDpi = false;
        }
    }

    // 主题变化后重建画刷与颜色（配合 WM_ALMRUN_THEMECHANGED 调用）
    void RefreshTheme()
    {
        CTheme& t = Theme::Get();
        bgColor = t.bg;
        panelColor = t.bgPanel;
        textColor = t.text;
        dimColor = t.textDim;
        if (hBg)    ::DeleteObject(hBg);
        if (hPanel) ::DeleteObject(hPanel);
        hBg = ::CreateSolidBrush(bgColor);
        hPanel = ::CreateSolidBrush(panelColor);
    }

    // 对话框 WM_ERASEBKGND 统一处理
    BOOL OnEraseBkgnd(CDCHandle dc)
    {
        CRect rc;
        ::GetClientRect(m_hWnd, &rc);
        FillBg(dc.m_hDC, rc);
        return TRUE;
    }

    // 对话框 WM_CTLCOLOR* 统一处理（uMsg - WM_CTLCOLORMSGBOX 得 ctrlType）
    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam)
    {
        int ctrlType = (int)uMsg - WM_CTLCOLORMSGBOX;
        return (LRESULT)CtlColor((HDC)wParam, ctrlType);
    }

    // 填充对话框背景（Acrylic 半透明 / 纯色）
    void FillBg(HDC hdc, const RECT& rc)
    {
        if (acrylic)
            FillAlphaRect(hdc, rc, bgColor, 200);
        else
            ::FillRect(hdc, &rc, hBg);
    }

private:
    float m_savedScale = 1.0f;   // BeginDpi 时保存的主窗口缩放
    bool  m_beganDpi = false;    // 是否已 BeginDpi（析构时据此恢复）

    // WM_CTLCOLOR* 统一换肤（ctrlType 即 CTLCOLOR_* 常量）
    HBRUSH CtlColor(HDC hdc, int ctrlType)
    {
        ::SetBkMode(hdc, TRANSPARENT);
        switch (ctrlType)
        {
        case CTLCOLOR_EDIT:
            ::SetTextColor(hdc, textColor);
            // 编辑框文字背景用不透明画刷色：TRANSPARENT 会导致多行编辑框
            // 滚动/局部重绘时旧文字不擦除、新文字叠加出现重叠重影
            ::SetBkMode(hdc, OPAQUE);
            ::SetBkColor(hdc, panelColor);
            return hPanel;
        case CTLCOLOR_STATIC:
            ::SetTextColor(hdc, dimColor);
            return hBg;
        case CTLCOLOR_BTN:
            ::SetTextColor(hdc, textColor);
            return hBg;
        case CTLCOLOR_LISTBOX:
            ::SetTextColor(hdc, textColor);
            return hPanel;
        case CTLCOLOR_SCROLLBAR:
            return hPanel;
        default:
            return hBg;
        }
    }
};
