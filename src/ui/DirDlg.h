// DirDlg.h - 扫描目录编辑对话框（命令管理器：添加/修改自动扫描目录规则）
#pragma once

#include "stdafx.h"
#include "DlgSkin.h"
#include "resource.h"

#include <shlobj.h>

class CDirDlg : public CDialogImpl<CDirDlg>
{
public:
    enum { IDD = IDD_ADDDIR };

    BEGIN_MSG_MAP(CDirDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDC_DIR_BROWSE, OnBrowse)
        COMMAND_ID_HANDLER(IDC_DIR_OK, OnOk)
        COMMAND_ID_HANDLER(IDC_DIR_CANCEL, OnCancel)
        COMMAND_ID_HANDLER(IDCANCEL, OnCancel)   // 支持 ESC 退出
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
    END_MSG_MAP()

    // 预填数据（编辑模式）；添加模式传空路径
    void SetData(const CString& path, const CString& include,
                 const CString& exclude, int sub)
    {
        m_path = path; m_include = include;
        m_exclude = exclude; m_sub = sub;
    }

    CString GetPath() const { return m_path; }
    CString GetInclude() const { return m_include; }
    CString GetExclude() const { return m_exclude; }
    int GetSub() const { return m_sub; }

    // 解析路径中所有 "|" 段的监测前缀 *（粒度 A：全部段统一）。返回去掉 * 的干净路径
    static void ParseMonitorPrefix(const CString& path, CString& clean, bool& monitor)
    {
        int total = 0, withStar = 0;
        CString s = path, out;
        while (!s.IsEmpty())
        {
            int pos = s.Find(_T('|'));
            CString seg = (pos >= 0) ? s.Left(pos) : s;
            s = (pos >= 0) ? s.Mid(pos + 1) : CString();
            seg.Trim();
            ++total;
            if (seg.GetLength() >= 1 && seg[0] == _T('*'))
            {
                ++withStar;
                seg = seg.Mid(1);
            }
            if (!out.IsEmpty())
                out += _T('|');
            out += seg;
        }
        clean = out;
        monitor = (total > 0 && withStar == total);   // 全部段带 * 才视为监测（粒度A；空路径=false）
    }
    // 按监测标志给所有 "|" 段统一加 * 前缀
    static CString AddMonitorPrefix(const CString& clean, bool monitor)
    {
        if (!monitor)
            return clean;
        CString s = clean, out;
        while (!s.IsEmpty())
        {
            int pos = s.Find(_T('|'));
            CString seg = (pos >= 0) ? s.Left(pos) : s;
            s = (pos >= 0) ? s.Mid(pos + 1) : CString();
            seg.Trim();
            if (!out.IsEmpty())
                out += _T('|');
            out += _T('*') + seg;
        }
        return out;
    }

private:
    CString m_path, m_include, m_exclude;
    int m_sub = 0;
    bool m_monitor = false;   // 监测变化（对应路径 * 前缀）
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
        m_skin.BeginDpi(m_hWnd);   // 对话框按所在显示器 DPI 缩放（创建控件前）

        // 标题：添加 / 编辑
        SetWindowText(m_path.IsEmpty() ? _T("添加扫描目录")
                                       : _T("编辑扫描目录"));

        CString cleanPath;
        ParseMonitorPrefix(m_path, cleanPath, m_monitor);
        ::SetDlgItemText(m_hWnd, IDC_DIR_PATH, cleanPath);
        ::SetDlgItemText(m_hWnd, IDC_DIR_INCLUDE, m_include);
        ::SetDlgItemText(m_hWnd, IDC_DIR_EXCLUDE, m_exclude);
        ::SendDlgItemMessage(m_hWnd, IDC_DIR_MONITOR, BM_SETCHECK,
                             m_monitor ? BST_CHECKED : BST_UNCHECKED, 0);

        // sub 下拉：0=仅当前目录，1/2/3=层数，-1=所有子目录
        CComboBox cb(::GetDlgItem(m_hWnd, IDC_DIR_SUB));
        const struct { int v; LPCTSTR t; } opts[] = {
            { 0,   _T("0 - 仅当前目录") },
            { 1,   _T("1 - 一层子目录") },
            { 2,   _T("2 - 两层子目录") },
            { 3,   _T("3 - 三层子目录") },
            { -1,  _T("-1 - 所有子目录") },
        };
        int sel = 0;
        for (int i = 0; i < 5; ++i)
        {
            int idx = cb.AddString(opts[i].t);
            if (idx >= 0)
                cb.SetItemData(idx, opts[i].v);
            if (opts[i].v == m_sub)
                sel = idx;
        }
        cb.SetCurSel(sel);

        ::SetFocus(::GetDlgItem(m_hWnd, IDC_DIR_PATH));
        return FALSE;
    }

    LRESULT OnBrowse(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/)
    {
        BROWSEINFO bi = { 0 };
        bi.hwndOwner = m_hWnd;
        bi.lpszTitle = _T("选择要自动扫描的目录：");
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        LPITEMIDLIST pidl = ::SHBrowseForFolder(&bi);
        if (!pidl)
            return 0;
        TCHAR dir[MAX_PATH] = { 0 };
        if (::SHGetPathFromIDList(pidl, dir))
            ::SetDlgItemText(m_hWnd, IDC_DIR_PATH, dir);
        ::CoTaskMemFree(pidl);
        return 0;
    }

    LRESULT OnOk(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                 BOOL& /*bHandled*/)
    {
        TCHAR buf[MAX_PATH * 2] = { 0 };
        ::GetDlgItemText(m_hWnd, IDC_DIR_PATH, buf, MAX_PATH * 2);
        m_path = buf;
        m_path.Trim();
        if (m_path.IsEmpty())
        {
            ::MessageBox(m_hWnd, _T("请选择要扫描的目录。"), _T("ALMRun"),
                         MB_ICONINFORMATION);
            return 0;
        }
        ::GetDlgItemText(m_hWnd, IDC_DIR_INCLUDE, buf, MAX_PATH * 2);
        m_include = buf;
        m_include.Trim();
        ::GetDlgItemText(m_hWnd, IDC_DIR_EXCLUDE, buf, MAX_PATH * 2);
        m_exclude = buf;
        m_exclude.Trim();

        CComboBox cb(::GetDlgItem(m_hWnd, IDC_DIR_SUB));
        int iSel = cb.GetCurSel();
        if (iSel >= 0)
            m_sub = (int)cb.GetItemData(iSel);

        bool monitor = (::SendDlgItemMessage(m_hWnd, IDC_DIR_MONITOR,
                                             BM_GETCHECK, 0, 0) == BST_CHECKED);
        // 按监测标志统一给所有目录段加 * 前缀（粒度 A）
        m_path = AddMonitorPrefix(m_path, monitor);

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
