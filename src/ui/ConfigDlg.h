// ConfigDlg.h - 参数配置对话框（D2）
// 控件全部代码创建（统一像素布局，避免模板 DLU 与像素混用错位）
// 按原版 ALMRun 重构：顶部快捷键 + "基本配置"复选框列表 + 底部说明文字(强调色) + 关闭
// 复选框列表项仅含 WTL 已有字段与功能的配置（缺失功能项不列，避免无效勾选）
#pragma once

#include "stdafx.h"
#include "AppConfig.h"
#include "HotkeyCtrl.h"
#include "DlgSkin.h"
#include "resource.h"

// 配置对话框控件 ID（代码创建）
#define IDC_CFG_HK_TOGGLE   0x3001
#define IDC_CFG_HK_CONFIG   0x3002
#define IDC_CFG_HK_CMDMGR   0x3003
#define IDC_CFG_HK_EXIT     0x3004
#define IDC_CFG_HK_LASTITEM 0x3005
#define IDC_CFG_LIST        0x3010   // 基本配置复选框列表
#define IDC_CFG_TIP         0x3011   // 底部说明文字（强调色）
#define IDC_CFG_BTN_CLOSE   0x3030
#define IDC_CFG_SKIN_PATH   0x3031   // 皮肤路径显示
#define IDC_CFG_SKIN_BROWSE 0x3032   // 浏览皮肤
#define IDC_CFG_SKIN_CLEAR  0x3033   // 清除皮肤
#define IDC_CFG_GPLUGIN     0x3040   // 「插件 设置...」按钮（手势配置在插件内）
#define IDC_CFG_PLUGINMGR   0x3041   // 「插件 管理...」按钮（状态/启停）

class CConfigDlg : public CDialogImpl<CConfigDlg>
{
public:
    enum { IDD = IDD_CONFIG };

    CConfigDlg() {}

    // 基本配置复选框列表行索引（对齐原版 config_str 顺序，剔除缺失功能项）
    // 公开：ConfigDlg.cpp 文件级 kRows 数组需用 CFG_COUNT 作大小
    enum {
        CFG_AUTORUN = 0,     // 随系统自动启动
        CFG_TOPMOST,         // 保持窗口置顶
        CFG_TRAY,            // 显示托盘图标
        CFG_ONLYONE,         // 仅剩一项时立即执行
        CFG_FAVOURITE,       // 保存最近一次匹配
        CFG_MATCHANYWHERE,   // 从任意位置匹配关键字（compareMode: 勾=0 不勾=1）
        CFG_INDEXFROM0TO9,   // 数字序列顺序（indexFrom0to9: 勾=1(0..9) 不勾=0(1..9,0)）
        CFG_SHOWTOPTEN,      // 仅显示前10项
        CFG_ORDERBYPRE,      // 前缀匹配优先
        CFG_ORDERBYFREQ,     // 使用频率优先（组内按启动次数降序）
        CFG_WOW64,           // 禁用WOW64文件系统重定向
        CFG_SENDTO,          // 添加到"发送到"菜单
        CFG_POPUPNOTIFY,     // 主窗体弹出时播放声音
        CFG_SPACEKEY,        // 按空格键执行
        CFG_DUPCMD,          // 允许命令名重复
        CFG_SAVEWINPOS,      // 保存窗口位置
        CFG_HIDE,            // 启动时隐藏主界面（WTL 扩展）
        CFG_EVERYTHING,      // Everything 文件搜索（WTL 扩展）
        CFG_SHOWCMDLINE,     // 底部显示命令行（原版 ShowCommandLine）
        CFG_COUNT
    };

    BEGIN_MSG_MAP(CConfigDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDC_CFG_BTN_CLOSE, OnCloseCmd)
        COMMAND_ID_HANDLER(IDCANCEL, OnCloseCmd)   // 支持 ESC 退出（等同关闭，保存配置）
        COMMAND_ID_HANDLER(IDC_CFG_SKIN_BROWSE, OnBrowseSkin)
        COMMAND_ID_HANDLER(IDC_CFG_SKIN_CLEAR, OnClearSkin)
        COMMAND_ID_HANDLER(IDC_CFG_GPLUGIN, OnGesturePlugin)
        COMMAND_ID_HANDLER(IDC_CFG_PLUGINMGR, OnPluginMgr)
        MESSAGE_HANDLER(WM_ALMRUN_THEMECHANGED, OnThemeChanged)
        MESSAGE_HANDLER(WM_ALMRUN_HOTKEY_RECORDED, OnHotkeyRecorded)
        NOTIFY_HANDLER(IDC_CFG_LIST, LVN_ITEMCHANGED, OnListItemChanged)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORLISTBOX, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
        MSG_WM_CLOSE(OnClose)
    END_MSG_MAP()

private:
    CAppConfig m_cfg;
    CDlgSkin m_skin;
    CHotkeyCtrl m_hkToggle, m_hkConfig, m_hkCmdMgr, m_hkExit, m_hkLastItem;
    CListViewCtrl m_list;
    bool m_origMatchChecked = false; // 打开时“从任意位置匹配”勾选状态
    // 手势轨迹样式

    BOOL OnEraseBkgnd(CDCHandle dc);
    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam,
                       BOOL& /*bHandled*/);

    BOOL OnInitDialog(HWND wndFocus, LPARAM lInitParam);
    void OnClose();
    LRESULT OnCloseCmd(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/);
    LRESULT OnThemeChanged(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/,
                         BOOL& /*bHandled*/);
    LRESULT OnHotkeyRecorded(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/,
                             BOOL& /*bHandled*/);
    LRESULT OnListItemChanged(int /*idCtrl*/, LPNMHDR pnmh, BOOL& /*bHandled*/);
    LRESULT OnBrowseSkin(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                         BOOL& /*bHandled*/);
    LRESULT OnClearSkin(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                        BOOL& /*bHandled*/);
    LRESULT OnGesturePlugin(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                            BOOL& /*bHandled*/);
    LRESULT OnPluginMgr(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                        BOOL& /*bHandled*/);
    void OpenPage(const CString& name);   // 打开 PCF_PAGE 插件设置宿主对话框（预选插件）
    void UpdateSkinPathText();   // 刷新皮肤路径显示文本
    void ApplyListTheme();      // 复选框列表应用主题色（ListView 不走 CTLCOLOR）

    void CreateLabel(int x, int y, LPCTSTR text, int w = 90);
    void CreateHotkeyRow(int y, LPCTSTR text, CHotkeyCtrl& hk, UINT id);
    void BuildConfigList();        // 创建复选框列表并填充初值
    void SetRowCheck(int row, bool on);
    bool GetRowCheck(int row) const;
    void UpdateTip(int row);       // 更新底部说明文字
    void CollectHotkeys();
    void CollectChecks();
};

