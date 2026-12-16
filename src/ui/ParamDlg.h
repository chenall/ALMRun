// ParamDlg.h - 参数输入对话框（特殊参数 {%p+} / '+' 前缀强制输入参数时弹出）
#pragma once

#include "stdafx.h"
#include "DlgSkin.h"
#include "resource.h"

class CParamDlg : public CDialogImpl<CParamDlg>
{
public:
    enum { IDD = IDD_PARAM };

    BEGIN_MSG_MAP(CParamDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDC_PARAM_OK, OnOk)
        COMMAND_ID_HANDLER(IDC_PARAM_CANCEL, OnCancel)
        COMMAND_ID_HANDLER(IDCANCEL, OnCancel)   // 支持 ESC 退出
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
    END_MSG_MAP()

    // 提示文本（如命令名）
    void SetTitleText(const CString& s) { m_prompt = s; }
    CString GetValue() const { return m_value; }

private:
    CString m_prompt;
    CString m_value;
    CDlgSkin m_skin;

    BOOL OnEraseBkgnd(CDCHandle dc) { return m_skin.OnEraseBkgnd(dc); }

    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM /*lParam*/,
                       BOOL& /*bHandled*/)
    {
        return m_skin.OnCtlColor(uMsg, wParam);
    }

    BOOL OnInitDialog(HWND /*wndFocus*/, LPARAM /*lInitParam*/)
    {
        m_skin.EnableAcrylicFor(m_hWnd);
        m_skin.BeginDpi(m_hWnd);   // 对话框按所在显示器 DPI 缩放
        if (!m_prompt.IsEmpty())
        {
            CString s;
            s.Format(_T("命令“%s”需要输入参数："), (LPCTSTR)m_prompt);
            ::SetDlgItemText(m_hWnd, IDC_PARAM_PROMPT, s);
        }
        ::SetFocus(::GetDlgItem(m_hWnd, IDC_PARAM_EDIT));
        return FALSE;
    }

    LRESULT OnOk(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                 BOOL& /*bHandled*/)
    {
        TCHAR buf[1024] = { 0 };
        ::GetDlgItemText(m_hWnd, IDC_PARAM_EDIT, buf, 1024);
        m_value = buf;
        EndDialog(IDOK);
        return 0;
    }

    LRESULT OnCancel(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/)
    {
        EndDialog(IDCANCEL);
        return 0;
    }
};
