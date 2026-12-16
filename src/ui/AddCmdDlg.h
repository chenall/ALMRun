// AddCmdDlg.h - 添加/编辑命令对话框（D3）
#pragma once

#include "stdafx.h"
#include "Command.h"
#include "HotkeyCtrl.h"
#include "PluginHost.h"
#include "GestureSeq.h"
#include "DlgSkin.h"
#include "LuaEngine.h"
#include "resource.h"

#include <atomic>
#include <memory>

class CAddCmdDlg : public CDialogImpl<CAddCmdDlg>
{
public:
    enum { IDD = IDD_ADDCMD };

    BEGIN_MSG_MAP(CAddCmdDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDC_BTN_BROWSE, OnBrowse)
        COMMAND_ID_HANDLER(IDC_BTN_GESTURE, OnGestureBtn)
        COMMAND_ID_HANDLER(IDC_BTN_PARAMHELP, OnParamHelp)
        COMMAND_ID_HANDLER(IDC_CHK_LUA, OnLuaChecked)
        COMMAND_ID_HANDLER(IDC_BTN_LUATEST, OnLuaTest)
        COMMAND_ID_HANDLER(IDC_BTN_OK, OnOk)
        COMMAND_ID_HANDLER(IDC_BTN_CANCEL, OnCancel)
        COMMAND_ID_HANDLER(IDCANCEL, OnCancel)   // 支持 ESC 退出
        MESSAGE_HANDLER(WM_ALMRUN_LUATEST_DONE, OnLuaTestDone)   // 测试线程回传结果
        MSG_WM_CONTEXTMENU(OnContextMenu)   // 手势按钮右键 = 清除（同热键控件语义）
        MSG_WM_DESTROY(OnDestroy)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
    END_MSG_MAP()

    void SetCommand(const CCommand& cmd) { m_cmd = cmd; }
    const CCommand& GetCommand() const { return m_cmd; }

private:
    CCommand   m_cmd;
    CHotkeyCtrl m_hk;   // 热键录制控件（复用配置界面的录制逻辑）
    CString m_gesture;        // 鼠标手势当前值（与热键同级：任一非空即可启动该命令；
                              // 录制交互在 gesture 插件内，见 OnGestureBtn）
    CDlgSkin   m_skin;
    CFont      m_fontLua;   // Lua 编辑框等宽字体（析构自动释放）

    // Lua 测试工作线程（detach）与对话框生命周期不同步，需显式协同：
    // alive 令牌在对话框销毁时置 false，线程据此放弃回传，避免向已销毁
    // （甚至句柄被复用）的窗口投递消息、也避免堆负载泄漏。
    std::shared_ptr<std::atomic<bool>> m_luaTestAlive;
    std::atomic<bool> m_luaTestRunning{ false };   // 连点测试按钮时丢弃重复请求

    void OnDestroy();   // 销毁：置停存活令牌 + 回收未派发的测试结果负载

    BOOL OnEraseBkgnd(CDCHandle dc);
    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam,
                       BOOL& /*bHandled*/);

    BOOL OnInitDialog(HWND wndFocus, LPARAM lInitParam);
    LRESULT OnGestureBtn(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                         BOOL& /*bHandled*/);
    void OnContextMenu(HWND hWnd, CPoint pt);
    void UpdateGestureBtnText();   // 手势按钮文字 = 箭头形式 / 占位提示
    LRESULT OnBrowse(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/);
    LRESULT OnParamHelp(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                        BOOL& /*bHandled*/);
    LRESULT OnLuaChecked(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                         BOOL& /*bHandled*/);
    LRESULT OnLuaTest(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                      BOOL& /*bHandled*/);
    LRESULT OnLuaTestDone(UINT uMsg, WPARAM wParam, LPARAM lParam,
                          BOOL& /*bHandled*/);
    LRESULT OnOk(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                 BOOL& /*bHandled*/);
    LRESULT OnCancel(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/);
    bool IsLuaMode() const;
    void ApplyLuaMode();   // 根据勾选状态切换路径/Lua 编辑区显隐
    void LayoutHeight();   // 按模式调整对话框高度与确定/取消位置
    void Collect();
};
