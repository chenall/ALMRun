// ResultList.cpp - 自绘结果列表实现
#include "stdafx.h"
#include "ResultList.h"
#include "PinyinFilter.h"
#include "resource.h"   // IDM_CMD_* 右键菜单命令
#include "TrayIcon.h"   // IDM_TRAY_* 应用级菜单命令（命令管理器/配置/刷新/退出）

#include <algorithm>

namespace
{
    // 拼音首字母（用于徽标显示）
    CString FirstCharLabel(const CCommand& cmd)
    {
        CString name = cmd.name.IsEmpty() ? cmd.path : cmd.name;
        if (name.IsEmpty())
            return _T("?");
        wchar_t wc = name[0];
        TCHAR c = Pinyin::CharToInitial(wc);
        return CString(&c, 1);
    }
}

// 选中第一条命令项
void CResultList::SelectFirstCommand()
{
    m_sel = m_entries.empty() ? -1 : 0;   // 扁平列表：首条即命令项
    if (m_sel >= 0)
        EnsureVisible(m_sel);
}

void CResultList::SetSelected(int index)
{
    if (index >= 0 && index < static_cast<int>(m_entries.size()))
    {
        m_sel = index;
        EnsureVisible(index);
        Invalidate();
        NotifySelectionChanged();
    }
}

void CResultList::MoveSelection(int delta)
{
    if (m_entries.empty())
        return;

    int n = m_sel;
    if (n < 0)
    {
        SelectFirstCommand();
        return;
    }
    int next = n + delta;
    if (next < 0 || next >= static_cast<int>(m_entries.size()))
        return;
    SetSelected(next);
}

void CResultList::ScrollBy(int lines)
{
    int step = (Theme::Get().itemHeight) * lines;

    int content = TotalContentHeight();
    int view = std::max(0, m_visibleH);
    int maxY = std::max(0, content - view);
    m_scrollY = std::max(0, std::min(maxY, m_scrollY + step));
    UpdateScrollRange();
    Invalidate();
    // 滚动也通知宿主（触发 Everything 图标渐进补取等）
    NotifySelectionChanged();
}

// 条目顶部 Y（相对列表客户区，考虑滚动）
int CResultList::EntryTop(int index) const
{
    // 扁平列表：所有条目等高，直接按序号换算
    return static_cast<int>(index) * Theme::Get().itemHeight - m_scrollY;
}

int CResultList::TotalContentHeight() const
{
    return static_cast<int>(m_entries.size()) * Theme::Get().itemHeight;
}

// 可视区顶部第一条命令项；无则返回 -1
// 数字键相对此条定位（复刻原版：滚动后数字键始终命中当前可视区域对应条目）
int CResultList::GetTopCommandIndex() const
{
    if (m_entries.empty())
        return -1;
    const int itemH = Theme::Get().itemHeight;
    int first = m_scrollY / itemH;   // 顶部（含半露）条目序号
    if (first >= static_cast<int>(m_entries.size()))
        return -1;
    return first;
}

void CResultList::UpdateScrollRange()
{
    if (m_hWnd == NULL)
        return;
    CRect rc;
    GetClientRect(&rc);
    m_visibleH = rc.Height();

    int content = TotalContentHeight();
    int maxY = std::max(0, content - m_visibleH);
    if (m_scrollY > maxY)
        m_scrollY = maxY;

    SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS };
    si.nMin = 0;
    si.nMax = maxY;
    si.nPage = m_visibleH;
    si.nPos = m_scrollY;
    SetScrollInfo(SB_VERT, &si, TRUE);
}

void CResultList::EnsureVisible(int index)
{
    if (index < 0 || index >= static_cast<int>(m_entries.size()))
        return;
    int top = EntryTop(index);
    int h = Theme::Get().itemHeight;
    if (top < 0)
    {
        m_scrollY += top;
    }
    else if (top + h > m_visibleH)
    {
        m_scrollY += (top + h - m_visibleH);
    }
    m_scrollY = std::max(0, m_scrollY);
    UpdateScrollRange();
}

// ---- 绘制 ----
void CResultList::DrawBadge(CDCHandle dc, const CRect& rc, const CCommand& cmd,
                            const CTheme& /*t*/)
{
    // 图标（来自 ImageList，命令自带）
    if (m_hil && cmd.iconIdx >= 0)
    {
        int x = rc.left + (rc.Width() - Theme::S(kIconSize)) / 2;
        int y = rc.top + (rc.Height() - Theme::S(kIconSize)) / 2;
        ::ImageList_Draw(m_hil, cmd.iconIdx, dc.m_hDC, x, y, ILD_TRANSPARENT);
        return;
    }

    // 首字母徽标（彩色圆角方块 + 首字）
    CString label = FirstCharLabel(cmd);
    CRect r(rc.left + (rc.Width() - Theme::S(kIconSize)) / 2,
            rc.top + (rc.Height() - Theme::S(kIconSize)) / 2,
            rc.left + (rc.Width() + Theme::S(kIconSize)) / 2,
            rc.top + (rc.Height() + Theme::S(kIconSize)) / 2);

    // 颜色按名称散列取一组固定色
    const COLORREF palette[] = { 0x3FA9FF, 0x2FC48A, 0xFFA23A, 0xFF6B6B,
                                 0xA78BFA, 0x38D0D0, 0xFF8AC2, 0x8A94A3 };
    unsigned idx = 0;
    CString key = cmd.name.IsEmpty() ? cmd.path : cmd.name;
    for (int i = 0; i < key.GetLength(); ++i)
        idx = idx * 31 + (unsigned)key[i];
    COLORREF color = palette[idx % (sizeof(palette) / sizeof(palette[0]))];

    // 使用 GDI 画圆角矩形
    HBRUSH br = ::CreateSolidBrush(color);
    HRGN rgn = ::CreateRoundRectRgn(r.left, r.top, r.right, r.bottom, 10, 10);
    ::FillRgn(dc.m_hDC, rgn, br);
    ::DeleteObject(rgn);
    ::DeleteObject(br);

    // 白色首字（字号随皮肤 listfontsize 等比：14px 为 96DPI 徽标基准）
    CFont font;
    Theme::CreateSkinFont(font, Theme::ListFontPx(14), FW_BOLD, _T("Microsoft YaHei"), true);
    dc.SelectFont(font);
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(RGB(255, 255, 255));
    dc.DrawText(label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
}

void CResultList::DrawItem(CDCHandle dc, int y, const CResultEntry& e,
                           bool selected, bool hover, const CTheme& t,
                           int keyIndex)
{
    const int itemH = Theme::Get().itemHeight;

    // 选中/悬停不透明高亮（背景由 OnPaint 渐变整窗覆盖，滚动无残留）
    CRect rcFull;
    GetClientRect(&rcFull);
    CRect rcItem(0, y, rcFull.Width(), y + itemH);
    if (selected || hover)
    {
        COLORREF bg = selected ? t.bgSelected : t.bgHover;
        dc.FillSolidRect(&rcItem, bg);
    }

    // 选中左侧强调条
    if (selected)
    {
        CRect rcBar(0, y + Theme::S(5), Theme::S(3), y + itemH - Theme::S(5));
        dc.FillSolidRect(&rcBar, t.accent);
    }

    // 图标徽标
    CRect rcIcon(0, y, Theme::S(kIconSize) + Theme::S(22), y + itemH);
    DrawBadge(dc, rcIcon, *e.cmd, t);

    // 名称 + 描述
    CString name = e.cmd->name.IsEmpty() ? e.cmd->path : e.cmd->name;
    CString desc = e.cmd->GetDescription();
    if (e.cmd->autoScan)
        desc = _T("[自动] ") + desc;   // 标识自动扫描命令
    else if (e.src == kSrcEverything)
        desc = _T("[E] ") + desc;     // 标识 Everything 搜索结果
    else if (e.src == kSrcPlugin)
        desc = _T("[插件] ") + desc;  // 标识 Lua plugin_command 动态命令
    else if (e.src == kSrcLua)
        desc = _T("[L] ") + desc;     // 标识 Lua addCommand 注册的命令

    CRect rcName(rcIcon.right + Theme::S(4), y, rcFull.Width() - Theme::S(86), y + itemH / 2 + Theme::S(2));
    CFont fName;
    // 名称是列表主文字：skin listfontsize 直接作用于它（15px 为 96DPI 基准）
    Theme::CreateSkinFont(fName, Theme::ListFontPx(15), FW_SEMIBOLD, _T("Microsoft YaHei"), true);
    dc.SelectFont(fName);
    dc.SetBkMode(TRANSPARENT);
    // 列表名称按"列表普通文字"取色（skin listtextcolor → CTheme::textDim）；
    // 选中行主字按 listfocustextcolor → CTheme::textSelected（Executor 语义：
    // 与输入框文字 textcolor 分离，皮肤可独立配色）。
    COLORREF nameColor = selected ? t.textSelected : t.textDim;
    if (e.src == kSrcEverything)
        nameColor = t.everythingText;   // Everything 搜索（绿）优先级最高
    dc.SetTextColor(nameColor);
    dc.DrawText(name, -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                    DT_END_ELLIPSIS);
    dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));

    CRect rcDesc(rcIcon.right + Theme::S(4), y + itemH / 2 - Theme::S(1), rcFull.Width() - Theme::S(86),
                 y + itemH);
    CFont fDesc;
    Theme::CreateSkinFont(fDesc, Theme::ListFontPx(12), FW_NORMAL, _T("Cascadia Code"), true);
    dc.SelectFont(fDesc);
    dc.SetTextColor(t.descText);    // 描述行文字（listtitlecolor → descText，弱化层级）
    dc.DrawText(desc, -1, &rcDesc, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                   DT_END_ELLIPSIS);
    dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));

    // 快捷键角标（相对可视顶部第 1 条起；按 indexFrom0to9 模式映射，与 OnKeyDown 触发一致）
    // false=1..9,0（第1条 Ctrl+1, 第9条 Ctrl+9, 第10条 Ctrl+0）
    // true =0..9（第1条 Ctrl+0, 第10条 Ctrl+9）
    CString hotkey;
    if (!e.cmd->hotkey.IsEmpty())
        hotkey = e.cmd->hotkey;
    else if (keyIndex >= 0 && keyIndex < 10)
        hotkey.Format(_T("Ctrl+%d"),
                      m_indexFrom0to9 ? keyIndex : (keyIndex + 1) % 10);

    if (!hotkey.IsEmpty())
    {
        // 测量宽度
        CFont fKey;
        Theme::CreateSkinFont(fKey, Theme::ListFontPx(12), FW_NORMAL, _T("Cascadia Code"), true);
        dc.SelectFont(fKey);
        CSize sz;
        dc.GetTextExtent(hotkey, hotkey.GetLength(), &sz);
        int pad = Theme::S(9);
        CRect rcKey(rcFull.Width() - Theme::S(78), y + (itemH - sz.cy) / 2 - Theme::S(3),
                    rcFull.Width() - Theme::S(78) + sz.cx + pad * 2,
                    y + (itemH + sz.cy) / 2 + Theme::S(3));
        // 徽标背景
        HBRUSH br = ::CreateSolidBrush(selected ? t.accentShadow : t.keyBadgeBg);
        HRGN rgn = ::CreateRoundRectRgn(rcKey.left, rcKey.top, rcKey.right,
                                        rcKey.bottom, Theme::S(8), Theme::S(8));
        ::FillRgn(dc.m_hDC, rgn, br);
        ::DeleteObject(rgn);
        ::DeleteObject(br);
        // 文字（统一用背景色作强对比：徽章底 = 输入色 红/紫，徽章字 = 背景色 黑/深棕）
        dc.SetTextColor(selected ? t.bg : t.keyBadgeText);
        dc.DrawText(hotkey, -1, &rcKey, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
    }
}

void CResultList::OnPaint(CDCHandle /*dc*/)
{
    static int s_cnt = 0;
    ++s_cnt;
    if (s_cnt <= 3 || s_cnt % 20 == 0)
        DbgLog(_T("[RL] OnPaint #%d entries=%d\n"), s_cnt,
               (int)m_entries.size());
    CPaintDC dc(m_hWnd);
    CTheme& t = Theme::Get();

    CRect rcClient;
    GetClientRect(&rcClient);

    // 双缓冲
    CDC memDC = ::CreateCompatibleDC(dc.m_hDC);
    CBitmap bmp = ::CreateCompatibleBitmap(dc.m_hDC, rcClient.Width(),
                                           rcClient.Height());
    HBITMAP hOld = memDC.SelectBitmap(bmp);

    // 不透明背景：每次重绘完整覆盖（避免滚动残留旧条目）；皮肤平铺图优先
    if (t.skinTileList)
        Theme::TileBitmap(memDC.m_hDC, t.skinTileList, rcClient, t.skinTileListPos);
    else
        memDC.FillSolidRect(&rcClient, t.bg);

    // 绘制可见条目
    // keyIndex = 相对可视顶部第一条命令的 0-based 序号（滚动后跟随可视区变化），
    // 与 OnKeyDown 的数字键相对定位一致，保证显示与触发不脱节。
    int topCmd = GetTopCommandIndex();
    int itemH = Theme::Get().itemHeight;
    int y = -m_scrollY;
    for (size_t i = 0; i < m_entries.size(); ++i)
    {
        const CResultEntry& e = m_entries[i];

        if (y + itemH > 0 && y < rcClient.Height())
        {
            bool selected = (static_cast<int>(i) == m_sel);
            bool hover = (static_cast<int>(i) == m_hover);
            // keyIndex = 相对可视顶部第一条命令的 0-based 序号
            int keyIndex = (int)i - topCmd;
            DrawItem(memDC.m_hDC, y, e, selected, hover, t, keyIndex);
        }
        y += itemH;
    }

    // 列表外框（executor windowcolor + bordersizewindow）：仅在皮肤配置了边框宽度
    // 时绘制；内置主题 borderSizeWindow==0 保持现状（列表无外框）。
    // 画在内容之上（覆盖条目边缘 1-2px），与 Executor 观感一致。
    if (t.borderSizeWindow > 0)
    {
        HPEN brdPen = ::CreatePen(PS_SOLID, t.borderSizeWindow, t.borderList);
        HPEN hOldPen = (HPEN)::SelectObject(memDC.m_hDC, brdPen);
        HBRUSH hOldBr = (HBRUSH)::SelectObject(memDC.m_hDC,
                                              (HBRUSH)GetStockObject(NULL_BRUSH));
        int o = (t.borderSizeWindow + 1) / 2;   // 让描边落在客户区内
        ::Rectangle(memDC.m_hDC, rcClient.left + o, rcClient.top + o,
                    rcClient.right - o, rcClient.bottom - o);
        ::SelectObject(memDC.m_hDC, hOldPen);
        ::SelectObject(memDC.m_hDC, hOldBr);
        ::DeleteObject(brdPen);
    }

    dc.BitBlt(0, 0, rcClient.Width(), rcClient.Height(), memDC.m_hDC, 0, 0,
              SRCCOPY);

    memDC.SelectBitmap(hOld);
    bmp.DeleteObject();
    memDC.DeleteDC();
}

BOOL CResultList::OnEraseBkgnd(CDCHandle /*dc*/)
{
    return TRUE;
}

int CResultList::HitTest(CPoint pt) const
{
    // 扁平列表：条目等高，按 Y 直接换算索引
    int y = pt.y + m_scrollY;
    if (y < 0)
        return -1;
    int itemH = Theme::Get().itemHeight;
    if (itemH <= 0)
        return -1;
    int idx = y / itemH;
    if (idx >= static_cast<int>(m_entries.size()))
        return -1;
    return idx;
}

void CResultList::OnLButtonDown(UINT /*nFlags*/, CPoint pt)
{
    // 不抢焦点：输入焦点永远保持在搜索框（OnSetFocus 兜底转回）
    int idx = HitTest(pt);
    if (idx >= 0)
        SetSelected(idx);
}

void CResultList::OnSetFocus(CWindow /*wndOld*/)
{
    // 列表获得焦点（点击等）立即转回搜索框，保证文字输入焦点永远在搜索框
    if (m_focusPartner)
        ::SetFocus(m_focusPartner);
}

void CResultList::OnLButtonDblClk(UINT /*nFlags*/, CPoint pt)
{
    int idx = HitTest(pt);
    if (idx >= 0)
    {
        m_sel = idx;
        Invalidate();
        // 通知父窗口激活
        ::SendMessage(GetParent(), WM_ALMRUN_LIST_ACTIVATE, 0, 0);
    }
}

// 右键：命中命令项则选中并弹出完整菜单（命令操作+应用级）；
// 列表空白处（无条目）仅弹出应用级菜单（托盘项：命令管理器/配置/刷新/退出）。
// 所有命令经 WM_COMMAND 发给父窗口。
void CResultList::OnRButtonUp(UINT /*nFlags*/, CPoint pt)
{
    int idx = HitTest(pt);
    const CCommand* cmd = NULL;
    if (idx >= 0)
        cmd = m_entries[idx].cmd;

    CMenu menu;
    menu.CreatePopupMenu();
    // 命中命令项：命令操作（注：第二参数显式 UINT_PTR，避免 AppendMenu 重载歧义）
    if (cmd != NULL)
    {
        if (m_sel != idx)
        {
            m_sel = idx;
            Invalidate();
        }
        m_hover = idx;

        menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_CMD_RUN, _T("运行(&R)"));
        menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_CMD_RUNAS, _T("以管理员身份运行(&A)"));
        menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_CMD_OPENDIR, _T("打开文件位置(&L)"));
        menu.AppendMenu(MF_SEPARATOR);   // 单参数走默认重载，避免 0/NULL 歧义
        menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_CMD_EDIT, _T("编辑(&E)"));
        // 自动扫描 / Lua 脚本命令不可直接删除
        UINT delFlags = MF_STRING;
        if (cmd->autoScan ||
            cmd->path.Left(5).CompareNoCase(_T("--LUA")) == 0)
            delFlags |= MF_GRAYED;
        menu.AppendMenu(delFlags, (UINT_PTR)IDM_CMD_DEL, _T("删除(&D)"));
        menu.AppendMenu(MF_SEPARATOR);   // 单参数走默认重载，避免 0/NULL 歧义
        // 新命令写入 SQLite almrun.db（独立存储），始终可添加
        menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_CMD_ADD, _T("添加新命令(&N)"));
        menu.AppendMenu(MF_SEPARATOR);
    }
    // 应用级（托盘）菜单项
    menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_TRAY_CMDMGR, _T("命令管理器(&M)..."));
    menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_TRAY_CONFIG, _T("参数配置(&O)..."));
    menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_TRAY_REFRESH, _T("刷新命令(&F)"));
    menu.AppendMenu(MF_SEPARATOR);   // 单参数走默认重载，避免 0/NULL 歧义
    menu.AppendMenu(MF_STRING, (UINT_PTR)IDM_TRAY_EXIT, _T("退出(&X)"));

    CPoint ptScreen = pt;
    ClientToScreen(&ptScreen);
    UINT id = menu.TrackPopupMenu(TPM_RIGHTBUTTON | TPM_RETURNCMD,
                                  ptScreen.x, ptScreen.y, GetParent());
    menu.DestroyMenu();
    if (id != 0)
        ::PostMessage(GetParent(), WM_COMMAND, id, 0);
}

void CResultList::OnMouseMove(UINT /*nFlags*/, CPoint pt)
{
    int idx = HitTest(pt);
    if (idx != m_hover)
    {
        DbgLog(_T("[RL] OnMouseMove hover=%d\n"), idx);
        m_hover = idx;
        Invalidate();
        // 追踪鼠标离开
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hWnd, 0 };
        ::TrackMouseEvent(&tme);
    }
}

void CResultList::OnMouseLeave()
{
    m_hover = -1;
    Invalidate();
}

void CResultList::OnSize(UINT /*type*/, CSize /*size*/)
{
    UpdateScrollRange();
}

// 键盘事件：焦点在列表时，功能键/组合键转发给父窗口处理
LRESULT CResultList::OnKeyDownMsg(UINT /*uMsg*/, WPARAM wParam, LPARAM lParam,
                                  BOOL& bHandled)
{
    switch (wParam)
    {
    case VK_UP:
    case VK_DOWN:
    case VK_RETURN:
    case VK_ESCAPE:
    case VK_TAB:
    case VK_F5:
        ::SendMessage(GetParent(), WM_KEYDOWN, wParam, lParam);
        return 0;   // 已处理
    default:
        if (IsCtrlPressed())   // 双通道检测，覆盖两种按键时序
        {
            // 转发父窗口会处理的 Ctrl 组合（Ctrl+D / Ctrl+0..9）
            ::SendMessage(GetParent(), WM_KEYDOWN, wParam, lParam);
            return 0;
        }
        break;
    }
    bHandled = FALSE;
    return 0;
}

void CResultList::NotifySelectionChanged()
{
    ::SendMessage(GetParent(), WM_ALMRUN_LIST_SELCHANGED, 0, 0);
}
