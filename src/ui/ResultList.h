// ResultList.h - 自绘结果列表（B3）
// 完全自绘：条目（图标/名称/描述/来源徽标/快捷键角标/选中蓝条/悬停）；列表扁平无分组头
// 数据由 MainFrame 过滤后通过 SetEntries 注入
#pragma once

#include "stdafx.h"
#include "Command.h"
#include <memory>
#include "Theme.h"

#include <vector>

// 列表条目来源类型
enum CmdSrc
{
    kSrcNormal = 0,   // 本地命令（普通）
    kSrcEverything,   // Everything 搜索（名称高亮绿 + 描述 [E] 前缀）
    kSrcPlugin,       // Lua plugin_command 动态命令（描述 [插件] 前缀）
    kSrcLua,          // Lua addCommand 注册的命令（描述 [L] 前缀，与命令管理器一致）
};

// 列表条目：命令项（列表已扁平化，无分组头；来源靠 src 徽标区分）
struct CResultEntry
{
    const CCommand* cmd = NULL;    // 命令项指针（属于 MainFrame 持有的命令列表）
    std::shared_ptr<CCommand> ownedCmd;  // 插件动态命令：自身持有所有权（cmd 指向 ownedCmd.get()），生命周期随条目
    CmdSrc      src = kSrcNormal;  // 来源类型（决定高亮色与描述前缀）
    int         evIndex = -1;     // Everything 命令在 m_evCommands 中的索引（-1 非 Everything 项）
};

// 列表事件（通过 WM_ALMRUN_* 通知父窗口）
#define WM_ALMRUN_LIST_SELCHANGED (WM_APP + 30)   // 选择变化
#define WM_ALMRUN_LIST_ACTIVATE   (WM_APP + 31)   // 激活（双击/Enter）

class CResultList : public CWindowImpl<CResultList>
{
public:
    DECLARE_WND_CLASS(_T("ALMRun_ResultList"))

    enum
    {
        kIconSize = 34,     // 图标尺寸
    };

    BEGIN_MSG_MAP(CResultList)
        MSG_WM_PAINT(OnPaint)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MSG_WM_LBUTTONDOWN(OnLButtonDown)
        MSG_WM_SETFOCUS(OnSetFocus)
        MSG_WM_LBUTTONDBLCLK(OnLButtonDblClk)
        MSG_WM_RBUTTONUP(OnRButtonUp)
        MSG_WM_MOUSEMOVE(OnMouseMove)
        MSG_WM_MOUSELEAVE(OnMouseLeave)
        MSG_WM_SIZE(OnSize)
        MESSAGE_HANDLER(WM_KEYDOWN, OnKeyDownMsg)
    END_MSG_MAP()

    BOOL CreateList(HWND hParent, int x, int y, int w, int h)
    {
        DWORD style = WS_CHILD | WS_VISIBLE | WS_VSCROLL;
        CRect rc(x, y, x + w, y + h);
        return Create(hParent, rc, NULL, style, 0, 0U) != NULL;
    }

    // 焦点伙伴（搜索框）：列表获得焦点时立即转回，保证输入焦点永远在搜索框
    void SetFocusPartner(HWND hSearch) { m_focusPartner = hSearch; }

    // ---- 数据 ----
    void SetEntries(const std::vector<CResultEntry>& entries)
    {
        m_entries = entries;
        if (m_sel >= 0 && m_sel >= static_cast<int>(m_entries.size()))
            m_sel = -1;
        if (m_sel < 0)
            SelectFirstCommand();
        UpdateScrollRange();
        Invalidate();
        NotifySelectionChanged();
    }

    const std::vector<CResultEntry>& GetEntries() const { return m_entries; }

    // ---- 图标源（MainFrame 管理的 ImageList）----
    void SetImageList(HIMAGELIST hil) { m_hil = hil; }

    // ---- 选中管理 ----
    int  GetSelectedIndex() const { return m_sel; }
    const CCommand* GetSelectedCommand() const
    {
        if (m_sel < 0 || m_sel >= static_cast<int>(m_entries.size()))
            return NULL;
        return m_entries[m_sel].cmd;
    }
    void MoveSelection(int delta);          // 键盘 ↑↓
    void SelectFirstCommand();              // 选中第一条命令项
    void SetSelected(int index);
    void ScrollBy(int lines);               // 滚轮

    // 条目 → 屏幕矩形（供父窗口定位等）
    int  EntryTop(int index) const;         // 相对列表顶部的 Y
    // 可视区顶部第一条命令项，用于数字键相对定位与角标显示；无则返回 -1
    int  GetTopCommandIndex() const;
    // 数字索引模式：false=1..9,0（1键=第1条, 0键=第10条） true=0..9（0键=第1条）
    void SetIndexFrom0to9(bool v) { m_indexFrom0to9 = v; }
    // 键盘事件（焦点在列表时转发给父窗口处理导航/启动/Ctrl+D 等）
    LRESULT OnKeyDownMsg(UINT uMsg, WPARAM wParam, LPARAM lParam,
                         BOOL& bHandled);

    // 更新滚动范围
    void UpdateScrollRange();
    // 确保条目可见（自动滚动）
    void EnsureVisible(int index);
    // 内容总高度
    int  TotalContentHeight() const;

private:
    std::vector<CResultEntry> m_entries;
    HIMAGELIST m_hil = NULL;

    int  m_sel = -1;
    int  m_scrollY = 0;       // 已滚动像素
    int  m_hover = -1;        // 悬停条目
    int  m_visibleH = 0;
    bool m_indexFrom0to9 = false;   // 数字索引模式（默认 1..9,0）

    // 绘制
    void OnPaint(CDCHandle dc);
    BOOL OnEraseBkgnd(CDCHandle dc);
    void OnLButtonDown(UINT nFlags, CPoint pt);
    void OnSetFocus(CWindow wndOld);
    HWND m_focusPartner = NULL;   // 焦点伙伴（搜索框）句柄
    void OnLButtonDblClk(UINT nFlags, CPoint pt);
    void OnRButtonUp(UINT nFlags, CPoint pt);   // 右键：定位并弹上下文菜单
    void OnMouseMove(UINT nFlags, CPoint pt);
    void OnMouseLeave();
    void OnSize(UINT type, CSize size);

    int  HitTest(CPoint pt) const;   // 返回条目索引（-1 表示空白区）
    void NotifySelectionChanged();

    // 绘制单条
    void DrawItem(CDCHandle dc, int y, const CResultEntry& e, bool selected,
                  bool hover, const CTheme& t, int keyIndex);
    void DrawBadge(CDCHandle dc, const CRect& rc, const CCommand& cmd,
                   const CTheme& t);   // 图标或首字母徽标
};
