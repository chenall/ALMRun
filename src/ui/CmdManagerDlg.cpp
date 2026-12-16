// CmdManagerDlg.cpp - 命令管理器实现（原版经典样式）
// 大重构：编辑缓冲 + items/final_items 视图切换 + 保存按钮 + 关闭提示 + 拖放排序
#include "stdafx.h"
#include "CmdManagerDlg.h"
#include "AddCmdDlg.h"
#include "IniUtil.h"
#include "SystemServices.h"
#include "LegacyCompat.h"
#include "GestureSeq.h"    // GestureToArrows（手势列显示）

#include <shlobj.h>
#include <set>

namespace
{
// 行为标识：解析命令路径前缀，生成可读标识串（?唯一进程 *强制管理员 >管理员 @隐藏 +强制参数）
CString GetBehaviorFlags(const CString& path)
{
    SystemServices::CmdModifier mod;
    SystemServices::ParsePrefix(path, mod);
    CString s;
    if (mod.isSingleProc) s += _T("?");
    if (mod.forceAdmin)   s += _T("*");
    if (mod.runAsAdmin)   s += _T(">");
    if (mod.hideWindow)   s += _T("@");
    if (mod.forceArgs)    s += _T("+");
    return s;
}
// 添加▾ 小三角弹出的菜单命令
enum { IDM_CMGR_ADDDIR = 0x4201, IDM_CMGR_IMPORT = 0x4202 };
}

// 目录规则读取走 SQLite（items kind=1），见 ReloadList
// 简单路径校验：解析前缀后判断可执行文件/目录/URL 是否存在
bool CCmdManagerDlg::CheckPathValid(const CString& path) const
{
    if (path.IsEmpty())
        return false;

    // 脚本/内建命令（--LUA / 内置按键）
    if (path.Left(5).CompareNoCase(_T("--LUA")) == 0)
        return true;
    if (path.Left(7).CompareNoCase(_T("http://")) == 0 ||
        path.Left(8).CompareNoCase(_T("https://")) == 0 ||
        path.Left(7).CompareNoCase(_T("mailto:")) == 0)
        return true;

    // 解析前缀 @ > + 等
    SystemServices::CmdModifier mod;
    CString p = SystemServices::ParsePrefix(path, mod);
    if (p.IsEmpty())
        return false;

    // 展开内置变量和环境变量
    CString exp = SystemServices::ExpandEnv(p);
    if (exp.IsEmpty())
        return false;

    // 特殊前缀（::: 系统位置等）无法简单判断，视为有效
    if (exp[0] == _T(':'))
        return true;

    DWORD attr = ::GetFileAttributes(exp);
    if (attr != INVALID_FILE_ATTRIBUTES)
        return true;   // 文件/目录存在

    // 尝试按 PATH 查找（可执行文件）
    TCHAR buf[MAX_PATH] = { 0 };
    CString cmdName = exp;
    if (::SearchPath(NULL, cmdName, _T(".exe"), MAX_PATH, buf, NULL) > 0)
        return true;

    // 带参数形式 "cmd /k xxx"：取第一部分
    int sp = exp.Find(_T(' '));
    if (sp > 0)
    {
        CString first = exp.Left(sp);
        DWORD attr2 = ::GetFileAttributes(first);
        if (attr2 != INVALID_FILE_ATTRIBUTES)
            return true;
        if (::SearchPath(NULL, first, _T(".exe"), MAX_PATH, buf, NULL) > 0)
            return true;
    }
    return false;
}

BOOL CCmdManagerDlg::OnInitDialog(HWND /*wndFocus*/, LPARAM /*lInitParam*/)
{
    // 深色换肤 + DPI（必须在创建代码控件之前调用）
    m_skin.EnableAcrylicFor(m_hWnd);
    m_skin.BeginDpi(m_hWnd);

    // 图标
    HICON hIcon = ::LoadIcon(_Module.GetResourceInstance(),
                             MAKEINTRESOURCE(IDI_MAIN_ICON));
    if (hIcon)
        ::SendMessage(m_hWnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);

    // 编辑缓冲：打开时拷贝 items（DB 镜像），所有编辑操作改这里，"保存"才写库
    m_editItems = m_mgr.GetAll();

    // 工具栏控件（按钮/视图下拉/过滤框）由 resource.rc 的 IDD_CMDMANAGER 模板统一创建；
    // 布局由 LayoutControls() 动态定位（窗口可调整大小，随 DPI/尺寸缩放）

    // 搜索过滤框（rc 模板创建）
    m_filter.Attach(GetDlgItem(IDC_CMD_FILTER));
    if (m_filter.m_hWnd)
        m_filter.ModifyStyleEx(0, WS_EX_CLIENTEDGE);      // 凹陷边框
    // 过滤框字体：微软雅黑偏大（与主界面搜索框一致，避免偏小）
    m_fontFilter.CreateFont(-Theme::S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                            FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH, _T("Microsoft YaHei"));
    m_filter.SetFont(m_fontFilter);

    m_list.Attach(GetDlgItem(IDC_CMDLIST));

    // 列表：5 列，对齐原版；支持 Ctrl/Shift 多选
    m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES |
                                    LVS_EX_DOUBLEBUFFER);   // 双缓冲，减少重绘闪烁
    m_list.ModifyStyle(LVS_SINGLESEL, LVS_EXTENDEDSEL);   // 移除单选、启用 Ctrl/Shift 多选
    LVCOLUMN col = { 0 };
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    struct { LPCTSTR text; int w; } cols[CMGR_COL_MAX] = {
        { _T("快捷命令"), 150 },
        { _T("命令行"), 260 },
        { _T("热键/包含"), 110 },
        { _T("手势"), 70 },
        { _T("备注/排除"), 130 },
        { _T("行为"), 70 },
        { _T("ID"), 40 },
    };
    for (int i = 0; i < CMGR_COL_MAX; ++i)
    {
        col.pszText = (LPTSTR)cols[i].text;
        col.cx = cols[i].w;
        m_list.InsertColumn(i, &col);
    }

    ApplyListTheme();   // 列表/列头配色跟随主题
    SetWindowText(GetViewTitle());
    ReloadList();
    LayoutControls();
    ::DragAcceptFiles(m_hWnd, TRUE);
    RefreshToolbar();   // 初始化按钮启用状态

    // 默认居中显示（按工作区）
    CRect rc;
    GetWindowRect(&rc);
    CRect rcWork;
    ::SystemParametersInfo(SPI_GETWORKAREA, 0, &rcWork, 0);
    int cx = rc.Width(), cy = rc.Height();
    int x = rcWork.left + (rcWork.Width() - cx) / 2;
    int y = rcWork.top + (rcWork.Height() - cy) / 2;
    ::SetWindowPos(m_hWnd, NULL, x, y, 0, 0,
                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    return TRUE;
}

// 随窗口大小调整：工具栏（单行）+ 列表均按像素精确定位
void CCmdManagerDlg::LayoutControls()
{
    CRect rc;
    GetClientRect(&rc);
    int cx = rc.Width();
    int cy = rc.Height();
    if (cx < 10 || cy < 10)
        return;

    const int tbH = Theme::S(30);      // 工具栏行高
    const int btnH = Theme::S(24);     // 按钮高度
    const int btnY = (tbH - btnH) / 2;
    const int gap  = Theme::S(5);      // 控件间距

    int x = Theme::S(8);
    // 测量按钮文字宽度（雅黑 12，与 OnDrawItem 一致）→ 带文字按钮宽度自适应
    HDC hdcBtn = ::GetDC(m_hWnd);
    HFONT fBtnText = ::CreateFont(-Theme::S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                                  FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  DEFAULT_PITCH, _T("Microsoft YaHei"));
    HFONT hOldBtnFont = (HFONT)::SelectObject(hdcBtn, fBtnText);
    auto textW = [&](UINT id) -> int
    {
        HWND h = GetDlgItem(id);
        int len = h ? ::GetWindowTextLength(h) : 0;
        if (len <= 0)
            return 0;
        CString s;
        ::GetWindowText(h, s.GetBuffer(len + 1), len + 1);
        s.ReleaseBuffer();
        SIZE sz = { 0, 0 };
        ::GetTextExtentPoint32(hdcBtn, s, s.GetLength(), &sz);
        return sz.cx;
    };
    // 视图切换按钮（点击切换 原始命令 <-> 全部命令，标签中文）
    HWND hViewBtn = GetDlgItem(IDC_CMD_VIEWFINAL);
    if (hViewBtn)
    {
        int vw = textW(IDC_CMD_VIEWFINAL) + Theme::S(16);
        ::SetWindowPos(hViewBtn, NULL, x, btnY, vw, btnH,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        x += vw + gap;
    }
    // 保存
    HWND hSave = GetDlgItem(IDC_CMD_SAVE);
    if (hSave)
    {
        int w = Theme::S(34) + textW(IDC_CMD_SAVE) + Theme::S(8);
        ::SetWindowPos(hSave, NULL, x, btnY, w, btnH,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        x += w + gap;
    }
    // 添加（主）+ ▾ 小三角（紧贴成拆分按钮）
    HWND hAdd = GetDlgItem(IDC_CMD_ADD);
    HWND hAddMenu = GetDlgItem(IDC_CMD_ADDMENU);
    if (hAdd && hAddMenu)
    {
        int wMain = Theme::S(34) + textW(IDC_CMD_ADD) + Theme::S(8), wTri = Theme::S(20);
        ::SetWindowPos(hAdd, NULL, x, btnY, wMain, btnH,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        ::SetWindowPos(hAddMenu, NULL, x + wMain, btnY, wTri, btnH,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        x += wMain + wTri + gap;
    }
    // 编辑 / 删除 / 校验 / 导入
    static const UINT ids[] = {
        IDC_CMD_EDIT, IDC_CMD_DEL, IDC_CMD_CHECK, IDC_CMD_EXPORT
    };
    for (int i = 0; i < 4; ++i)
    {
        HWND h = GetDlgItem(ids[i]);
        if (h)
        {
            int w = Theme::S(34) + textW(ids[i]) + Theme::S(8);
            ::SetWindowPos(h, NULL, x, btnY, w, btnH,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            x += w + gap;
        }
    }
    // 上移 / 下移（纯图标，窄按钮）
    static const UINT ids2[] = { IDC_CMD_UP, IDC_CMD_DOWN };
    for (int i = 0; i < 2; ++i)
    {
        HWND h = GetDlgItem(ids2[i]);
        if (h)
        {
            int w = Theme::S(30);
            ::SetWindowPos(h, NULL, x, btnY, w, btnH,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            x += w + gap;
        }
    }
    // 搜索框：剩余宽度
    HWND hFilter = m_filter.m_hWnd;
    if (hFilter)
    {
        int fw = cx - x - Theme::S(8);
        if (fw < Theme::S(80)) fw = Theme::S(80);
        ::SetWindowPos(hFilter, NULL, x, btnY, fw, btnH,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    }
    // 列表铺满剩余
    if (m_list.m_hWnd)
    {
        m_list.SetWindowPos(NULL, 0, tbH, cx, cy - tbH,
                            SWP_NOZORDER | SWP_NOACTIVATE);
    }
    // 释放文字测量 GDI 资源
    ::SelectObject(hdcBtn, hOldBtnFont);
    ::DeleteObject(fBtnText);
    ::ReleaseDC(m_hWnd, hdcBtn);
}

LRESULT CCmdManagerDlg::OnSize(UINT /*uMsg*/, WPARAM /*wParam*/,
                               LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    LayoutControls();
    return 0;
}

LRESULT CCmdManagerDlg::OnGetMinMaxInfo(UINT /*uMsg*/, WPARAM /*wParam*/,
                                        LPARAM lParam, BOOL& /*bHandled*/)
{
    LPMINMAXINFO lpMMI = (LPMINMAXINFO)lParam;
    if (lpMMI)
    {
        lpMMI->ptMinTrackSize.x = 700;
        lpMMI->ptMinTrackSize.y = 310;
    }
    return 0;
}

CString CCmdManagerDlg::GetViewTitle() const
{
    CString t = _T("ALMRun 命令管理器");
    if (m_viewFinal)
        t += _T(" - 运行时命令(只读)");
    else
        t += _T(" - 原始命令");
    return t;
}

// 拉取 final_items 快照（只读视图数据源）
void CCmdManagerDlg::ReloadFinalView()
{
    m_finalView.clear();
    m_finalIds.clear();
    m_finalKinds.clear();
    m_mgr.GetFinalItems(m_finalView, m_finalIds, m_finalKinds);
}

// 切换视图：false=items(可编辑) true=final_items(只读)
void CCmdManagerDlg::SetViewMode(bool finalView)
{
    if (m_viewFinal == finalView)
        return;
    m_viewFinal = finalView;
    if (m_viewFinal)
        ReloadFinalView();
    SetWindowText(GetViewTitle());
    // 切换按钮标签：中文（原始命令 / 全部命令）
    ::SetWindowText(GetDlgItem(IDC_CMD_VIEWFINAL),
                    m_viewFinal ? _T("原始命令") : _T("全部命令"));
    LayoutControls();   // 按钮宽度随标签自适应
    ReloadList();
    RefreshToolbar();
    m_list.Invalidate(FALSE);
}

LRESULT CCmdManagerDlg::OnViewChange(WORD /*wNotifyCode*/, WORD /*wID*/,
                                     HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    SetViewMode(!m_viewFinal);   // 点击切换：原始命令 <-> 全部命令
    return 0;
}

// 插入一条命令行到列表（过滤/名称回退/可选来源前缀 + 5 列文本）；返回行号或 -1（被过滤）
int CCmdManagerDlg::InsertCommandRow(const CCommand& c, const CString& filterUp,
                                     const CString& dispId, bool showSourcePrefix)
{
    // 过滤（名称 + 命令行 + 描述）
    if (!filterUp.IsEmpty())
    {
        CString hay = c.name + _T(" ") + c.GetCmdLine() + _T(" ") + c.desc;
        hay.MakeUpper();
        if (hay.Find(filterUp) < 0)
            return -1;
    }
    // 名称：空则回退到文件名
    CString displayName = c.name;
    if (displayName.IsEmpty() && !c.path.IsEmpty())
    {
        int pos = c.path.ReverseFind(_T('\\'));
        displayName = (pos >= 0) ? c.path.Mid(pos + 1) : c.path;
    }
    // 来源前缀（final_items 视图：扫描 [D] / Lua [L] / 外置插件 [P]）
    if (showSourcePrefix)
    {
        if (c.fromExtPlugin)
            displayName = _T("[P] ") + displayName;   // 先于 autoScan 判定（插件命令 autoScan=true）
        else if (c.autoScan)
            displayName = _T("[D] ") + displayName;
        if (c.fromLua)
            displayName = _T("[L] ") + displayName;
    }
    int n = m_list.InsertItem((int)m_list.GetItemCount(), displayName);
    m_list.SetItemText(n, CMGR_COL_CMD, c.GetCmdLine());
    m_list.SetItemText(n, CMGR_COL_KEY, c.hotkey);
    m_list.SetItemText(n, CMGR_COL_GESTURE, GestureToArrows(c.gesture));
    m_list.SetItemText(n, CMGR_COL_DESC, c.desc);
    m_list.SetItemText(n, CMGR_COL_BEHAVIOR, GetBehaviorFlags(c.path));
    m_list.SetItemText(n, CMGR_COL_ID, dispId);
    return n;
}

// 加载命令 + 目录规则到列表（items 可编辑 / final_items 只读）
void CCmdManagerDlg::ReloadList()
{
    if (m_loading)
        return;
    m_loading = true;
    m_list.DeleteAllItems();
    m_rowToIdx.clear();
    m_rows.clear();
    m_invalid.clear();

    CString filter;
    if (m_filter.m_hWnd)
        m_filter.GetWindowText(filter);
    filter.Trim();
    CString filterUp = filter;
    filterUp.MakeUpper();

    if (m_viewFinal)
    {
        // ---- final_items 视图（只读）：命令管理器不做修改 ----
        for (size_t i = 0; i < m_finalView.size(); ++i)
        {
            const CCommand& c = m_finalView[i];
            CString id;
            if (i < m_finalIds.size())
                id.Format(_T("%lld"), m_finalIds[i]);
            int n = InsertCommandRow(c, filterUp, id, true);
            if (n < 0)
                continue;
            RowData rd;
            rd.cmdIdx = (int)i;
            rd.path = c.path;
            m_rows.push_back(rd);
            m_invalid.push_back(false);
            m_rowToIdx.push_back((int)i);
            m_list.SetItemData(n, (DWORD_PTR)(m_rows.size() - 1));
        }
        DbgLog(_T("[CMGR] reload(final): %d shown\n"),
               (int)m_list.GetItemCount());
        m_loading = false;
        return;
    }

    // ---- items 视图（可编辑缓冲 m_editItems）----
    // 1) 用户命令
    for (size_t i = 0; i < m_editItems.size(); ++i)
    {
        const CCommand& c = m_editItems[i];
        if (c.autoScan)
            continue;   // 不展示自动扫描生成的命令（只保留用户命令）
        CString id;
        id.Format(_T("%lld"), c.dbId);   // 固定 items.id
        int n = InsertCommandRow(c, filterUp, id, false);
        if (n < 0)
            continue;
        RowData rd;
        rd.cmdIdx = (int)i;
        rd.path = c.path;
        m_rows.push_back(rd);
        m_invalid.push_back(false);
        m_rowToIdx.push_back((int)i);
        m_list.SetItemData(n, (DWORD_PTR)(m_rows.size() - 1));
    }

    // 2) 自动扫描目录规则（[dirs/N] 段，负 ID）
    int dirCount = 0;
    std::vector<int> dSecs, dSubs;
    std::vector<CString> dPaths, dIncs, dExcs;
    m_mgr.LoadDirs(dirCount, dSecs, dPaths, dIncs, dExcs, dSubs);
    for (int d = 0; d < dirCount; ++d)
    {
        CString path = dPaths[d];
        if (!filterUp.IsEmpty())
        {
            CString hay = path + _T(" ") + dIncs[d] + _T(" ") + dExcs[d];
            hay.MakeUpper();
            if (hay.Find(filterUp) < 0)
                continue;
        }
        // * 前缀=启用"监测变化"：路径去前缀显示，监测状态显示在行为列
        CString dispPath = path, behavior;
        if (!dispPath.IsEmpty() && dispPath[0] == _T('*'))
        {
            dispPath = dispPath.Mid(1);
            behavior = _T("监测");
        }
        int n = m_list.InsertItem((int)m_list.GetItemCount(),
                                  _T("@自动扫描目录@"));
        m_list.SetItemText(n, CMGR_COL_CMD, dispPath);
        m_list.SetItemText(n, CMGR_COL_KEY, dIncs[d]);
        m_list.SetItemText(n, CMGR_COL_GESTURE, _T(""));   // 目录规则无手势
        m_list.SetItemText(n, CMGR_COL_DESC, dExcs[d]);
        m_list.SetItemText(n, CMGR_COL_BEHAVIOR, behavior);
        CString id; id.Format(_T("%d"), -(d + 1));
        m_list.SetItemText(n, CMGR_COL_ID, id);

        RowData rd;
        rd.cmdIdx = -1;
        rd.dirId = -(d + 1);
        rd.dirSection = dSecs[d];
        rd.isDir = true;
        rd.sub = dSubs[d];
        rd.path = path;
        m_rows.push_back(rd);
        m_invalid.push_back(false);
        m_rowToIdx.push_back(-1);
        m_list.SetItemData(n, (DWORD_PTR)(m_rows.size() - 1));
    }
    DbgLog(_T("[CMGR] reload(items): %d items shown\n"),
           (int)m_list.GetItemCount());
    m_loading = false;
}

int CCmdManagerDlg::GetSelectedIndex() const
{
    int n = m_list.GetNextItem(-1, LVNI_SELECTED);
    if (n < 0)
        return -1;
    DWORD_PTR data = m_list.GetItemData(n);
    if (data >= m_rows.size())
        return -1;
    return m_rows[data].cmdIdx;
}

// 保存编辑缓冲到 DB；返回是否允许关闭（取消则不关闭）
bool CCmdManagerDlg::SaveIfModified()
{
    if (!m_dirty)
        return true;
    int r = ::MessageBox(m_hWnd,
        _T("命令有未保存的修改，是否保存？"), _T("ALMRun"),
        MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON1);
    if (r == IDCANCEL)
        return false;   // 留在对话框
    if (r == IDYES)
    {
        if (m_mgr.SaveItems(m_editItems))
        {
            m_editItems = m_mgr.GetAll();   // 同步新分配的固定 id
            m_dirty = false;
        }
        else
        {
            ::MessageBox(m_hWnd, _T("保存失败，请检查 config 目录权限。"),
                         _T("ALMRun"), MB_ICONERROR);
            return false;
        }
    }
    // IDNO：放弃修改
    return true;
}

void CCmdManagerDlg::EditCommand(int idx)
{
    if (m_viewFinal || idx < 0)
        return;
    if (idx >= (int)m_editItems.size())
        return;
    CAddCmdDlg dlg;
    dlg.SetCommand(m_editItems[idx]);
    if (dlg.DoModal() == IDOK)
    {
        CCommand nc = dlg.GetCommand();
        nc.dbId = m_editItems[idx].dbId;      // 保留固定 id
        nc.sortId = m_editItems[idx].sortId;  // 编辑不改变排序
        m_editItems[idx] = nc;
        m_dirty = true;
        ReloadList();
    }
}

void CCmdManagerDlg::RefreshItem(int /*row*/)
{
    ReloadList();
}

// 添加命令（追加到编辑缓冲，保存时落库）
LRESULT CCmdManagerDlg::OnAdd(WORD /*wNotifyCode*/, WORD /*wID*/,
                              HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    if (m_viewFinal)
        return 0;
    CAddCmdDlg dlg;
    if (dlg.DoModal() == IDOK)
    {
        CCommand nc = dlg.GetCommand();
        // 对齐原版 DuplicateCMD：重名/热键重复检查（含 Lua 命令）
        std::vector<CCommand> all = m_editItems;
        std::vector<CCommand> lua;
        m_mgr.GetLuaCommands(lua);
        all.insert(all.end(), lua.begin(), lua.end());
        CString err = CCommandManager::CheckAddConflict(all, nc, m_dupCmd);
        if (!err.IsEmpty())
        {
            MessageBox(err, _T("添加命令"), MB_OK | MB_ICONWARNING);
            return 0;
        }
        nc.dbId = -1;                              // 新命令，保存时分配固定 id
        nc.sortId = CCommandManager::NextSortId(m_editItems);
        m_editItems.push_back(nc);
        m_dirty = true;
        ReloadList();
        // 选中新项
        for (int n = 0; n < m_list.GetItemCount(); ++n)
        {
            DWORD_PTR data = m_list.GetItemData(n);
            if (data < m_rows.size() &&
                m_rows[data].cmdIdx == (int)m_editItems.size() - 1)
            {
                m_list.SetItemState(n, LVIS_SELECTED | LVIS_FOCUSED,
                                    LVIS_SELECTED | LVIS_FOCUSED);
                break;
            }
        }
        RefreshToolbar();
    }
    return 0;
}

// 添加▾ 小三角：弹出菜单（添加目录）
LRESULT CCmdManagerDlg::OnAddMenu(WORD /*wNotifyCode*/, WORD /*wID*/,
                                  HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    if (m_viewFinal)
        return 0;
    CMenu menu;
    menu.CreatePopupMenu();
    menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_CMGR_ADDDIR, _T("添加目录"));
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_CMGR_IMPORT, _T("导入..."));
    // 从按钮下方弹出
    CRect rc;
    if (::GetWindowRect(GetDlgItem(IDC_CMD_ADDMENU), &rc) == FALSE)
        ::GetCursorPos(&rc.TopLeft());
    POINT pt = { rc.left, rc.bottom };
    int cmd = menu.TrackPopupMenu(TPM_RETURNCMD | TPM_LEFTALIGN |
                                  TPM_TOPALIGN | TPM_NONOTIFY,
                                  pt.x, pt.y, m_hWnd);
    if (cmd == IDM_CMGR_IMPORT)
    {
        BOOL b = FALSE;
        return OnImport(0, 0, NULL, b);
    }
    if (cmd == IDM_CMGR_ADDDIR)
    {
        CDirDlg dlg;
        if (dlg.DoModal() == IDOK)
        {
            int sec = AppendDirRule(dlg.GetPath(), dlg.GetInclude(),
                                    dlg.GetExclude(), dlg.GetSub());
            if (sec < 0)
                ::MessageBox(m_hWnd,
                             _T("无法写入目录规则配置，请检查 config 目录权限。"),
                             _T("ALMRun"), MB_ICONERROR);
            ReloadList();
            RefreshToolbar();
        }
    }
    return 0;
}

LRESULT CCmdManagerDlg::OnEdit(WORD /*wNotifyCode*/, WORD /*wID*/,
                               HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    EditCommand(GetSelectedIndex());
    return 0;
}

LRESULT CCmdManagerDlg::OnDelete(WORD /*wNotifyCode*/, WORD /*wID*/,
                                 HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    if (m_viewFinal)
        return 0;
    // 多选批量删除：收集可删除的命令索引 + 目录规则段号（跳过只读命令）
    std::set<int> toDel;      // m_editItems 缓冲下标
    std::set<int> dirSecs;    // 目录规则段号
    for (const RowData* rd : GetSelectedRows())
    {
        if (rd->isDir)
        {
            dirSecs.insert(rd->dirSection);
            continue;
        }
        int idx = rd->cmdIdx;
        if (idx < 0 || idx >= (int)m_editItems.size())
            continue;
        if (IsReadOnlyCmd(m_editItems[idx]))
            continue;   // 只读命令跳过
        toDel.insert(idx);
    }
    int total = (int)toDel.size() + (int)dirSecs.size();
    if (total <= 0)
        return 0;
    CString msg;
    msg.Format(_T("确定删除选中的 %d 项？\n删除后不可恢复。"), total);
    if (::MessageBox(m_hWnd, msg, _T("删除"), MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;
    // 命令：从大到小删除，避免索引偏移（仅编辑缓冲，保存时落库）
    for (std::set<int>::reverse_iterator it = toDel.rbegin();
         it != toDel.rend(); ++it)
        m_editItems.erase(m_editItems.begin() + *it);
    // 目录规则段（独立即时落库）
    for (std::set<int>::const_iterator it = dirSecs.begin();
         it != dirSecs.end(); ++it)
        DeleteDirRule(*it);
    if (!toDel.empty() || !dirSecs.empty())
    {
        m_dirty = true;
        ReloadList();
        RefreshToolbar();
    }
    return 0;
}

// 校验：遍历命令，把无效命令标红并选中，统计数量（仅 items 视图）
LRESULT CCmdManagerDlg::OnCheck(WORD /*wNotifyCode*/, WORD /*wID*/,
                                HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    if (m_viewFinal)
        return 0;
    if (::MessageBox(m_hWnd,
        _T("检查所有命令的有效性？\n无效（路径不存在）的命令会被标记并统计。"),
        _T("校验命令"), MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;

    // 清除旧过滤与旧标记，全量加载后逐行校验
    if (m_filter.m_hWnd)
        m_filter.SetWindowText(_T(""));   // 触发 EN_CHANGE → ReloadList
    ReloadList();

    int invalid = 0;
    for (int n = 0; n < m_list.GetItemCount(); ++n)
    {
        DWORD_PTR data = m_list.GetItemData(n);
        if (data >= m_rows.size())
            continue;
        const RowData& rd = m_rows[data];
        if (rd.isDir || rd.cmdIdx < 0)
            continue;   // 目录规则行不校验
        if (rd.cmdIdx >= (int)m_editItems.size())
            continue;
        if (!CheckPathValid(rd.path))
        {
            m_invalid[data] = true;
            ++invalid;
        }
    }
    // 刷新绘制（应用校验标记）
    m_list.Invalidate(FALSE);

    CString msg;
    if (invalid)
        msg.Format(_T("发现 %d 条无效命令（已标红，可直接删除）。"), invalid);
    else
        msg = _T("校验完成，所有命令有效。");
    ::MessageBox(m_hWnd, msg, _T("校验结果"), MB_ICONINFORMATION | MB_OK);
    return 0;
}

// 导入命令文件：原版 [cmds/N] / ShortCutList.txt / 目录规则 [dirs/N] 一并导入
LRESULT CCmdManagerDlg::OnImport(WORD /*wNotifyCode*/, WORD /*wID*/,
                                 HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    if (m_viewFinal)
        return 0;
    TCHAR file[MAX_PATH] = { 0 };
    OPENFILENAME ofn = { sizeof(ofn) };
    ofn.hwndOwner = m_hWnd;
    ofn.lpstrFilter = _T("命令文件\0*.txt;*.ini\0所有文件\0*.*\0\0");
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = _T("txt");
    ofn.lpstrInitialDir = CCommandManager::GetConfigDir();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;  // 不改进程 CWD（否则 LuaEx 相对路径漂移）
    if (::GetOpenFileName(&ofn) == FALSE)
        return 0;

    // 自动判断格式：原版 [cmds/N] 段 或 ShortCutList.txt 管道格式，统一导入为正常命令
    std::vector<CCommand> imported;
    if (CLegacyConfig::IsLegacyCmdFile(ofn.lpstrFile))
        CLegacyConfig::LoadLegacyCmdsFromFile(ofn.lpstrFile, imported);
    else
        CLegacyConfig::LoadShortCutList(ofn.lpstrFile, imported);

    // 目录扫描规则（[dirs] 全局默认 + [dirs/N] 各条，与命令同文件导入）
    int dirCount = 0;
    std::vector<int> dSecs, dSubs;
    std::vector<CString> dPaths, dIncs, dExcs;
    CLegacyConfig::LoadDirRulesFromIni(ofn.lpstrFile, dirCount, dSecs,
                                       dPaths, dIncs, dExcs, dSubs);

    if (imported.empty() && dirCount <= 0)
    {
        ::MessageBox(m_hWnd, _T("未从文件导入任何命令或目录规则。"), _T("导入"),
                     MB_ICONINFORMATION | MB_OK);
        return 0;
    }

    int added = 0;
    for (size_t i = 0; i < imported.size(); ++i)
    {
        // 去重：路径相同且名称相同则跳过
        bool dup = false;
        for (size_t j = 0; j < m_editItems.size(); ++j)
        {
            if (m_editItems[j].path.CompareNoCase(imported[i].path) == 0 &&
                m_editItems[j].name.CompareNoCase(imported[i].name) == 0)
            { dup = true; break; }
        }
        if (!dup)
        {
            CCommand nc = imported[i];
            nc.autoScan = false;    // 统一为正常命令，不再区分来源
            nc.dbId = -1;           // 保存时分配
            nc.sortId = CCommandManager::NextSortId(m_editItems);
            m_editItems.push_back(nc);
            ++added;
        }
    }

    // 目录规则导入（去重：按 path 大小写不敏感比较；path 保留 '|' 多目录原样）
    int addedDirs = 0;
    if (dirCount > 0)
    {
        int existDirs = 0;
        std::vector<int> eSecs, eSubs;
        std::vector<CString> ePaths, eIncs, eExcs;
        m_mgr.LoadDirs(existDirs, eSecs, ePaths, eIncs, eExcs, eSubs);
        for (int d = 0; d < dirCount; ++d)
        {
            bool dup = false;
            for (int e = 0; e < existDirs; ++e)
            {
                if (ePaths[e].CompareNoCase(dPaths[d]) == 0)
                { dup = true; break; }
            }
            if (!dup)
            {
                m_mgr.AppendDir(dPaths[d], dIncs[d], dExcs[d], dSubs[d]);
                ++addedDirs;
            }
        }
    }

    if (added > 0 || addedDirs > 0)
    {
        m_dirty = true;
        ReloadList();
        RefreshToolbar();
        CString msg;
        if (added > 0 && addedDirs > 0)
            msg.Format(_T("已导入 %d 条命令、%d 条目录规则。"), added, addedDirs);
        else if (addedDirs > 0)
            msg.Format(_T("已导入 %d 条目录规则。"), addedDirs);
        else
            msg.Format(_T("已导入 %d 条命令。"), added);
        ::MessageBox(m_hWnd, msg, _T("导入"), MB_ICONINFORMATION | MB_OK);
    }
    else
    {
        ::MessageBox(m_hWnd, _T("没有新增内容（命令或目录规则全部重复）。"), _T("导入"),
                     MB_ICONINFORMATION | MB_OK);
    }
    return 0;
}

// 导出命令到原版 [cmds/N] 格式文件（与导入闭环，兼容原版 ALMRun 配置）
LRESULT CCmdManagerDlg::OnExport(WORD /*wNotifyCode*/, WORD /*wID*/,
                                 HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    if (m_viewFinal)
        return 0;
    TCHAR file[MAX_PATH] = { 0 };
    OPENFILENAME ofn = { sizeof(ofn) };
    ofn.hwndOwner = m_hWnd;
    ofn.lpstrFilter = _T("命令文件\0*.ini;*.txt\0所有文件\0*.*\0\0");
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = _T("ini");
    ofn.lpstrInitialDir = CCommandManager::GetConfigDir();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;  // 不改进程 CWD（否则 LuaEx 相对路径漂移）
    if (::GetSaveFileName(&ofn) == FALSE)
        return 0;

    int n = 0;
    for (size_t i = 0; i < m_editItems.size(); ++i)
    {
        const CCommand& c = m_editItems[i];
        if (c.autoScan || c.fromLua)
            continue;   // 仅导出用户命令（自动扫描/Lua 动态命令不落库，跳过）
        CString section;
        section.Format(_T("cmds/%d"), n);
        ::IniWriteString(section, _T("cmd"), c.GetCmdLine(), file);
        if (!c.name.IsEmpty())
            ::IniWriteString(section, _T("name"), c.name, file);
        if (!c.hotkey.IsEmpty())
            ::IniWriteString(section, _T("key"), c.hotkey, file);
        if (!c.desc.IsEmpty())
            ::IniWriteString(section, _T("desc"), c.desc, file);
        ++n;
    }

    // 目录规则（原版 [dirs/N] 格式；与 OnImport 的 LoadDirRulesFromIni 闭环）
    int dirCount = 0;
    std::vector<int> dSecs, dSubs;
    std::vector<CString> dPaths, dIncs, dExcs;
    m_mgr.LoadDirs(dirCount, dSecs, dPaths, dIncs, dExcs, dSubs);
    for (int i = 0; i < dirCount; ++i)
    {
        CString section;
        section.Format(_T("dirs/%d"), i);
        ::IniWriteString(section, _T("path"), dPaths[i], file);
        if (!dIncs[i].IsEmpty())
            ::IniWriteString(section, _T("include"), dIncs[i], file);
        if (!dExcs[i].IsEmpty())
            ::IniWriteString(section, _T("exclude"), dExcs[i], file);
        ::IniWriteInt(section, _T("sub"), dSubs[i], file);
    }

    CString msg;
    if (n > 0 && dirCount > 0)
        msg.Format(_T("已导出 %d 条命令、%d 条目录规则。"), n, dirCount);
    else if (dirCount > 0)
        msg.Format(_T("已导出 %d 条目录规则。"), dirCount);
    else
        msg.Format(_T("已导出 %d 条命令。"), n);
    ::MessageBox(m_hWnd, msg, _T("导出"), MB_ICONINFORMATION | MB_OK);
    return 0;
}

// 保存编辑缓冲到 DB（items 固定 id + sortId）
LRESULT CCmdManagerDlg::OnSave(WORD /*wNotifyCode*/, WORD /*wID*/,
                               HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    if (m_viewFinal || !m_dirty)
        return 0;
    if (m_mgr.SaveItems(m_editItems))
    {
        // 保存成功后从 DB 重新同步编辑缓冲（新命令获得固定 id）
        m_editItems = m_mgr.GetAll();
        m_dirty = false;
        ReloadList();
    }
    else
    {
        ::MessageBox(m_hWnd, _T("保存失败，请检查 config 目录权限。"),
                     _T("ALMRun"), MB_ICONERROR);
    }
    RefreshToolbar();
    return 0;
}

// 收集列表当前选中行的数据指针（GetItemData -> m_rows，越界行防御性跳过）
std::vector<const CCmdManagerDlg::RowData*> CCmdManagerDlg::GetSelectedRows() const
{
    std::vector<const RowData*> out;
    int n = -1;
    while ((n = m_list.GetNextItem(n, LVNI_SELECTED)) >= 0)
    {
        DWORD_PTR data = m_list.GetItemData(n);
        if (data < m_rows.size())
            out.push_back(&m_rows[data]);
    }
    return out;
}

// 命令是否只读：自动扫描 / --LUA 内联（编辑、删除、排序均跳过）
bool CCmdManagerDlg::IsReadOnlyCmd(const CCommand& c)
{
    return c.autoScan ||
           c.path.Left(5).CompareNoCase(_T("--LUA")) == 0;
}

// 上移 / 下移选中的命令：交换相邻两条 sortId（items 固定 id 不变）
void CCmdManagerDlg::MoveSelected(int delta)
{
    if (m_viewFinal)
        return;
    // 收集所有选中且可编辑命令的缓冲下标（跳过目录规则行与只读命令）
    std::vector<int> sel;
    for (const RowData* rd : GetSelectedRows())
    {
        if (rd->isDir)
            continue;   // 目录规则行不参与排序
        int idx = rd->cmdIdx;
        if (idx < 0 || idx >= (int)m_editItems.size())
            continue;
        if (IsReadOnlyCmd(m_editItems[idx]))
            continue;   // 只读命令跳过
        sel.push_back(idx);
    }
    if (sel.empty())
        return;
    // 批量整体移动：保持选中项相对顺序，同步交换 sortId
    // 上移=对选中下标升序逐格前移；下移=对选中下标降序逐格后移
    int first = sel.front(), last = sel.back();
    if (delta < 0)
    {
        if (first <= 0)
            return;   // 最上面已到顶
        for (size_t i = 0; i < sel.size(); ++i)
        {
            int s = sel[i];
            std::swap(m_editItems[s], m_editItems[s - 1]);
            std::swap(m_editItems[s].sortId, m_editItems[s - 1].sortId);
        }
    }
    else
    {
        if (last >= (int)m_editItems.size() - 1)
            return;   // 最下面已到底
        for (size_t i = sel.size(); i-- > 0; )
        {
            int s = sel[i];
            std::swap(m_editItems[s], m_editItems[s + 1]);
            std::swap(m_editItems[s].sortId, m_editItems[s + 1].sortId);
        }
    }
    m_dirty = true;
    // 记录移动后的新缓冲下标（供重载后恢复选中）
    std::set<int> newIdx;
    for (size_t i = 0; i < sel.size(); ++i)
        newIdx.insert(sel[i] + delta);
    // 抑制整表重建的中间重绘，避免点击排序按钮时闪屏
    m_list.SetRedraw(FALSE);
    ReloadList();
    // 恢复选中（按新缓冲下标定位行，全部保持选中）
    int firstRow = -1;
    for (size_t i = 0; i < m_rows.size(); ++i)
    {
        const RowData& rd = m_rows[i];
        if (rd.isDir)
            continue;
        if (newIdx.find(rd.cmdIdx) != newIdx.end())
        {
            m_list.SetItemState((int)i, LVIS_SELECTED, LVIS_SELECTED);
            if (firstRow < 0)
                firstRow = (int)i;
        }
    }
    m_list.SetRedraw(TRUE);
    if (firstRow >= 0)
    {
        m_list.SetItemState(firstRow, LVIS_SELECTED | LVIS_FOCUSED,
                            LVIS_SELECTED | LVIS_FOCUSED);
        m_list.EnsureVisible(firstRow, FALSE);
    }
    m_list.Invalidate(FALSE);
    RefreshToolbar();
}

LRESULT CCmdManagerDlg::OnMoveUp(WORD /*wNotifyCode*/, WORD /*wID*/,
                                 HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    MoveSelected(-1);
    return 0;
}

LRESULT CCmdManagerDlg::OnMoveDown(WORD /*wNotifyCode*/, WORD /*wID*/,
                                   HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    MoveSelected(+1);
    return 0;
}

// 追加一条扫描目录规则，返回段号（失败 -1）
int CCmdManagerDlg::AppendDirRule(const CString& path, const CString& include,
                                  const CString& exclude, int sub)
{
    return m_mgr.AppendDir(path, include, exclude, sub);
}

// 编辑 [[dirs]] 扫描目录规则（预填现值，写回）
void CCmdManagerDlg::EditDirRule(int section)
{
    if (section < 0)
        return;
    // 读取全部规则，按行号定位（section 即行号）
    int dirCount = 0;
    std::vector<int> dSecs, dSubs;
    std::vector<CString> dPaths, dIncs, dExcs;
    m_mgr.LoadDirs(dirCount, dSecs, dPaths, dIncs, dExcs, dSubs);
    int idx = -1;
    for (int i = 0; i < dirCount; ++i)
        if (dSecs[i] == section)
        {
            idx = i;
            break;
        }
    if (idx < 0)
        return;
    CString path = dPaths[idx];
    if (path.IsEmpty())
        return;

    CDirDlg dlg;
    dlg.SetData(path, dIncs[idx], dExcs[idx], dSubs[idx]);
    if (dlg.DoModal() != IDOK)
        return;

    m_mgr.EditDir(section, dlg.GetPath(), dlg.GetInclude(),
                  dlg.GetExclude(), dlg.GetSub());
    ReloadList();
}

// 删除 [[dirs]] 扫描目录规则（按行号）
void CCmdManagerDlg::DeleteDirRule(int section)
{
    if (section < 0)
        return;
    m_mgr.DeleteDir(section);
    ReloadList();
}

// 搜索框实时过滤
LRESULT CCmdManagerDlg::OnFilterChange(WORD /*wNotifyCode*/, WORD /*wID*/,
                                       HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    ReloadList();
    return 0;
}

LRESULT CCmdManagerDlg::OnListDblClk(int /*idCtrl*/, LPNMHDR /*pnmh*/,
                                     BOOL& /*bHandled*/)
{
    int n = m_list.GetNextItem(-1, LVNI_SELECTED);
    if (n < 0)
        return 0;
    DWORD_PTR data = m_list.GetItemData(n);
    if (data >= m_rows.size())
        return 0;
    const RowData& rd = m_rows[data];
    if (rd.isDir)
    {
        EditDirRule(rd.dirSection);
        return 0;
    }
    EditCommand(rd.cmdIdx);
    return 0;
}

// 按当前选中项 + 视图动态启用/禁用工具栏按钮
void CCmdManagerDlg::RefreshToolbar()
{
    bool editView = !m_viewFinal;
    int selCount = m_list.GetSelectedCount();
    bool hasEditableCmd = false;   // 选中含可编辑命令
    bool hasDir = false;           // 选中含目录规则行
    bool hasRo = false;            // 选中含只读命令（autoScan/Lua）
    for (const RowData* rd : GetSelectedRows())
    {
        if (rd->isDir)
        {
            hasDir = true;
            continue;
        }
        if (m_viewFinal)
        {
            hasRo = true;   // final 视图行全部只读
            continue;
        }
        int idx = rd->cmdIdx;
        if (idx < 0 || idx >= (int)m_editItems.size())
            continue;
        if (IsReadOnlyCmd(m_editItems[idx]))
            hasRo = true;
        else
            hasEditableCmd = true;
    }
    // 编辑：仅单选一条可编辑命令
    bool singleCmd = (selCount == 1) && hasEditableCmd && !hasDir && !hasRo;
    ::EnableWindow(GetDlgItem(IDC_CMD_EDIT),
                   editView && singleCmd ? TRUE : FALSE);
    // 上移/下移：选中全部为可编辑命令（支持多选整体移动）
    bool canMove = editView && hasEditableCmd && !hasDir && !hasRo;
    ::EnableWindow(GetDlgItem(IDC_CMD_UP), canMove ? TRUE : FALSE);
    ::EnableWindow(GetDlgItem(IDC_CMD_DOWN), canMove ? TRUE : FALSE);
    // 删除：选中含可删除项（可编辑命令或目录规则行）
    ::EnableWindow(GetDlgItem(IDC_CMD_DEL),
                   editView && (hasEditableCmd || hasDir) ? TRUE : FALSE);
    // 添加/导入/校验/添加目录(三角)：仅 items 视图可用
    ::EnableWindow(GetDlgItem(IDC_CMD_ADD), editView ? TRUE : FALSE);
    ::EnableWindow(GetDlgItem(IDC_CMD_ADDMENU), editView ? TRUE : FALSE);
    ::EnableWindow(GetDlgItem(IDC_CMD_EXPORT), editView ? TRUE : FALSE);
    ::EnableWindow(GetDlgItem(IDC_CMD_CHECK), editView ? TRUE : FALSE);
    // 保存：仅 items 视图且有未保存修改
    ::EnableWindow(GetDlgItem(IDC_CMD_SAVE),
                   editView && m_dirty ? TRUE : FALSE);
}

// 列表选中变化：刷新工具栏按钮状态
LRESULT CCmdManagerDlg::OnListItemChanged(int /*idCtrl*/, LPNMHDR pnmh,
                                          BOOL& /*bHandled*/)
{
    NMLISTVIEW* pLV = (NMLISTVIEW*)pnmh;
    if (pLV && (pLV->uChanged & LVIF_STATE))
        RefreshToolbar();
    return 0;
}

// 列表项开始拖拽：启动拖放排序（仅 items 视图）
LRESULT CCmdManagerDlg::OnListBeginDrag(int /*idCtrl*/, LPNMHDR pnmh,
                                        BOOL& /*bHandled*/)
{
    if (m_viewFinal)
        return 0;
    LPNMLISTVIEW pnmv = (LPNMLISTVIEW)pnmh;
    int n = pnmv->iItem;
    if (n < 0)
        return 0;
    DWORD_PTR data = m_list.GetItemData(n);
    if (data >= m_rows.size())
        return 0;
    if (m_rows[data].isDir)
        return 0;   // 目录规则行不参与拖放排序
    if (m_rows[data].cmdIdx < 0 ||
        m_rows[data].cmdIdx >= (int)m_editItems.size())
        return 0;
    m_dragRow = n;
    m_dragTarget = n;
    m_dragging = true;

    // 创建拖动图像并启动拖动（CreateDragImage 失败则仅靠目标行高亮提示）
    POINT pt = pnmv->ptAction;
    m_hDragImage = m_list.CreateDragImage(n, &pt);
    if (m_hDragImage)
    {
        ::ImageList_BeginDrag(m_hDragImage, 0, pt.x, pt.y);
        POINT cur;
        ::GetCursorPos(&cur);
        ::ScreenToClient(m_hWnd, &cur);   // 拖拽虚影需客户区坐标，否则整体偏移一个窗口原点
        ::ImageList_DragEnter(m_hWnd, cur.x, cur.y);
        ::ImageList_DragMove(cur.x, cur.y);
    }
    ::SetCapture(m_hWnd);
    return 0;
}

LRESULT CCmdManagerDlg::OnMouseMove(UINT /*nFlags*/, CPoint /*pt*/)
{
    if (!m_dragging)
        return 0;
    POINT cur;
    ::GetCursorPos(&cur);
    ::ScreenToClient(m_hWnd, &cur);   // 与 DragEnter 一致：转客户区坐标
    if (m_hDragImage)
        ::ImageList_DragMove(cur.x, cur.y);
    // 计算目标行
    POINT cpt = cur;
    m_list.ScreenToClient(&cpt);
    UINT flags = 0;
    int nRow = m_list.HitTest(cpt, &flags);
    int target = nRow;
    if (target < 0)
    {
        // 鼠标移出列表：若在上方取第一行，在下方取最后一行
        CRect rcList;
        m_list.GetWindowRect(&rcList);
        if (cur.y < rcList.top)
            target = 0;
        else if (cur.y > rcList.bottom && m_list.GetItemCount() > 0)
            target = m_list.GetItemCount() - 1;
    }
    if (target != m_dragTarget)
    {
        m_dragTarget = target;
        m_list.Invalidate(FALSE);   // 刷新目标行高亮
    }
    return 0;
}

// 拖动收尾：销毁拖动图像、结束拖放、归还鼠标捕获。
// 鼠标抬起是常规路径；拖动过程中窗口被销毁（主程序退出等）也必须走到这里，
// 否则拖动图像列表（HIMAGELIST）永久泄漏。
void CCmdManagerDlg::CancelDrag()
{
    if (m_hDragImage)
    {
        ::ImageList_DragLeave(m_hWnd);
        ::ImageList_EndDrag();
        ::ImageList_Destroy(m_hDragImage);
        m_hDragImage = NULL;
    }
    if (::GetCapture() == m_hWnd)
        ::ReleaseCapture();
    m_dragging   = false;
    m_dragRow    = -1;
    m_dragTarget = -1;
}

void CCmdManagerDlg::OnDestroy()
{
    CancelDrag();
    SetMsgHandled(FALSE);   // 继续交给默认处理
}

LRESULT CCmdManagerDlg::OnLButtonUp(UINT /*nFlags*/, CPoint /*pt*/)
{
    if (!m_dragging)
        return 0;
    const int from = m_dragRow;
    const int to   = m_dragTarget;
    CancelDrag();
    if (from >= 0 && to >= 0 && from != to)
        ReorderByDrag(from, to);
    m_list.Invalidate(FALSE);
    return 0;
}

// 拖放重排：拖拽项移到目标行位置，重新分配 sortId=1..N（items 固定 id 不变）
void CCmdManagerDlg::ReorderByDrag(int fromRow, int toRow)
{
    if (fromRow < 0 || toRow < 0 ||
        fromRow >= (int)m_rowToIdx.size() || toRow >= (int)m_rowToIdx.size())
        return;
    int fromIdx = m_rowToIdx[fromRow];
    int toIdx = m_rowToIdx[toRow];
    if (fromIdx < 0 || toIdx < 0 ||
        fromIdx >= (int)m_editItems.size() || toIdx >= (int)m_editItems.size())
        return;
    if (fromIdx == toIdx)
        return;

    CCommand item = m_editItems[fromIdx];
    m_editItems.erase(m_editItems.begin() + fromIdx);
    if (fromIdx < toIdx)
        --toIdx;   // 移除 fromIdx 后目标下标前移一位
    m_editItems.insert(m_editItems.begin() + toIdx, item);

    // 重新分配 sortId = 1..N（保持 id 固定）
    for (size_t i = 0; i < m_editItems.size(); ++i)
        m_editItems[i].sortId = (long long)(i + 1);

    m_dirty = true;
    // 抑制整表重建的中间重绘，避免拖放排序闪屏
    m_list.SetRedraw(FALSE);
    ReloadList();
    // 定位 toIdx 对应行（SetRedraw 恢复后一次性设置选中）
    int newRow = -1;
    for (size_t i = 0; i < m_rows.size(); ++i)
    {
        if (!m_rows[i].isDir && m_rows[i].cmdIdx == toIdx)
        {
            newRow = (int)i;
            break;
        }
    }
    m_list.SetRedraw(TRUE);
    if (newRow >= 0)
    {
        m_list.SetItemState(newRow, LVIS_SELECTED | LVIS_FOCUSED,
                            LVIS_SELECTED | LVIS_FOCUSED);
        m_list.EnsureVisible(newRow, FALSE);
    }
    m_list.Invalidate(FALSE);
    RefreshToolbar();
}

// emoji 图标按钮自绘（WM_DRAWITEM）：emoji + 文字，跟随深浅主题
LRESULT CCmdManagerDlg::OnDrawItem(UINT /*uMsg*/, WPARAM /*wParam*/,
                                   LPARAM lParam, BOOL& /*bHandled*/)
{
    LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
    if (dis == NULL || dis->CtlType != ODT_BUTTON)
        return 0;
    const CTheme& t = Theme::Get();
    CDCHandle dc(dis->hDC);
    CRect rc(dis->rcItem);

    // 背景（禁用/按下/悬停/正常）
    COLORREF bg = t.bgPanel;
    if (dis->itemState & ODS_DISABLED)
        bg = t.bg;
    else if (dis->itemState & ODS_SELECTED)
        bg = t.bgSelected;
    else if (dis->itemState & ODS_HOTLIGHT)
        bg = t.bgHover;
    dc.FillSolidRect(&rc, bg);
    // 边框
    HPEN pen = ::CreatePen(PS_SOLID, 1, t.border);
    HGDIOBJ oldPen = dc.SelectPen(pen);
    HGDIOBJ oldBr = dc.SelectStockBrush(NULL_BRUSH);
    dc.Rectangle(&rc);
    dc.SelectPen((HPEN)oldPen);
    dc.SelectBrush((HBRUSH)oldBr);
    ::DeleteObject(pen);

    // emoji 映射
    static const struct { UINT id; LPCTSTR emoji; } emojiMap[] = {
        { IDC_CMD_SAVE,    _T("\xD83D\xDCBE") },   // 💾 保存
        { IDC_CMD_ADD,     _T("\xD83D\xDD95") },   // ➕
        { IDC_CMD_EDIT,    _T("\x270F\xFE0F") },   // ✏️
        { IDC_CMD_DEL,     _T("\xD83D\xDDD1\xFE0F") }, // 🗑️
        { IDC_CMD_CHECK,   _T("\x2714\xFE0F") },   // ✔️
        { IDC_CMD_EXPORT,  _T("\xD83D\xDCE4") },   // 📤 导出
        { IDC_CMD_UP,      _T("\x2B06\xFE0F") },   // ⬆️
        { IDC_CMD_DOWN,    _T("\x2B07\xFE0F") },   // ⬇️
    };
    LPCTSTR emoji = NULL;
    for (int i = 0; i < 8; ++i)
        if (emojiMap[i].id == (UINT)dis->CtlID)
        {
            emoji = emojiMap[i].emoji;
            break;
        }

    // 按钮文本
    HWND hBtn = ::GetDlgItem(m_hWnd, dis->CtlID);
    int len = ::GetWindowTextLength(hBtn);
    CString btnText;
    ::GetWindowText(hBtn, btnText.GetBuffer(len + 1), len + 1);
    btnText.ReleaseBuffer();

    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(disabled ? t.textFaint : t.text);

    // 上移/下移：纯图标按钮（无文字，emoji 居中）
    bool iconOnly = (dis->CtlID == IDC_CMD_UP || dis->CtlID == IDC_CMD_DOWN ||
                     dis->CtlID == IDC_CMD_ADDMENU ||
                     dis->CtlID == IDC_CMD_VIEWFINAL);
    if (iconOnly)
    {
        if (emoji)
        {
            CFont fEmoji;
            fEmoji.CreateFont(-Theme::S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                              FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH, _T("Segoe UI Emoji"));
            dc.SelectFont(fEmoji);
            dc.DrawText(emoji, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
        }
        else
        {
            // 无 emoji（如 ▾ 三角）：文字居中
            CFont fText;
            fText.CreateFont(-Theme::S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                             FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH, _T("Microsoft YaHei"));
            dc.SelectFont(fText);
            dc.DrawText(btnText, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
        }
        return TRUE;   // 已自绘
    }

    // emoji（Segoe UI Emoji 字体，无则系统回退）
    if (emoji)
    {
        CFont fEmoji;
        fEmoji.CreateFont(-Theme::S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                          FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH, _T("Segoe UI Emoji"));
        dc.SelectFont(fEmoji);
        CRect rcEmoji(rc.left + Theme::S(6), rc.top,
                      rc.left + Theme::S(30), rc.bottom);
        dc.DrawText(emoji, -1, &rcEmoji,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
    }
    // 文字（微软雅黑）
    CFont fText;
    fText.CreateFont(-Theme::S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     CLEARTYPE_QUALITY, DEFAULT_PITCH, _T("Microsoft YaHei"));
    dc.SelectFont(fText);
    CRect rcText(rc.left + Theme::S(34), rc.top, rc.right - Theme::S(4),
                 rc.bottom);
    dc.DrawText(btnText, -1, &rcText,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));

    return TRUE;   // 已自绘
}

// 列表自定义绘制：选中行蓝条、无效命令标红、拖放目标行高亮（校验结果）
LRESULT CCmdManagerDlg::OnListCustomDraw(int /*idCtrl*/, LPNMHDR pnmh,
                                         BOOL& /*bHandled*/)
{
    LPNMLVCUSTOMDRAW pcd = (LPNMLVCUSTOMDRAW)pnmh;
    switch (pcd->nmcd.dwDrawStage)
    {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;

    case CDDS_ITEMPREPAINT:
    {
        int nRow = (int)pcd->nmcd.dwItemSpec;
        bool sel = (m_list.GetItemState(nRow, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        // 校验标记：无效命令用淡红背景（由 OnCheck 置位）
        DWORD_PTR data = m_list.GetItemData(nRow);
        bool invalid = (data < m_invalid.size()) && m_invalid[data];
        bool isDir = (data < m_rows.size()) && m_rows[data].isDir;
        bool dragTarget = m_dragging && (nRow == m_dragTarget);
        const CTheme& t = Theme::Get();

        // 来源命令判定（autoScan 扫描 / Lua 动态），用于颜色区分
        bool isAuto = false, isLua = false;
        if (data < m_rows.size())
        {
            const RowData& rd = m_rows[data];
            if (rd.cmdIdx >= 0)
            {
                if (m_viewFinal && rd.cmdIdx < (int)m_finalView.size())
                {
                    isAuto = m_finalView[rd.cmdIdx].autoScan;
                    isLua  = m_finalView[rd.cmdIdx].fromLua;
                }
                else if (!m_viewFinal && rd.cmdIdx < (int)m_editItems.size())
                {
                    isAuto = m_editItems[rd.cmdIdx].autoScan;
                    isLua  = m_editItems[rd.cmdIdx].fromLua;
                }
            }
        }

        if (sel)
        {
            pcd->clrTextBk = t.bgSelected;   // 选中：主题选中色
            pcd->clrText = t.text;
        }
        else if (dragTarget)
        {
            // 拖放目标行：主题强调色淡底
            if (t.dark)
                pcd->clrTextBk = RGB(0x2E, 0x3A, 0x4A);
            else
                pcd->clrTextBk = RGB(0xD6, 0xE4, 0xF0);
            pcd->clrText = t.text;
        }
        else if (invalid)
        {
            if (t.dark)
            {
                pcd->clrTextBk = RGB(0x3A, 0x24, 0x26);   // 无效：深色淡红
                pcd->clrText = RGB(0xFF, 0xA0, 0xA0);
            }
            else
            {
                pcd->clrTextBk = RGB(0xFF, 0xE4, 0xE4);   // 无效淡红
                pcd->clrText = RGB(0xC0, 0x00, 0x00);
            }
        }
        else if (isDir)
        {
            if (t.dark)
            {
                pcd->clrTextBk = RGB(0x28, 0x2C, 0x33);   // 目录规则行：深灰
                pcd->clrText = t.textDim;
            }
            else
            {
                pcd->clrTextBk = RGB(0xF2, 0xF2, 0xF2);   // 浅灰
                pcd->clrText = RGB(0x70, 0x70, 0x70);
            }
        }
        else if (isLua)
        {
            // Lua 动态命令：紫色
            pcd->clrText = t.dark ? RGB(0xC9, 0xA7, 0xFF) : RGB(0x7A, 0x2E, 0xB8);
        }
        else if (isAuto)
        {
            // 自动扫描命令：蓝色
            pcd->clrText = t.dark ? RGB(0x7F, 0xB0, 0xFF) : RGB(0x1E, 0x5E, 0xB0);
        }
        return CDRF_DODEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}

// 拖入文件/目录：批量添加为编辑缓冲命令（保存时才落库）
void CCmdManagerDlg::OnDropFiles(HDROP hDrop)
{
    if (m_viewFinal)
    {
        ::DragFinish(hDrop);
        return;
    }
    UINT n = ::DragQueryFile(hDrop, 0xFFFFFFFF, NULL, 0);
    std::vector<std::wstring> paths;
    for (UINT i = 0; i < n; ++i)
    {
        TCHAR path[MAX_PATH] = { 0 };
        ::DragQueryFile(hDrop, i, path, MAX_PATH);
        if (path[0] != 0)
            paths.push_back(path);
    }
    ::DragFinish(hDrop);
    if (paths.empty())
        return;
    // 单个文件：弹出"添加命令"窗口，确认/编辑后加入编辑缓冲（保存时落库）
    if (paths.size() == 1)
    {
        CCommand cmd;
        cmd.path = paths[0].c_str();
        int p = cmd.path.ReverseFind(_T('\\'));
        cmd.name = (p >= 0) ? cmd.path.Mid(p + 1) : cmd.path;
        cmd.isDir = (::GetFileAttributes(cmd.path) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        cmd.group = cmd.isDir ? _T("文件夹") : _T("应用程序");
        CAddCmdDlg dlg;
        dlg.SetCommand(cmd);
        if (dlg.DoModal() != IDOK)
            return;   // 取消则不添加
        CCommand nc = dlg.GetCommand();
        // 对齐原版 DuplicateCMD：重名/热键重复检查（含 Lua 命令）
        std::vector<CCommand> all = m_editItems;
        std::vector<CCommand> lua;
        m_mgr.GetLuaCommands(lua);
        all.insert(all.end(), lua.begin(), lua.end());
        CString err = CCommandManager::CheckAddConflict(all, nc, m_dupCmd);
        if (!err.IsEmpty())
        {
            MessageBox(err, _T("添加命令"), MB_OK | MB_ICONWARNING);
            return;
        }
        nc.dbId = -1;
        nc.sortId = CCommandManager::NextSortId(m_editItems);
        m_editItems.push_back(nc);
        m_dirty = true;
        int lastIdx = (int)m_editItems.size() - 1;
        ReloadList();
        RefreshToolbar();
        for (int n2 = 0; n2 < m_list.GetItemCount(); ++n2)
        {
            DWORD_PTR data = m_list.GetItemData(n2);
            if (data < m_rows.size() && m_rows[data].cmdIdx == lastIdx)
            {
                m_list.SetItemState(n2, LVIS_SELECTED | LVIS_FOCUSED,
                                    LVIS_SELECTED | LVIS_FOCUSED);
                break;
            }
        }
        return;
    }
    // 多个文件：直接加入编辑缓冲（批量场景避免逐个弹窗）
    int lastIdx = -1;
    for (size_t i = 0; i < paths.size(); ++i)
    {
        CCommand c;
        c.path = paths[i].c_str();
        int p = c.path.ReverseFind(_T('\\'));
        c.name = (p >= 0) ? c.path.Mid(p + 1) : c.path;
        c.isDir = (::GetFileAttributes(c.path) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        c.group = c.isDir ? _T("文件夹") : _T("应用程序");
        c.dbId = -1;
        c.sortId = CCommandManager::NextSortId(m_editItems);
        m_editItems.push_back(c);
        lastIdx = (int)m_editItems.size() - 1;
        m_dirty = true;
    }
    if (lastIdx >= 0)
    {
        ReloadList();
        RefreshToolbar();
        for (int n2 = 0; n2 < m_list.GetItemCount(); ++n2)
        {
            DWORD_PTR data = m_list.GetItemData(n2);
            if (data < m_rows.size() && m_rows[data].cmdIdx == lastIdx)
            {
                m_list.SetItemState(n2, LVIS_SELECTED | LVIS_FOCUSED,
                                    LVIS_SELECTED | LVIS_FOCUSED);
                break;
            }
        }
    }
}

void CCmdManagerDlg::OnClose()
{
    if (SaveIfModified())
        EndDialog(IDCANCEL);
}

// ESC：有未保存修改时提示保存/放弃/取消，等同点击关闭
LRESULT CCmdManagerDlg::OnEscClose(WORD /*wNotifyCode*/, WORD /*wID*/,
                                   HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    OnClose();
    return 0;
}

// ---- 深色换肤：背景与子控件配色（转发 CDlgSkin） ----
BOOL CCmdManagerDlg::OnEraseBkgnd(CDCHandle dc)
{
    return m_skin.OnEraseBkgnd(dc);
}

LRESULT CCmdManagerDlg::OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM /*lParam*/,
                                   BOOL& /*bHandled*/)
{
    return m_skin.OnCtlColor(uMsg, wParam);
}

// 主界面主题变化时同步刷新（WM_ALMRUN_THEMECHANGED）
LRESULT CCmdManagerDlg::OnThemeChanged(UINT /*uMsg*/, WPARAM /*wParam*/,
                                       LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    m_skin.RefreshTheme();      // 重建画刷
    ApplyListTheme();           // 列表/列头配色
    Invalidate(FALSE);          // 重绘对话框
    m_list.Invalidate(FALSE);
    m_filter.Invalidate(FALSE);
    HWND hViewBtn = GetDlgItem(IDC_CMD_VIEWFINAL);
    if (hViewBtn) ::InvalidateRect(hViewBtn, NULL, FALSE);
    return 0;
}

// 应用主题到列表/列头（深色：深底浅字；浅色：白底黑字）
void CCmdManagerDlg::ApplyListTheme()
{
    if (!m_list.m_hWnd)
        return;
    const CTheme& t = Theme::Get();
    if (t.dark)
    {
        m_list.SetBkColor(t.bg);
        m_list.SetTextColor(t.text);
        m_list.SetTextBkColor(t.bg);
    }
    else
    {
        m_list.SetBkColor(::GetSysColor(COLOR_WINDOW));
        m_list.SetTextColor(::GetSysColor(COLOR_WINDOWTEXT));
        m_list.SetTextBkColor(CLR_NONE);
    }
}
