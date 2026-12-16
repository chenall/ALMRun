// PluginPageDlg.cpp - 插件设置宿主对话框实现（PCF_PAGE 内嵌配置页承载）
#include "stdafx.h"
#include "PluginPageDlg.h"
#include "PluginHost.h"
#include "Theme.h"
#include "DebugLog.h"

BOOL CPluginPageDlg::OnInitDialog(HWND /*wndFocus*/, LPARAM /*lInitParam*/)
{
    m_skin.EnableAcrylicFor(m_hWnd);
    m_skin.BeginDpi(m_hWnd);

    ::SetWindowPos(m_hWnd, NULL, 0, 0, Theme::S(560), Theme::S(420),
                   SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CenterWindow();

    // 左侧插件列表（单选，无复选框）
    CRect rcList(Theme::S(14), Theme::S(14),
                 Theme::S(164), Theme::S(314));
    m_list.Create(m_hWnd, rcList, NULL,
                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT |
                  LVS_SINGLESEL | LVS_NOSORTHEADER | LVS_SHOWSELALWAYS,
                  WS_EX_CLIENTEDGE, IDC_PP_LIST);
    m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT |
                                    LVS_EX_DOUBLEBUFFER);
    m_list.InsertColumn(0, _T("插件"), LVCFMT_LEFT,
                        Theme::S(150 - 4), 0);

    // 右侧页面容器（先建，等 Populate 选中后插件在其中建页）
    CRect rcPane(Theme::S(176), Theme::S(14),
                 Theme::S(546), Theme::S(314));
    m_pane.CreatePane(m_hWnd, rcPane);

    // 底部提示 + 关闭
    SetHint(_T("在左侧选择插件；页面内改动即时写入插件自身配置。"));
    ::CreateWindowEx(0, _T("BUTTON"), _T("关闭"),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(470), Theme::S(356), Theme::S(76), Theme::S(24),
                     m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_PP_CLOSE),
                     _Module.GetResourceInstance(), NULL);

    ApplyListTheme();
    Populate();
    return TRUE;
}

// 从 GetConfigPages 填充列表并预选（m_initialName 或第一个）
void CPluginPageDlg::Populate()
{
    m_updating = true;
    m_names.clear();
    std::vector<CString> displays;
    CPluginHost::Get().GetConfigPages(m_names, displays);
    m_list.DeleteAllItems();
    for (size_t i = 0; i < m_names.size(); ++i)
    {
        int row = m_list.InsertItem((int)i, displays[i]);
        m_list.SetItemData(row, (DWORD_PTR)i);
    }
    m_updating = false;

    int preselect = 0;
    if (!m_initialName.IsEmpty())
        for (size_t i = 0; i < m_names.size(); ++i)
            if (m_names[i] == m_initialName)
            {
                preselect = (int)i;
                break;
            }
    if (m_names.empty())
    {
        m_currentRow = -1;
        SetHint(_T("没有提供内嵌配置页的插件（PCF_PAGE）。"));
        return;
    }
    m_list.SetItemState(preselect, LVIS_SELECTED, LVIS_SELECTED);
    ShowPage(preselect);
}

// 在容器里创建指定插件的配置页：销毁旧容器（旧页子控件随之销毁）→ 重建
// 容器 → 调插件 CreateConfigPage。页面生命周期随容器，宿主不额外清理。
void CPluginPageDlg::ShowPage(int row)
{
    if (row < 0 || row >= (int)m_names.size() || row == m_currentRow)
        return;
    if (m_pane.m_hWnd)
        m_pane.DestroyWindow();
    CRect rcPane(Theme::S(176), Theme::S(14),
                 Theme::S(546), Theme::S(314));
    if (!m_pane.CreatePane(m_hWnd, rcPane))
    {
        m_currentRow = -1;
        SetHint(_T("无法创建页面容器。"));
        return;
    }
    m_currentRow = row;

    CString name = m_names[row];
    wchar_t titleBuf[128] = { 0 };
    m_list.GetItemText(row, 0, titleBuf, 128);
    const CString title = titleBuf;
    if (!CPluginHost::Get().CreateConfigPage(name, m_pane.m_hWnd))
    {
        SetHint(_T("插件 ") + title + _T(" 配置页创建失败（CreateConfigPage 返回 FALSE）。"));
        return;
    }
    CString hint;
    hint.Format(_T("正在配置：%s —— 页面内改动即时生效，插件自行写回自身 ini。"),
                (LPCTSTR)title);
    SetHint(hint);
}

void CPluginPageDlg::SetHint(const CString& s)
{
    m_hint = s;
    HWND h = ::GetDlgItem(m_hWnd, IDC_PP_HINT);
    if (h != NULL)
        ::SetWindowText(h, s);
    else if (m_hWnd)   // 首次：创建提示控件（坐标与其它控件同批）
    {
        ::CreateWindowEx(0, _T("STATIC"), s,
                         WS_CHILD | WS_VISIBLE | SS_LEFT,
                         Theme::S(14), Theme::S(322),
                         Theme::S(440), Theme::S(64), m_hWnd,
                         reinterpret_cast<HMENU>((UINT_PTR)IDC_PP_HINT),
                         _Module.GetResourceInstance(), NULL);
    }
}

// 左侧选中变化 → 重建右侧页面
LRESULT CPluginPageDlg::OnItemChanged(int /*idCtrl*/, LPNMHDR pnmh,
                                      BOOL& /*bHandled*/)
{
    if (m_updating)
        return 0;
    const NMLISTVIEW* pnmv = (const NMLISTVIEW*)pnmh;
    if ((pnmv->uChanged & LVIF_STATE) == 0)
        return 0;
    if ((pnmv->uNewState & LVIS_SELECTED) == 0)
        return 0;   // 只看选中事件
    int row = m_list.GetNextItem(-1, LVNI_SELECTED);
    if (row >= 0)
        ShowPage(row);
    return 0;
}

void CPluginPageDlg::OnClose()
{
    if (m_pane.m_hWnd)
        m_pane.DestroyWindow();   // 页子控件随之销毁
    EndDialog(IDOK);
}

LRESULT CPluginPageDlg::OnCloseCmd(WORD /*wNotifyCode*/, WORD /*wID*/,
                                   HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    OnClose();
    return 0;
}

BOOL CPluginPageDlg::OnEraseBkgnd(CDCHandle dc) { return m_skin.OnEraseBkgnd(dc); }

LRESULT CPluginPageDlg::OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM /*lParam*/,
                                   BOOL& /*bHandled*/)
{
    return m_skin.OnCtlColor(uMsg, wParam);
}

LRESULT CPluginPageDlg::OnThemeChanged(UINT /*uMsg*/, WPARAM /*wParam*/,
                                       LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    m_skin.RefreshTheme();
    m_pane.RefreshTheme();
    ApplyListTheme();
    // 插件页在 CreateConfigPage 时按值拷贝主题板到自身的全局状态，仅刷新
    // m_skin/m_pane 不会更新插件内部子控件配色；重建当前页使其重新拷贝已更新
    // 的 Theme::Get()，避免「首开未跟随主题、切插件再切回才生效」。
    if (m_currentRow >= 0 && m_currentRow < (int)m_names.size())
    {
        int row = m_currentRow;
        m_currentRow = -1;   // 解除 SameRow 早退，强制重建
        ShowPage(row);
    }
    RedrawWindow(NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    return 0;
}

void CPluginPageDlg::ApplyListTheme()
{
    Theme::ApplyListColors(m_list);
}
