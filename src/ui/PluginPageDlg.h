// PluginPageDlg.h - 插件设置宿主对话框（PCF_PAGE 内嵌配置页承载，v3 契约）
//
// 参数配置 →「插件 设置...」路由到本对话框（存在 PCF_PAGE 插件时）：
// 左侧列内嵌配置页插件，右侧容器承载插件 CreateConfigPage 创建的页面。
// 页面控件生命周期随容器：切换插件或关闭对话框即销毁容器（子控件随之
// 销毁，宿主不再回调清理 —— 契约约定插件把控件建为 hwndPage 的子窗口）。
// 控件全部代码创建（统一像素布局 + CDlgSkin，风格对齐 ConfigDlg/PluginMgrDlg）。
#pragma once

#include "stdafx.h"
#include "DlgSkin.h"
#include "resource.h"

#include <vector>

// 页面容器：独立子窗口作为插件页面的父。背景按宿主主题填充（主题板
// theme->bg 与其一致，视觉无缝）；插件建 root 自绘时覆盖其上。
class CPagePane : public CWindowImpl<CPagePane>
{
public:
    DECLARE_WND_CLASS(_T("ALMRun_PluginPagePane"))

    BEGIN_MSG_MAP(CPagePane)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORLISTBOX, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColor)
    END_MSG_MAP()

    // 注意：_U_RECT 不接受 const 引用（C2664），此处须非 const CRect&
    BOOL CreatePane(HWND parent, CRect& rc)
    {
        if (!Create(parent, rc, NULL,
                    WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0U))
            return FALSE;
        UpdateThemeBrushes();
        return TRUE;
    }

    void RefreshTheme()
    {
        UpdateThemeBrushes();
        if (m_hWnd)
            RedrawWindow(NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    ~CPagePane() { FreeBrushes(); }

private:
    HBRUSH   m_hBg = NULL, m_hPanel = NULL;
    COLORREF m_bg, m_panel, m_text, m_textDim;

    void FreeBrushes()
    {
        if (m_hBg)    { ::DeleteObject(m_hBg);    m_hBg = NULL; }
        if (m_hPanel) { ::DeleteObject(m_hPanel); m_hPanel = NULL; }
    }

    void UpdateThemeBrushes()
    {
        const CTheme& t = Theme::Get();
        m_bg    = t.bg;
        m_panel = t.bgPanel;
        m_text  = t.text;
        m_textDim = t.textDim;
        FreeBrushes();
        m_hBg = ::CreateSolidBrush(m_bg);
        m_hPanel = ::CreateSolidBrush(m_panel);
    }

    BOOL OnEraseBkgnd(CDCHandle dc)
    {
        CRect rc;
        ::GetClientRect(m_hWnd, &rc);
        ::FillRect(dc.m_hDC, &rc, m_hBg);
        return TRUE;
    }

    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM /*lParam*/,
                       BOOL& /*bHandled*/)
    {
        HDC hdc = (HDC)wParam;
        const int type = (int)uMsg - WM_CTLCOLORMSGBOX;
        ::SetBkMode(hdc, TRANSPARENT);
        switch (type)
        {
        case CTLCOLOR_EDIT:
            ::SetTextColor(hdc, m_text);
            ::SetBkMode(hdc, OPAQUE);
            ::SetBkColor(hdc, m_panel);
            return (LRESULT)m_hPanel;
        case CTLCOLOR_STATIC:
            ::SetTextColor(hdc, m_textDim);
            return (LRESULT)m_hBg;
        case CTLCOLOR_BTN:
            ::SetTextColor(hdc, m_text);
            return (LRESULT)m_hBg;
        default:
            return (LRESULT)m_hBg;
        }
    }
};

class CPluginPageDlg : public CDialogImpl<CPluginPageDlg>
{
public:
    enum { IDD = IDD_PLUGINPAGE };

    // 可选：打开后预选该插件（稳定名；空 = 默认第一个）
    CString m_initialName;

    // 代码创建的控件 ID
    enum
    {
        IDC_PP_LIST  = 0x3201,   // 左侧插件列表（单选）
        IDC_PP_HINT  = 0x3202,   // 页面说明 / 失败原因
        IDC_PP_CLOSE = 0x3203,   // 关闭
    };

    BEGIN_MSG_MAP(CPluginPageDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDC_PP_CLOSE, OnCloseCmd)
        COMMAND_ID_HANDLER(IDCANCEL, OnCloseCmd)   // ESC 等同关闭
        MESSAGE_HANDLER(WM_ALMRUN_THEMECHANGED, OnThemeChanged)
        NOTIFY_HANDLER(IDC_PP_LIST, LVN_ITEMCHANGED, OnItemChanged)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORLISTBOX, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
        MSG_WM_CLOSE(OnClose)
    END_MSG_MAP()

private:
    CDlgSkin m_skin;
    CListViewCtrl m_list;
    CPagePane m_pane;
    std::vector<CString> m_names;   // PCF_PAGE 插件稳定名快照（行下标即索引）
    CString m_hint;
    int m_currentRow = -1;          // 当前显示页的行（-1=无）
    bool m_updating = false;        // Populate/预选期间的防递归

    BOOL OnInitDialog(HWND wndFocus, LPARAM lInitParam);
    void OnClose();
    LRESULT OnCloseCmd(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/);
    LRESULT OnItemChanged(int /*idCtrl*/, LPNMHDR pnmh, BOOL& /*bHandled*/);
    LRESULT OnThemeChanged(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/,
                           BOOL& /*bHandled*/);
    BOOL OnEraseBkgnd(CDCHandle dc);
    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam,
                       BOOL& /*bHandled*/);

    void Populate();       // 从 GetConfigPages 填左侧列表
    void ShowPage(int row);// 重建容器并让插件在容器里创建配置页
    void SetHint(const CString& s);
    void ApplyListTheme();
};
