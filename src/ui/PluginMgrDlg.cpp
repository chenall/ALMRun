// PluginMgrDlg.cpp - 插件管理实现
#include "stdafx.h"
#include "PluginMgrDlg.h"
#include "PluginHost.h"
#include "Theme.h"

// 能力位 → 简短文本（供列表「类型」列）
static CString KindsText(DWORD kinds)
{
    CString s;
    if (kinds & ALMRUN_PCF_CONFIG)   s += _T("配置 ");
    if (kinds & ALMRUN_PCF_GESTURE)  s += _T("手势 ");
    if (kinds & ALMRUN_PCF_COMMANDS) s += _T("命令 ");
    if (kinds & ALMRUN_PCF_QUERY)    s += _T("查询 ");
    if (kinds & ALMRUN_PCF_PAGE)     s += _T("设置页 ");
    s.TrimRight();
    return s.IsEmpty() ? CString(_T("—")) : s;
}

// 状态列文本（插件管理）：启用/加载/版本信息。s 为宿主状态表快照。
// 加载成功且插件声明自身产品版本（pluginVer>0）时以 "已加载 v%u" 呈现。
static CString StatusText(const CPluginStatus& s)
{
    if (!s.enabled)
        return CString(_T("已禁用"));
    if (s.loaded)
    {
        if (s.pluginVer > 0)
        {
            CString t;
            t.Format(_T("已加载 v%u"), s.pluginVer);
            return t;
        }
        return CString(_T("已加载"));
    }
    if (!s.error.IsEmpty())
        return s.error;
    return CString(_T("未加载"));
}

BOOL CPluginMgrDlg::OnInitDialog(HWND /*wndFocus*/, LPARAM /*lInitParam*/)
{
    m_skin.EnableAcrylicFor(m_hWnd);
    m_skin.BeginDpi(m_hWnd);

    ::SetWindowPos(m_hWnd, NULL, 0, 0, Theme::S(460), Theme::S(480),
                   SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CenterWindow();

    // 状态列表（带复选框 = 启用位）
    CRect rcList(Theme::S(16), Theme::S(14), Theme::S(444), Theme::S(252));
    m_list.Create(m_hWnd, rcList, NULL,
                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT |
                  LVS_SINGLESEL | LVS_NOSORTHEADER | LVS_SHOWSELALWAYS,
                  WS_EX_CLIENTEDGE, IDC_PM_LIST);
    m_list.SetExtendedListViewStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT |
                                    LVS_EX_DOUBLEBUFFER);

    // 列：启用(复选框窄列) | 插件(显示名) | 目录 | 类型 | 状态/错误(剩余)
    const int total = rcList.Width();
    m_list.InsertColumn(0, _T(""), LVCFMT_LEFT, Theme::S(30), 0);
    m_list.InsertColumn(1, _T("插件"), LVCFMT_LEFT, Theme::S(90), 1);
    m_list.InsertColumn(2, _T("目录"), LVCFMT_LEFT, Theme::S(96), 2);
    m_list.InsertColumn(3, _T("类型"), LVCFMT_LEFT, Theme::S(122), 3);
    m_list.InsertColumn(4, _T("状态"), LVCFMT_LEFT,
                        total - Theme::S(30 + 90 + 96 + 122) - Theme::S(4), 4);

    ApplyListTheme();
    Populate();

    // 底部说明 + 按钮
    ::CreateWindowEx(0, _T("STATIC"),
        _T("勾选/取消 = 启用/禁用插件（写 ALMRun.ini [plugins]，关闭本窗口或「立即重载」即生效）\n")
        _T("宿主持续监听 plugins 目录：增删插件或替换 <目录>\\<目录>.dll 约 3 秒内自动重载"),
        WS_CHILD | WS_VISIBLE | SS_LEFT, Theme::S(16), Theme::S(264),
        Theme::S(330), Theme::S(96), m_hWnd,
        reinterpret_cast<HMENU>((UINT_PTR)IDC_PM_HINT),
        _Module.GetResourceInstance(), NULL);
    ::CreateWindowEx(0, _T("BUTTON"), _T("立即重载"),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(290), Theme::S(400), Theme::S(70), Theme::S(24), m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_PM_RELOAD),
                     _Module.GetResourceInstance(), NULL);
    ::CreateWindowEx(0, _T("BUTTON"), _T("关闭"),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(374), Theme::S(400), Theme::S(70), Theme::S(24), m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_PM_CLOSE),
                     _Module.GetResourceInstance(), NULL);

    return TRUE;
}

// 从宿主状态表填充：状态列文字规则 —
//   禁用：  "已禁用"（enabled=false）
//   启用+载: "已加载"（可再附能力）
//   启用+败: 显示失败原因（红色无特殊处理，文本含原因即可）
void CPluginMgrDlg::Populate()
{
    m_updating = true;
    m_list.DeleteAllItems();
    const std::vector<CPluginStatus>& st = CPluginHost::Get().GetStatus();
    for (size_t i = 0; i < st.size(); ++i)
    {
        const CPluginStatus& s = st[i];
        CString title = s.displayName.IsEmpty() ? s.name : s.displayName;
        int row = m_list.InsertItem((int)i, _T(""));   // col0=复选框,不填文字
        m_list.SetItemText(row, 1, title);             // col1=插件显示名
        m_list.SetItemText(row, 2, s.name);            // col2=目录名
        m_list.SetItemText(row, 3, KindsText(s.kinds));
        m_list.SetItemText(row, 4, StatusText(s));
        // 复选框状态：勾选 = 启用
        m_list.SetCheckState(row, s.enabled ? TRUE : FALSE);
        m_list.SetItemData(row, (DWORD_PTR)i);   // 对应状态表下标
    }
    if (CPluginHost::Get().SafeMode())
    {
        int row = m_list.InsertItem((int)st.size(), _T(""));
        m_list.SetItemText(row, 1, _T("(安全模式)"));
        m_list.SetItemText(row, 2, _T("-safe-mode"));
        m_list.SetItemText(row, 4, _T("插件加载已跳过"));
        m_list.SetCheckState(row, FALSE);
    }
    m_updating = false;
}

// 勾选变化：写 ALMRun.ini [plugins] 启用位（不即时装卸，等重载）
LRESULT CPluginMgrDlg::OnItemChanged(int /*idCtrl*/, LPNMHDR pnmh,
                                     BOOL& /*bHandled*/)
{
    if (m_updating)
        return 0;
    const NMLISTVIEW* pnmv = (const NMLISTVIEW*)pnmh;
    if ((pnmv->uChanged & LVIF_STATE) == 0)
        return 0;
    if ((pnmv->uNewState & LVIS_STATEIMAGEMASK) ==
        (pnmv->uOldState & LVIS_STATEIMAGEMASK))
        return 0;
    const std::vector<CPluginStatus>& st = CPluginHost::Get().GetStatus();
    size_t idx = (size_t)m_list.GetItemData(pnmv->iItem);
    if (idx >= st.size())
        return 0;
    bool enabled = m_list.GetCheckState(pnmv->iItem) != FALSE;
    CPluginHost::Get().SetPluginEnabled(st[idx].name, enabled);
    // 状态列同步（已禁用 → 已加载等即时文案；启用尚未重载的插件提示动作）
    CString txt;
    if (!enabled)
        txt = _T("已禁用");
    else if (st[idx].loaded)
    {
        if (st[idx].pluginVer > 0)
            txt.Format(_T("已加载 v%u"), st[idx].pluginVer);
        else
            txt = _T("已加载");
    }
    else
        txt = _T("未加载（点「立即重载」生效）");
    m_list.SetItemText(pnmv->iItem, 4, txt);
    return 0;
}

// 立即重载：启用位有变更才实际 UnloadAll+LoadAll（m_pluginConfigDirty 控制）。
// 传 NULL：沿用宿主启动时保存的主窗口句柄（m_hMainWnd），勿把本对话框当主窗口。
void CPluginMgrDlg::ReloadPlugins()
{
    if (CPluginHost::Get().ReloadIfDirty(NULL))
    {
        m_reloaded = true;
        Populate();
    }
}

LRESULT CPluginMgrDlg::OnReloadCmd(WORD /*wNotifyCode*/, WORD /*wID*/,
                                   HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    ReloadPlugins();
    return 0;
}

void CPluginMgrDlg::OnClose()
{
    ReloadPlugins();   // 有改动先应用（重载成功后调用方不再 ApplyAll）
    EndDialog(IDOK);
}

LRESULT CPluginMgrDlg::OnCloseCmd(WORD /*wNotifyCode*/, WORD /*wID*/,
                                  HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    OnClose();
    return 0;
}

BOOL CPluginMgrDlg::OnEraseBkgnd(CDCHandle dc) { return m_skin.OnEraseBkgnd(dc); }

LRESULT CPluginMgrDlg::OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM /*lParam*/,
                                  BOOL& /*bHandled*/)
{
    return m_skin.OnCtlColor(uMsg, wParam);
}

LRESULT CPluginMgrDlg::OnThemeChanged(UINT /*uMsg*/, WPARAM /*wParam*/,
                                      LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    m_skin.RefreshTheme();
    ApplyListTheme();
    RedrawWindow(NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    return 0;
}

void CPluginMgrDlg::ApplyListTheme()
{
    Theme::ApplyListColors(m_list);
}
