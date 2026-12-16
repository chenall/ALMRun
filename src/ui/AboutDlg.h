// AboutDlg.h - 关于对话框（F1 触发）
#pragma once

#include "stdafx.h"
#include "DlgSkin.h"
#include <vector>
#include "resource.h"

class CAboutDlg : public CDialogImpl<CAboutDlg>
{
public:
    enum { IDD = IDD_ABOUT };

    BEGIN_MSG_MAP(CAboutDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDC_ABOUT_OK, OnOk)
        COMMAND_ID_HANDLER(IDCANCEL, OnEscClose)   // 支持 ESC 退出
        COMMAND_HANDLER(IDC_ABOUT_URL, STN_CLICKED, OnUrlClick)
        MESSAGE_HANDLER(WM_SETCURSOR, OnSetCursor)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
        MSG_WM_CLOSE(OnClose)
    END_MSG_MAP()

private:
    CDlgSkin m_skin;
    CFont    m_fontLink;   // 网址链接下划线字体

    BOOL OnEraseBkgnd(CDCHandle dc) { return m_skin.OnEraseBkgnd(dc); }

    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam,
                       BOOL& /*bHandled*/)
    {
        // 作者网址链接：强调色 + 下划线（深浅主题自适应）
        if (uMsg == WM_CTLCOLORSTATIC && lParam != 0 &&
            ::GetDlgCtrlID((HWND)lParam) == IDC_ABOUT_URL)
        {
            ::SetTextColor((HDC)wParam, Theme::Get().accentText);
            ::SetBkMode((HDC)wParam, TRANSPARENT);
            ::SelectObject((HDC)wParam, m_fontLink.m_hFont);
            return (LRESULT)m_skin.hBg;
        }
        return m_skin.OnCtlColor(uMsg, wParam);
    }

    BOOL OnInitDialog(HWND /*wndFocus*/, LPARAM /*lInitParam*/)
    {
        m_skin.EnableAcrylicFor(m_hWnd);
        m_skin.BeginDpi(m_hWnd);   // 对话框按所在显示器 DPI 缩放

        // 网址链接下划线字体（基于系统默认 GUI 字体派生）
        LOGFONT lf = { 0 };
        HFONT hSys = (HFONT)::GetStockObject(DEFAULT_GUI_FONT);
        ::GetObject(hSys, sizeof(lf), &lf);
        lf.lfUnderline = TRUE;
        m_fontLink.CreateFontIndirect(&lf);

        // 版本号：从 exe 文件资源动态读取（与文件属性一致，随版本宏自动更新）
        SetDlgItemText(IDC_ABOUT_VERSION, GetExeVersion());
        return TRUE;
    }

    // 读取当前 exe 的版本号（"版本 x.y.z.w"）；读取失败返回空串
    static CString GetExeVersion()
    {
        CString ver;
        TCHAR path[MAX_PATH] = { 0 };
        if (!::GetModuleFileName(NULL, path, MAX_PATH))
            return ver;
        DWORD dwHandle = 0;
        DWORD size = ::GetFileVersionInfoSize(path, &dwHandle);
        if (size == 0)
            return ver;
        std::vector<BYTE> buf(size);
        if (!::GetFileVersionInfo(path, 0, size, buf.data()))
            return ver;
        VS_FIXEDFILEINFO* ffi = NULL;
        UINT len = 0;
        if (::VerQueryValue(buf.data(), _T("\\"), (void**)&ffi, &len) && ffi && len)
        {
            ver.Format(_T("版本 %d.%d.%d.%d"),
                       HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
                       HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS));
        }
        return ver;
    }

    // 点击作者网址：默认浏览器打开 chenall.net
    LRESULT OnUrlClick(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/)
    {
        ::ShellExecute(NULL, _T("open"), _T("http://chenall.net"),
                       NULL, NULL, SW_SHOWNORMAL);
        return 0;
    }

    // 悬停网址：显示手型光标
    LRESULT OnSetCursor(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/,
                        BOOL& /*bHandled*/)
    {
        HWND hUrl = ::GetDlgItem(m_hWnd, IDC_ABOUT_URL);
        if (hUrl)
        {
            CRect rc;
            ::GetWindowRect(hUrl, &rc);
            CPoint pt;
            ::GetCursorPos(&pt);
            if (rc.PtInRect(pt))
            {
                ::SetCursor(::LoadCursor(NULL, IDC_HAND));
                return TRUE;
            }
        }
        return FALSE;
    }

    void OnClose() { EndDialog(IDCANCEL); }
    LRESULT OnEscClose(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/) { OnClose(); return 0; }

    LRESULT OnOk(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                 BOOL& /*bHandled*/)
    {
        EndDialog(IDOK);
        return 0;
    }
};
