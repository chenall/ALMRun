// GestureRulesDlg.h - 手势「例外程序」规则对话框
//
// 用途：解决「目标软件自带鼠标手势」的冲突 —— 对指定窗口让位。
//   action = 0 禁用手势     ：连按下都不吞，目标程序 100% 原生行为
//   action = 1 仅辅助键启用 ：平时归它，按住辅助键归我们
//   action = 2 始终启用     ：白名单模式下覆盖默认禁用
//
// 规则编辑在 GestureConfig::rules 的副本上进行，点「确定」才写回。
// 拾取器（Finder Tool）：SetCapture + 桌面 DC 的 R2_NOT 高亮框（Spy++ 同款），
// 同一矩形画两次即擦除，不依赖额外窗口。
#pragma once

#include "stdafx.h"
#include "MouseGesture.h"
#include "DlgSkin.h"
#include "resource.h"

#define IDGR_LIST       0x3100
#define IDGR_MODE_BL    0x3101
#define IDGR_MODE_WL    0x3102
#define IDGR_ADD        0x3103
#define IDGR_APPLY      0x3104
#define IDGR_DEL        0x3105
#define IDGR_UP         0x3106
#define IDGR_DOWN       0x3107
#define IDGR_PICK       0x3108
#define IDGR_CUR        0x3109
#define IDGR_EDT_PROC   0x310A
#define IDGR_EDT_CLS    0x310B
#define IDGR_EDT_TITLE  0x310C
#define IDGR_CMB_ACTION 0x310D
#define IDGR_CHK_EN     0x310E
#define IDGR_INFO       0x310F
#define IDGR_OK         0x3110
#define IDGR_CANCEL     0x3111

// 拾取启动消息（对话框私有；延后到按钮按下处理完成后执行 SetCapture）
#define GRM_PICK_START  (WM_APP + 79)

// 「按住拖动拾取」按钮的按下监视器。
//
// 为什么不用 WM_PARENTNOTIFY：带视觉主题的 BUTTON 其主题子类过程在内部处理
// WM_LBUTTONDOWN，不走到 DefWindowProc 发 PARENTNOTIFY 那一步 —— 父窗口侧
// 旁听在 Win10/11 上实测收不到，两轮修复均因此落空。
//
// 为什么不用 CContainedWindow：它复用对话框的消息映射（ALT_MSG_MAP 段），
// 与对话框共享 ProcessWindowMessage 状态。这里改用 CWindowImpl 自带
// 【独立消息映射】，零共享状态，只挂 MESSAGE_HANDLER（不碰 crack 宏的
// SetMsgHandled/IsMsgHandled），SubclassWindow 换过程后按下事件 100% 到达；
// bHandled=FALSE 让按钮正常走按下流程，按钮外观/行为零改变。
// 析构自动反子类化（CWindowImplBaseT 保证；窗口销毁时 ATL 在 WM_NCDESTROY
// 里也会复位 m_hWnd / m_pfnSuperWindowProc，两条路都安全）。
class CPickButtonHook : public CWindowImpl<CPickButtonHook>
{
public:
    HWND m_hOwner = NULL;   // 通知目标（规则对话框）

    BEGIN_MSG_MAP(CPickButtonHook)
        MESSAGE_HANDLER(WM_LBUTTONDOWN, OnDown)
    END_MSG_MAP()

    LRESULT OnDown(UINT, WPARAM, LPARAM, BOOL& bHandled)
    {
        if (m_hOwner != NULL)
            ::PostMessage(m_hOwner, GRM_PICK_START, 0, 0);
        bHandled = FALSE;   // 不吞：按钮照常按下，必要时仍可走 BN_CLICKED 兜底
        return 0;
    }
};

class CGestureRulesDlg : public CDialogImpl<CGestureRulesDlg>
{
public:
    enum { IDD = IDD_GESTURE_RULES };

    explicit CGestureRulesDlg(GestureConfig& cfg)
        : m_cfg(cfg), m_rules(cfg.rules), m_mode(cfg.ruleMode) {}

    BEGIN_MSG_MAP(CGestureRulesDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        MESSAGE_HANDLER(GRM_PICK_START, OnPickStart)
        COMMAND_ID_HANDLER(IDGR_ADD, OnAdd)
        COMMAND_ID_HANDLER(IDGR_APPLY, OnApply)
        COMMAND_ID_HANDLER(IDGR_DEL, OnDelete)
        COMMAND_ID_HANDLER(IDGR_UP, OnMoveUp)
        COMMAND_ID_HANDLER(IDGR_DOWN, OnMoveDown)
        COMMAND_ID_HANDLER(IDGR_PICK, OnPick)      // 键盘激活（空格）兜底
        COMMAND_ID_HANDLER(IDGR_CUR, OnCurrent)
        COMMAND_ID_HANDLER(IDGR_MODE_BL, OnMode)
        COMMAND_ID_HANDLER(IDGR_MODE_WL, OnMode)
        COMMAND_ID_HANDLER(IDGR_OK, OnOk)
        COMMAND_ID_HANDLER(IDGR_CANCEL, OnCancelCmd)
        // 标准 ID：ESC → IDCANCEL、回车 → IDOK 由 IsDialogMessage 转换后发到这里。
        // 缺这两条时 ESC 完全无反应（本对话框的按钮是自定义 ID）。
        COMMAND_ID_HANDLER(IDOK, OnOk)
        COMMAND_ID_HANDLER(IDCANCEL, OnCancelCmd)
        // 标题栏 X / Alt+F4：必须走 EndDialog。
        // 否则 WM_CLOSE 落到 DefWindowProc → 直接 DestroyWindow，窗口没了但
        // ATL 模态循环的 m_bModal 仍为 true、父窗口仍被 Disable → 整个程序卡死。
        MSG_WM_CLOSE(OnClose)
        NOTIFY_HANDLER(IDGR_LIST, LVN_ITEMCHANGED, OnSelChanged)
        MSG_WM_MOUSEMOVE(OnMouseMove)
        MSG_WM_LBUTTONDOWN(OnLButtonDown)
        MSG_WM_LBUTTONUP(OnLButtonUp)
        MSG_WM_SETCURSOR(OnSetCursor)
        MSG_WM_CAPTURECHANGED(OnCaptureChanged)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
    END_MSG_MAP()

private:
    static const TCHAR* ActionName(int a)
    {
        switch (a)
        {
        case GRULE_NEEDMOD: return _T("仅按住辅助键时启用");
        case GRULE_ENABLE:  return _T("始终启用");
        default:            return _T("禁用手势（完全放行）");
        }
    }

    // 空值占位。注意：不能写成 `s.IsEmpty() ? _T("(任意)") : s` —— 三元两侧
    // 一个是 const wchar_t[]、一个是 CString，结果类型有歧义（两者都能转成
    // CString 或 LPCTSTR），MSVC 在 InsertItem/SetItemText 的重载解析中会报错。
    static CString OrAny(const CString& s)
    {
        return s.IsEmpty() ? CString(_T("(任意)")) : s;
    }

    GestureConfig&             m_cfg;
    std::vector<CGestureRule>  m_rules;   // 副本：取消时不写回
    int                        m_mode;
    CListViewCtrl              m_list;
    // 「按住拖动拾取」按钮按下监视器（独立 CWindowImpl 挂钩，见类注释）
    CPickButtonHook            m_pickHook;
    CDlgSkin                   m_skin;
    bool                       m_picking  = false;
    HWND                       m_pickHwnd = NULL;

    // ---- 控件创建辅助 ----
    void CreateBtn(UINT id, int x, int y, int w, int h, LPCTSTR text, DWORD extra = 0)
    {
        ::CreateWindowEx(0, _T("BUTTON"), text,
                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | extra,
                         Theme::S(x), Theme::S(y), Theme::S(w), Theme::S(h),
                         m_hWnd, reinterpret_cast<HMENU>((UINT_PTR)id),
                         _Module.GetResourceInstance(), NULL);
    }
    void CreateStatic(UINT id, int x, int y, int w, int h, LPCTSTR text)
    {
        ::CreateWindowEx(0, _T("STATIC"), text,
                         WS_CHILD | WS_VISIBLE | SS_LEFT | SS_EDITCONTROL,
                         Theme::S(x), Theme::S(y), Theme::S(w), Theme::S(h),
                         m_hWnd, reinterpret_cast<HMENU>((UINT_PTR)id),
                         _Module.GetResourceInstance(), NULL);
    }
    void CreateEdit(UINT id, int x, int y, int w, int h)
    {
        ::CreateWindowEx(WS_EX_CLIENTEDGE, _T("EDIT"), _T(""),
                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                         Theme::S(x), Theme::S(y), Theme::S(w), Theme::S(h),
                         m_hWnd, reinterpret_cast<HMENU>((UINT_PTR)id),
                         _Module.GetResourceInstance(), NULL);
    }

    BOOL OnInitDialog(HWND, LPARAM)
    {
        m_skin.BeginDpi(m_hWnd);
        // 窗口尺寸 = 内容 + 边距 + 非客户区（标题栏+边框，随 DPI/主题变化）。
        // 高度不能写死总高（曾用 440）：按钮位于客户区 y=400..426，总高 440 时
        // 标题栏吃掉 ~30px，按钮被挤出可视区。宽度同理：SetWindowPos 设的是外框
        // 尺寸，若只给 S(560)，客户区 = 560-16 = 544，最右控件右界 548 会被裁 4px
        // （list/表头/白名单 radio/说明 static 实测 CLIPPED）。两者都要加 chrome。
        CRect rcW, rcC;
        GetWindowRect(&rcW);
        GetClientRect(&rcC);
        const int cxChrome = rcW.Width()  - rcC.Width();
        const int cyChrome = rcW.Height() - rcC.Height();
        ::SetWindowPos(m_hWnd, NULL, 0, 0,
                       Theme::S(560) + cxChrome,
                       Theme::S(426) + Theme::S(14) + cyChrome,
                       SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        CenterWindow();

        // 模式（标签控制在各自宽度内：全角 ~12px/字 + 单选圈 ~20px，勿超）
        CreateBtn(IDGR_MODE_BL, 12, 10, 250, 18,
                  _T("黑名单（除下列规则外全部启用）"),
                  BS_AUTORADIOBUTTON | WS_GROUP);
        CreateBtn(IDGR_MODE_WL, 276, 10, 272, 18,
                  _T("白名单（仅下列规则命中启用）"),
                  BS_AUTORADIOBUTTON);
        ::CheckDlgButton(m_hWnd, IDGR_MODE_BL, m_mode == 0 ? BST_CHECKED : BST_UNCHECKED);
        ::CheckDlgButton(m_hWnd, IDGR_MODE_WL, m_mode == 1 ? BST_CHECKED : BST_UNCHECKED);

        // 规则列表
        // 位置/尺寸直接给在 Create 里（本 WTL 版本无全局 rcDefault，只有
        // CWindowImpl 的静态成员，对话框类里不可用），与 ConfigDlg 做法一致
        CRect rcList(Theme::S(12), Theme::S(32), Theme::S(548), Theme::S(208));
        m_list.Create(m_hWnd, rcList, NULL,
                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER |
                          LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                          LVS_NOSORTHEADER,
                      0, IDGR_LIST);
        if (m_list.IsWindow())
        {
            m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT |
                                            LVS_EX_CHECKBOXES |
                                            LVS_EX_DOUBLEBUFFER);
            m_list.InsertColumn(0, _T("进程名"), LVCFMT_LEFT, Theme::S(140));
            m_list.InsertColumn(1, _T("窗口类名"), LVCFMT_LEFT, Theme::S(140));
            m_list.InsertColumn(2, _T("标题包含"), LVCFMT_LEFT, Theme::S(110));
            m_list.InsertColumn(3, _T("动作"), LVCFMT_LEFT, Theme::S(120));
        }

        CreateBtn(IDGR_ADD,   12,  214, 56, 24, _T("添加"));
        CreateBtn(IDGR_APPLY, 74,  214, 72, 24, _T("应用修改"));
        CreateBtn(IDGR_DEL,   152, 214, 56, 24, _T("删除"));
        CreateBtn(IDGR_UP,    214, 214, 50, 24, _T("上移"));
        CreateBtn(IDGR_DOWN,  270, 214, 50, 24, _T("下移"));
        CreateBtn(IDGR_PICK,  326, 214, 92, 24, _T("按住拖动拾取"));
        CreateBtn(IDGR_CUR,   424, 214, 100, 24, _T("取当前窗口"));
        // 按下监视：独立 CWindowImpl 挂钩（不碰对话框映射），按下即通知启动拖动
        m_pickHook.m_hOwner = m_hWnd;
        m_pickHook.SubclassWindow(::GetDlgItem(m_hWnd, IDGR_PICK));

        CreateStatic(0, 12,  244, 110, 18, _T("进程名（*? 通配）"));
        CreateStatic(0, 132, 244, 100, 18, _T("窗口类名"));
        CreateStatic(0, 242, 244, 100, 18, _T("标题子串"));
        CreateStatic(0, 352, 244, 90,  18, _T("动作"));
        CreateEdit(IDGR_EDT_PROC,  12,  262, 110, 22);
        CreateEdit(IDGR_EDT_CLS,   132, 262, 100, 22);
        CreateEdit(IDGR_EDT_TITLE, 242, 262, 100, 22);
        ::CreateWindowEx(0, _T("COMBOBOX"), _T(""),
                         WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                             CBS_DROPDOWNLIST | WS_VSCROLL,
                         Theme::S(352), Theme::S(262), Theme::S(90), Theme::S(130),
                         m_hWnd, reinterpret_cast<HMENU>((UINT_PTR)IDGR_CMB_ACTION),
                         _Module.GetResourceInstance(), NULL);
        {
            CComboBox cb(::GetDlgItem(m_hWnd, IDGR_CMB_ACTION));
            for (int i = 0; i <= GRULE_ENABLE; ++i)
                cb.AddString(ActionName(i));
            cb.SetCurSel(0);
        }
        CreateBtn(IDGR_CHK_EN, 452, 262, 80, 22, _T("启用此规则"),
                  BS_AUTOCHECKBOX);
        ::CheckDlgButton(m_hWnd, IDGR_CHK_EN, BST_CHECKED);

        CreateStatic(0, 12, 292, 536, 36,
            _T("进程名与窗口类名支持 * ? 通配，留空 = 匹配任意；标题为子串包含。\r\n未命中规则时按上方模式处理。"));
        CreateStatic(IDGR_INFO, 12, 332, 536, 44, _T(""));

        CreateBtn(IDGR_OK,     396, 400, 66, 26, _T("确定"));
        CreateBtn(IDGR_CANCEL, 470, 400, 66, 26, _T("取消"));

        FillList();
        UpdateInfo(GestureWindowFromCursor());
        return TRUE;
    }

    void FillList()
    {
        if (!m_list.IsWindow())
            return;
        m_list.DeleteAllItems();
        for (size_t i = 0; i < m_rules.size(); ++i)
        {
            const CGestureRule& r = m_rules[i];
            const int n = m_list.InsertItem((int)i, OrAny(r.process));
            m_list.SetItemText(n, 1, OrAny(r.cls));
            m_list.SetItemText(n, 2, r.title);
            m_list.SetItemText(n, 3, ActionName(r.action));
            m_list.SetCheckState(n, r.enabled);
        }
    }

    int CurSel() const
    {
        if (!m_list.IsWindow())
            return -1;
        return m_list.GetSelectedIndex();
    }

    bool ReadEdit(CGestureRule& r)
    {
        CString proc, cls, title;
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_PROC)).GetWindowText(proc);
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_CLS)).GetWindowText(cls);
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_TITLE)).GetWindowText(title);
        proc.Trim(); cls.Trim(); title.Trim();
        if (proc.IsEmpty() && cls.IsEmpty() && title.IsEmpty())
            return false;   // 全空规则无意义（会匹配所有窗口）
        r.process = proc;
        r.process.MakeLower();
        r.cls   = cls;
        r.title = title;
        CComboBox cb(::GetDlgItem(m_hWnd, IDGR_CMB_ACTION));
        r.action = (int)cb.GetCurSel();
        if (r.action < GRULE_DISABLE || r.action > GRULE_ENABLE)
            r.action = GRULE_DISABLE;
        r.enabled = (::IsDlgButtonChecked(m_hWnd, IDGR_CHK_EN) == BST_CHECKED);
        return true;
    }

    void LoadToEdit(const CGestureRule& r)
    {
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_PROC)).SetWindowText(r.process);
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_CLS)).SetWindowText(r.cls);
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_TITLE)).SetWindowText(r.title);
        CComboBox cb(::GetDlgItem(m_hWnd, IDGR_CMB_ACTION));
        cb.SetCurSel(r.action);
        ::CheckDlgButton(m_hWnd, IDGR_CHK_EN, r.enabled ? BST_CHECKED : BST_UNCHECKED);
    }

    // 编辑框内容是否与当前选中规则不一致（改了但没点「应用修改」）
    // 注意：m_rules[].process 存的是小写化后的值，比较前同样小写化
    bool EditDirty() const
    {
        const int n = CurSel();
        if (n < 0 || n >= (int)m_rules.size())
            return false;
        CString proc, cls, title;
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_PROC)).GetWindowText(proc);
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_CLS)).GetWindowText(cls);
        CWindow(::GetDlgItem(m_hWnd, IDGR_EDT_TITLE)).GetWindowText(title);
        proc.Trim(); cls.Trim(); title.Trim();
        CString procLower = proc;
        procLower.MakeLower();
        if (procLower != m_rules[n].process)  return true;
        if (cls   != m_rules[n].cls)          return true;
        if (title != m_rules[n].title)        return true;
        CComboBox cb(::GetDlgItem(m_hWnd, IDGR_CMB_ACTION));
        if ((int)cb.GetCurSel() != m_rules[n].action) return true;
        const bool chk = (::IsDlgButtonChecked(m_hWnd, IDGR_CHK_EN) == BST_CHECKED);
        if (chk != m_rules[n].enabled)        return true;
        return false;
    }

    // ---- 当前窗口信息 / 命中测试 ----
    void UpdateInfo(HWND hwnd)
    {
        CString proc, cls, title;
        GestureWindowInfo(hwnd, proc, cls, title);
        int hit = -1;
        for (size_t i = 0; i < m_rules.size() && hit < 0; ++i)
        {
            if (!m_rules[i].enabled)
                continue;
            if (GestureRuleMatch(m_rules[i], proc, cls, title))
                hit = (int)i;
        }
        CString s;
        if (hwnd == NULL)
            s = _T("当前窗口：（取不到）");
        else
            s.Format(_T("当前窗口：%s ｜ 类名：%s ｜ 标题：%s"),
                     proc.IsEmpty() ? _T("(未知)") : (LPCTSTR)proc,
                     cls.IsEmpty() ? _T("(无)") : (LPCTSTR)cls,
                     title.IsEmpty() ? _T("(无标题)") : (LPCTSTR)title);
        if (hit >= 0)
        {
            CString t;
            t.Format(_T("\r\n命中规则 #%d → %s"), hit + 1, ActionName(m_rules[hit].action));
            s += t;
        }
        else
        {
            s += (m_mode == 1) ? _T("\r\n未命中规则 → 白名单模式下：禁用手势")
                               : _T("\r\n未命中规则 → 黑名单模式下：启用手势");
        }
        ::SetDlgItemText(m_hWnd, IDGR_INFO, s);
    }

    void FillFromWindow(HWND hwnd)
    {
        CString proc, cls, title;
        GestureWindowInfo(hwnd, proc, cls, title);
        ::SetDlgItemText(m_hWnd, IDGR_EDT_PROC, proc);
        ::SetDlgItemText(m_hWnd, IDGR_EDT_CLS, cls);
        ::SetDlgItemText(m_hWnd, IDGR_EDT_TITLE, title);
        UpdateInfo(hwnd);
    }

    // ---- 拾取器（Finder Tool）----
    // 桌面 DC + R2_NOT：同一矩形画两次即恢复，无需额外窗口
    static void DrawPickRect(HWND hwnd)
    {
        if (!::IsWindow(hwnd))
            return;
        CRect rc;
        ::GetWindowRect(hwnd, &rc);
        HDC hdc = ::GetDC(NULL);
        if (hdc == NULL)
            return;
        HPEN pen = ::CreatePen(PS_SOLID, 3, RGB(255, 0, 0));
        HGDIOBJ oldPen = ::SelectObject(hdc, pen);
        HGDIOBJ oldBr = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
        ::SetROP2(hdc, R2_NOT);
        ::Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
        ::SelectObject(hdc, oldBr);
        ::SelectObject(hdc, oldPen);
        ::DeleteObject(pen);
        ::ReleaseDC(NULL, hdc);
    }

    void StartPick()
    {
        if (m_picking)
            return;
        m_picking = true;
        m_pickHwnd = NULL;
        SetCapture();
        // 提示：按钮文字变化；状态行由下面的 UpdatePick 统一设置
        //（按下瞬间光标在按钮上 → UpdatePick 走 NULL 分支，文本相同）
        CWindow(::GetDlgItem(m_hWnd, IDGR_PICK)).SetWindowText(_T("拖动拾取中…"));
        UpdatePick(GestureWindowFromCursor());
    }

    void UpdatePick(HWND hwnd)
    {
        // 不高亮本对话框自身/其子窗口（按下按钮瞬间光标还在按钮上）
        if (hwnd == m_hWnd || ::IsChild(m_hWnd, hwnd))
            hwnd = NULL;
        if (hwnd == m_pickHwnd)
            return;
        DrawPickRect(m_pickHwnd);   // 擦旧
        m_pickHwnd = hwnd;
        DrawPickRect(m_pickHwnd);   // 画新
        // 悬停窗口实时信息：拖动过程中状态行持续反馈
        CString proc, cls, title;
        GestureWindowInfo(hwnd, proc, cls, title);
        CString s;
        if (hwnd == NULL)
            s = _T("【拾取中】按住左键拖到目标窗口上，松开完成拾取；按 ESC 取消");
        else
        {
            CString t;
            t.Format(_T("当前：进程 %s ｜ 类名 %s ｜ 标题 %s"),
                     (LPCTSTR)OrAny(proc), (LPCTSTR)OrAny(cls), (LPCTSTR)OrAny(title));
            s = _T("【拾取中】松开左键完成拾取；ESC 取消\r\n") + t;
        }
        ::SetDlgItemText(m_hWnd, IDGR_INFO, s);
    }

    // R2_NOT 残影兜底：框画在桌面 DC 上，若擦除前目标窗口恰好局部重绘过，
    // 屏幕会残留半截框。对目标窗口强制整体重绘一次，把被画脏的区域全部还原。
    static void CleanPickResidue(HWND hwnd)
    {
        if (::IsWindow(hwnd))
            ::RedrawWindow(hwnd, NULL, NULL,
                           RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
    }

    void EndPick(bool accept)
    {
        if (!m_picking)
            return;
        m_picking = false;
        const HWND picked = m_pickHwnd;
        DrawPickRect(picked);                // 擦除
        CleanPickResidue(picked);            // P2-8：清残影
        m_pickHwnd = NULL;
        ReleaseCapture();
        RestorePickUI();
        if (accept && picked != NULL)
            FillFromWindow(picked);
    }

    // 拾取结束（无论成败）恢复按钮文字与状态行
    void RestorePickUI()
    {
        CWindow(::GetDlgItem(m_hWnd, IDGR_PICK)).SetWindowText(_T("按住拖动拾取"));
        UpdateInfo(GestureWindowFromCursor());
    }

    // ---- 消息处理 ----
    LRESULT OnAdd(WORD, WORD, HWND, BOOL&)
    {
        CGestureRule r;
        if (!ReadEdit(r))
            return 0;   // 全空：忽略（避免误加一条匹配所有窗口的规则）
        m_rules.push_back(r);
        FillList();
        m_list.SelectItem((int)m_rules.size() - 1);
        return 0;
    }

    // 把编辑框内容写入选中规则并刷新列表。成功返回 true（全空规则返回 false）。
    bool ApplyEdit()
    {
        const int n = CurSel();
        if (n < 0 || n >= (int)m_rules.size())
            return false;
        CGestureRule r;
        if (!ReadEdit(r))
            return false;
        m_rules[n] = r;
        FillList();
        m_list.SelectItem(n);
        return true;
    }

    LRESULT OnApply(WORD, WORD, HWND, BOOL&)
    {
        ApplyEdit();
        return 0;
    }

    LRESULT OnDelete(WORD, WORD, HWND, BOOL&)
    {
        const int n = CurSel();
        if (n < 0 || n >= (int)m_rules.size())
            return 0;
        m_rules.erase(m_rules.begin() + n);
        FillList();
        return 0;
    }

    LRESULT OnMoveUp(WORD, WORD, HWND, BOOL&)
    {
        const int n = CurSel();
        if (n <= 0 || n >= (int)m_rules.size())
            return 0;
        const CGestureRule t = m_rules[n];
        m_rules[n] = m_rules[n - 1];
        m_rules[n - 1] = t;
        FillList();
        m_list.SelectItem(n - 1);
        return 0;
    }

    LRESULT OnMoveDown(WORD, WORD, HWND, BOOL&)
    {
        const int n = CurSel();
        if (n < 0 || n + 1 >= (int)m_rules.size())
            return 0;
        const CGestureRule t = m_rules[n];
        m_rules[n] = m_rules[n + 1];
        m_rules[n + 1] = t;
        FillList();
        m_list.SelectItem(n + 1);
        return 0;
    }

    LRESULT OnPick(WORD, WORD, HWND, BOOL&) { StartPick(); return 0; }

    LRESULT OnCurrent(WORD, WORD, HWND, BOOL&)
    {
        FillFromWindow(GestureWindowFromCursor());
        return 0;
    }

    LRESULT OnMode(WORD, WORD, HWND, BOOL&)
    {
        m_mode = (::IsDlgButtonChecked(m_hWnd, IDGR_MODE_WL) == BST_CHECKED) ? 1 : 0;
        return 0;
    }

    LRESULT OnSelChanged(int, LPNMHDR, BOOL&)
    {
        const int n = CurSel();
        if (n >= 0 && n < (int)m_rules.size())
            LoadToEdit(m_rules[n]);
        return 0;
    }

    LRESULT OnOk(WORD, WORD, HWND, BOOL&)
    {
        EndPick(false);   // 兜底：拾取中若还能触发本命令，先释放捕获与高亮框

        // P2-7：编辑框改了但没点「应用修改」→ 给一次选择，不悄悄丢改动
        if (EditDirty())
        {
            const int id = ::MessageBox(m_hWnd,
                _T("编辑框中的规则修改尚未应用，直接确定将丢弃这些改动。\r\n\r\n")
                _T("「是」= 应用后继续    「否」= 丢弃并继续    「取消」= 返回编辑"),
                _T("手势规则"), MB_YESNOCANCEL | MB_ICONQUESTION);
            if (id == IDCANCEL)
                return 0;
            if (id == IDYES)
                ApplyEdit();
        }

        // 列表里可能直接勾选/取消过复选框：同步回数据
        for (int i = 0; i < m_list.GetItemCount() && i < (int)m_rules.size(); ++i)
            m_rules[i].enabled = (m_list.GetCheckState(i) != 0);

        // P2-2：NEEDMOD 规则在全局辅助键为「无」时永远不生效 —— 保存前提醒
        if (m_cfg.modifier == 0)
        {
            for (size_t i = 0; i < m_rules.size(); ++i)
            {
                if (m_rules[i].enabled && m_rules[i].action == GRULE_NEEDMOD)
                {
                    const int id = ::MessageBox(m_hWnd,
                        _T("存在「仅按住辅助键时启用」的规则，但全局手势未设置辅助键。\r\n")
                        _T("这些规则不会生效（手势在这些窗口永远无法启用）。\r\n\r\n仍要保存吗？\r\n")
                        _T("（可在「设置 → 手势 → 辅助键」中选择一个辅助键）"),
                        _T("手势规则"), MB_YESNO | MB_ICONWARNING);
                    if (id != IDYES)
                        return 0;   // 返回编辑：数据未写回，无副作用
                    break;
                }
            }
        }

        m_cfg.rules = m_rules;
        m_cfg.ruleMode = m_mode;
        EndDialog(IDOK);
        return 0;
    }

    LRESULT OnCancelCmd(WORD, WORD, HWND, BOOL&)
    {
        // 拾取中按 ESC：先只取消拾取（保留对话框），再按一次才关闭。
        // 注意 ESC 由 IsDialogMessage 转成 WM_COMMAND(IDCANCEL)，
        // 所以对话框的 WM_KEYDOWN 永远收不到 VK_ESCAPE —— 这条是唯一入口。
        if (m_picking)
        {
            EndPick(false);
            return 0;
        }
        EndDialog(IDCANCEL);
        return 0;
    }

    // 标题栏 X / Alt+F4：等同取消（规则是副本，不写回）
    void OnClose()
    {
        EndPick(false);
        EndDialog(IDCANCEL);
    }

    void OnMouseMove(UINT, CPoint)
    {
        if (m_picking)
            UpdatePick(GestureWindowFromCursor());
    }

    // 拖动拾取入口：CPickButtonHook 监视到按钮按下后 PostMessage 到这里。
    // 延后一拍执行 —— 此时按钮的按下处理（内部 SetCapture）已完成，
    // 对话框 SetCapture 直接把捕获抢过来，鼠标移动消息全部转给对话框。
    LRESULT OnPickStart(UINT, WPARAM, LPARAM, BOOL&)
    {
        StartPick();
        return 0;
    }

    void OnLButtonDown(UINT, CPoint)
    {
        // 两步点击兜底（见 OnLButtonUp）：按住拖动 / 空格激活 / 快速单击后
        // 停留在拾取态时，在下一次点击目标窗口完成拾取
        if (!m_picking)
        {
            SetMsgHandled(FALSE);
            return;
        }
        UpdatePick(GestureWindowFromCursor());
        EndPick(true);
    }

    // 拖动拾取：在目标窗口上松开左键 = 完成拾取。
    // 例外：光标仍在本对话框/其子窗口上松开（快速单击了按钮、没有拖动）→
    // 保持拾取态，退化为「下一步点击目标窗口生效」的两步点击兜底 ——
    // 否则快速单击会立即结束拾取且什么都没发生，按钮的键盘/点击路径也随之失效。
    void OnLButtonUp(UINT, CPoint)
    {
        if (!m_picking)
        {
            SetMsgHandled(FALSE);
            return;
        }
        const HWND under = GestureWindowFromCursor();
        if (under != NULL && (under == m_hWnd || ::IsChild(m_hWnd, under)))
        {
            ::SetDlgItemText(m_hWnd, IDGR_INFO,
                _T("【拾取中】点击目标窗口完成拾取；ESC 取消"));
            return;
        }
        EndPick(true);
    }

    // 拾取中全屏十字光标（对话框持捕获期间，WM_SETCURSOR 都发给对话框）
    BOOL OnSetCursor(CWindow, UINT, UINT)
    {
        if (m_picking)
        {
            ::SetCursor(::LoadCursor(NULL, IDC_CROSS));
            return TRUE;
        }
        SetMsgHandled(FALSE);
        return FALSE;
    }

    void OnCaptureChanged(HWND)
    {
        // 捕获被系统抢走（如弹出系统菜单）：兜底收尾，避免高亮框残留。
        // 复用 EndPick(false) —— 其中 ReleaseCapture 此时是无害的 no-op。
        if (m_picking)
            EndPick(false);
        SetMsgHandled(FALSE);
    }

    BOOL OnEraseBkgnd(CDCHandle dc)
    {
        return m_skin.OnEraseBkgnd(dc);
    }

    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM, BOOL&)
    {
        return m_skin.OnCtlColor(uMsg, wParam);
    }
};
