// PluginMgrDlg.h - 插件管理对话框（宿主侧）
//
// 参数配置 →「插件 管理...」：列出 plugins\ 下发现的全部插件（含已禁用/
// 加载失败），勾选 = 启用位。改动写入 ALMRun.ini [plugins]，点「关闭」时
// 由调用方（ConfigDlg）触发 ReloadIfDirty 即时生效。
// 控件全部代码创建（统一像素布局 + CDlgSkin，风格对齐 ConfigDlg）。
#pragma once

#include "stdafx.h"
#include "DlgSkin.h"
#include "resource.h"

#include <vector>

class CPluginMgrDlg : public CDialogImpl<CPluginMgrDlg>
{
public:
    enum { IDD = IDD_PLUGINMGR };

    // 代码创建的控件 ID
    enum
    {
        IDC_PM_LIST  = 0x3101,   // 插件状态列表（ListView，带复选框）
        IDC_PM_HINT  = 0x3102,   // 底部说明文字
        IDC_PM_CLOSE = 0x3103,   // 关闭
        IDC_PM_RELOAD = 0x3104,  // 立即重载
    };

    BEGIN_MSG_MAP(CPluginMgrDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDC_PM_CLOSE, OnCloseCmd)
        COMMAND_ID_HANDLER(IDC_PM_RELOAD, OnReloadCmd)
        COMMAND_ID_HANDLER(IDCANCEL, OnCloseCmd)   // ESC 等同关闭
        MESSAGE_HANDLER(WM_ALMRUN_THEMECHANGED, OnThemeChanged)
        NOTIFY_HANDLER(IDC_PM_LIST, LVN_ITEMCHANGED, OnItemChanged)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORLISTBOX, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
        MSG_WM_CLOSE(OnClose)
    END_MSG_MAP()

    // 若勾选状态有变化：立即重载插件并返回 true（调用方无需再 ApplyAll）
    bool Reloaded() const { return m_reloaded; }

private:
    CDlgSkin m_skin;
    CListViewCtrl m_list;
    bool m_reloaded = false;   // 本次对话框内发生了插件重载（置脏 → 调用方跳过 ApplyAll）
    bool m_updating = false;   // 刷新列表时的防递归标记

    BOOL OnInitDialog(HWND wndFocus, LPARAM lInitParam);
    void OnClose();
    LRESULT OnCloseCmd(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/);
    LRESULT OnReloadCmd(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                        BOOL& /*bHandled*/);
    LRESULT OnItemChanged(int /*idCtrl*/, LPNMHDR pnmh, BOOL& /*bHandled*/);
    LRESULT OnThemeChanged(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/,
                           BOOL& /*bHandled*/);
    BOOL OnEraseBkgnd(CDCHandle dc);
    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam,
                       BOOL& /*bHandled*/);

    void Populate();   // 从 CPluginHost::GetStatus() 填充列表
    void ApplyListTheme();
    void ReloadPlugins();   // 置脏时 UnloadAll+LoadAll，然后重填列表
};
