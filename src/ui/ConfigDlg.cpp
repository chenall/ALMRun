// ConfigDlg.cpp - 参数配置实现（按原版重构：快捷键 + 复选框列表 + 说明）
#include "stdafx.h"
#include "ConfigDlg.h"
#include "Command.h"   // CCommandManager::GetConfigDir
#include "Skin.h"
#include "PluginHost.h"
#include "PluginMgrDlg.h"
#include "PluginPageDlg.h"

#include <vector>

// 基本配置项：显示文本 + 说明文字（说明对齐原版 config_tip；缺失功能项不列）
struct CfgRowDef
{
    LPCTSTR text;
    LPCTSTR tip;
};

static const CfgRowDef kRows[CConfigDlg::CFG_COUNT] = {
    { _T("随系统自动启动"),
      _T("如果选中，随系统启动而自动运行(添加一个快捷方式到启动菜单),快捷键 Ctrl+Shift+R,部份系统下也可以直接按这个快捷键快速启动") },
    { _T("保持窗口置顶"), _T("保持程序窗口置顶,默认禁用.") },
    { _T("显示托盘图标"), _T("选中时在系统托盘显示图标") },
    { _T("仅剩一项时立即执行"), _T("选中时列表只剩一项时无需按键立即执行") },
    { _T("保存最近一次匹配"), _T("如果选中，记住最近一次关键字和快捷项的对应关系") },
    { _T("从任意位置匹配关键字"),
      _T("如果未选中，从第一个字母匹配关键字\n注:设置该项会自动修改CompareMode的值.(如果有通过LUA脚本动态配置则以LUA的配置为准)") },
    { _T("数字序列顺序 = 0, 1, ..., 8, 9"),
      _T("如果未选中，编号顺序为 1, 2, ..., 9, 0") },
    { _T("仅显示前10项"), _T("选中时仅显示前10项快捷项") },
    { _T("前缀匹配优先"), _T("如果选中, 命令列表中前辍匹配的排前面") },
    { _T("使用频率优先"), _T("如果选中, 命令列表中启动次数多的排前面（与『前缀匹配优先』叠加：先按前缀命中分组，组内再按频率降序）") },
    { _T("禁用WOW64文件系统重定向"),
      _T("运行程序之前禁用系统的WOW64重定向,解决在64位系统上部份64位程序无法运行的问题") },
    { _T("添加到“发送到”菜单"), _T("如果选中，将本软件添加到“发送到”菜单") },
    { _T("主窗体弹出时播放声音"), _T("如果选中，当窗体弹出时播放声音") },
    { _T("按空格键执行"), _T("如果选中，按下空格键就启动当前条目") },
    { _T("允许命令名重复"), _T("如果选中，允许命令名称一样，否则添加命令时名称一样会失败。") },
    { _T("保存窗口位置"), _T("如果选中, 保存当前的窗口位置,下次启动还是使用同一位置而不是自动居中") },
    { _T("启动时隐藏主界面"), _T("启动时隐藏主界面，通过热键或托盘图标唤起") },
    { _T("Everything 文件搜索"), _T("启用 Everything 文件搜索扩展（需已安装 Everything）") },
    { _T("底部显示命令行"), _T("选中时在底部状态栏显示当前选中命令的完整命令行（含参数）") },
    // 「启用鼠标手势」总开关已迁至 gesture 插件自持配置（参数配置「插件 设置...」）
};

BOOL CConfigDlg::OnInitDialog(HWND /*wndFocus*/, LPARAM /*lInitParam*/)
{
    m_cfg.Load();

    // 深色换肤 + 可选毛玻璃
    m_skin.EnableAcrylicFor(m_hWnd);
    m_skin.BeginDpi(m_hWnd);   // 对话框按所在显示器 DPI 缩放（创建控件前）

    // 调整对话框为统一像素尺寸（400 x 720，容纳快捷键 + 19 项列表 + 说明 +
    // 皮肤行 + 手势轨迹行 + 触发方式行 + 关闭），并居中
    ::SetWindowPos(m_hWnd, NULL, 0, 0, Theme::S(400), Theme::S(760),
                   SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CenterWindow();

    // ---- 快捷键 ----
    CreateLabel(20, 4, _T("快捷键"), 120);
    CreateHotkeyRow(26, _T("唤起/隐藏"), m_hkToggle, IDC_CFG_HK_TOGGLE);
    CreateHotkeyRow(54, _T("参数配置"), m_hkConfig, IDC_CFG_HK_CONFIG);
    CreateHotkeyRow(82, _T("命令管理器"), m_hkCmdMgr, IDC_CFG_HK_CMDMGR);
    CreateHotkeyRow(110, _T("运行上一个"), m_hkLastItem, IDC_CFG_HK_LASTITEM);
    CreateHotkeyRow(138, _T("退出"), m_hkExit, IDC_CFG_HK_EXIT);

    // 初始热键值
    m_hkToggle.SetHotkey(m_cfg.hkToggleVk, m_cfg.hkToggleMod);
    m_hkConfig.SetHotkey(m_cfg.hkConfigVk, m_cfg.hkConfigMod);
    m_hkCmdMgr.SetHotkey(m_cfg.hkCmdMgrVk, m_cfg.hkCmdMgrMod);
    m_hkLastItem.SetHotkey(m_cfg.hkLastItemVk, m_cfg.hkLastItemMod);
    m_hkExit.SetHotkey(m_cfg.hkExitVk, m_cfg.hkExitMod);

    // ---- 基本配置（复选框列表）----
    CreateLabel(20, 170, _T("基本配置"), 120);
    BuildConfigList();

    // ---- 底部说明文字（强调色，随选中项变化；初始显示第一项）----
    ::CreateWindowEx(0, _T("STATIC"), kRows[0].tip,
                     WS_CHILD | WS_VISIBLE | SS_LEFT | SS_EDITCONTROL,
                     Theme::S(24), Theme::S(536), Theme::S(352), Theme::S(60),
                     m_hWnd, reinterpret_cast<HMENU>((UINT_PTR)IDC_CFG_TIP),
                     _Module.GetResourceInstance(), NULL);

    // ---- 自定义皮肤 ----
    CreateLabel(24, 600, _T("皮肤文件"), 70);
    ::CreateWindowEx(0, _T("STATIC"), _T(""),
                     WS_CHILD | WS_VISIBLE | SS_LEFT | SS_EDITCONTROL,
                     Theme::S(96), Theme::S(598), Theme::S(172), Theme::S(22),
                     m_hWnd, reinterpret_cast<HMENU>((UINT_PTR)IDC_CFG_SKIN_PATH),
                     _Module.GetResourceInstance(), NULL);
    ::CreateWindowEx(0, _T("BUTTON"), _T("浏览"),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(272), Theme::S(598), Theme::S(46), Theme::S(22), m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_CFG_SKIN_BROWSE),
                     _Module.GetResourceInstance(), NULL);
    ::CreateWindowEx(0, _T("BUTTON"), _T("清除"),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(322), Theme::S(598), Theme::S(46), Theme::S(22), m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_CFG_SKIN_CLEAR),
                     _Module.GetResourceInstance(), NULL);
    UpdateSkinPathText();

    // ---- 插件（配置对话框在插件自身内，按能力位枚举；管理在宿主侧）----
    CreateLabel(24, 630, _T("插件"), 70);
    ::CreateWindowEx(0, _T("BUTTON"), _T("设置..."),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(96), Theme::S(628), Theme::S(76), Theme::S(22), m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_CFG_GPLUGIN),
                     _Module.GetResourceInstance(), NULL);
    ::CreateWindowEx(0, _T("BUTTON"), _T("管理..."),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(180), Theme::S(628), Theme::S(76), Theme::S(22), m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_CFG_PLUGINMGR),
                     _Module.GetResourceInstance(), NULL);

    // 关闭按钮
    // 关闭按钮（位置：dialog 高 720 - 26 - 8 = 686，留 8 边距）
    ::CreateWindowEx(0, _T("BUTTON"), _T("关闭"),
                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                     Theme::S(200), Theme::S(686), Theme::S(66), Theme::S(26), m_hWnd,
                     reinterpret_cast<HMENU>((UINT_PTR)IDC_CFG_BTN_CLOSE),
                     _Module.GetResourceInstance(), NULL);

    return TRUE;
}

void CConfigDlg::CreateLabel(int x, int y, LPCTSTR text, int w)
{
    ::CreateWindowEx(0, _T("STATIC"), text, WS_CHILD | WS_VISIBLE | SS_LEFT,
                     Theme::S(x), Theme::S(y), Theme::S(w), Theme::S(20),
                     m_hWnd, NULL, _Module.GetResourceInstance(), NULL);
}

// 快捷键行：左侧标签 + 右侧热键框（label 与热键框顶部对齐）
void CConfigDlg::CreateHotkeyRow(int y, LPCTSTR text, CHotkeyCtrl& hk, UINT id)
{
    CreateLabel(24, y + 2, text);
    hk.CreateHotkeyCtrl(m_hWnd, Theme::S(150), Theme::S(y), Theme::S(130),
                        Theme::S(24), id);
}

void CConfigDlg::BuildConfigList()
{
    CRect rcList(Theme::S(24), Theme::S(196), Theme::S(376), Theme::S(530));
    m_list.Create(m_hWnd, rcList,
                  NULL, WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT |
                  LVS_SINGLESEL | LVS_NOCOLUMNHEADER | LVS_SHOWSELALWAYS,
                  WS_EX_CLIENTEDGE, IDC_CFG_LIST);
    m_list.SetExtendedListViewStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT |
                                    LVS_EX_DOUBLEBUFFER);
    LVCOLUMN col = { 0 };
    col.mask = LVCF_WIDTH;
    CRect rcClient;
    m_list.GetClientRect(&rcClient);
    col.cx = rcClient.Width() - Theme::S(2);   // 列宽贴合客户区，避免出现横向滚动条
    m_list.InsertColumn(0, &col);

    ApplyListTheme();   // 复选框列表配色（深色/浅色）

    for (int i = 0; i < CFG_COUNT; ++i)
        m_list.InsertItem(i, kRows[i].text);

    // 初值（勾选状态图索引：1=未勾选 2=勾选）
    SetRowCheck(CFG_AUTORUN,     m_cfg.autoRun);
    SetRowCheck(CFG_TOPMOST,     m_cfg.stayOnTop);
    SetRowCheck(CFG_TRAY,        m_cfg.showTrayIcon);
    SetRowCheck(CFG_ONLYONE,     m_cfg.executeIfOnlyOne);
    SetRowCheck(CFG_FAVOURITE,   m_cfg.rememberFavourite);
    // 记录初始值（供关闭时保留 compareMode=2 的 Lua 模式）
    m_origMatchChecked = (m_cfg.compareMode == 0);
    SetRowCheck(CFG_MATCHANYWHERE, m_origMatchChecked);           // 勾选=任意位置
    SetRowCheck(CFG_INDEXFROM0TO9, m_cfg.indexFrom0to9 == 1);     // 勾选=0..9
    SetRowCheck(CFG_SHOWTOPTEN,  m_cfg.showTopTen);
    SetRowCheck(CFG_ORDERBYPRE,  m_cfg.orderByPre);
    SetRowCheck(CFG_ORDERBYFREQ, m_cfg.orderByFrequency);
    SetRowCheck(CFG_WOW64,       m_cfg.disableWow64);
    SetRowCheck(CFG_SENDTO,      m_cfg.addToSendTo);
    SetRowCheck(CFG_POPUPNOTIFY, m_cfg.playPopupNotify);
    SetRowCheck(CFG_SPACEKEY,    m_cfg.spaceKey);
    SetRowCheck(CFG_DUPCMD,      m_cfg.duplicateCmd);
    SetRowCheck(CFG_SAVEWINPOS,  m_cfg.saveWinPos);
    SetRowCheck(CFG_HIDE,        m_cfg.hideOnStart);
    SetRowCheck(CFG_EVERYTHING,  m_cfg.everythingSearch);
    SetRowCheck(CFG_SHOWCMDLINE, m_cfg.showCommandLine);

    m_list.SetItemState(0, LVIS_SELECTED | LVIS_FOCUSED,
                        LVIS_SELECTED | LVIS_FOCUSED);
}

void CConfigDlg::SetRowCheck(int row, bool on)
{
    m_list.SetItemState(row, INDEXTOSTATEIMAGEMASK(on ? 2 : 1),
                        LVIS_STATEIMAGEMASK);
}

bool CConfigDlg::GetRowCheck(int row) const
{
    int state = (int)m_list.GetItemState(row, LVIS_STATEIMAGEMASK);
    return (state >> 12) == 2;
}

void CConfigDlg::UpdateTip(int row)
{
    if (row < 0 || row >= CFG_COUNT)
        return;
    ::SetDlgItemText(m_hWnd, IDC_CFG_TIP, kRows[row].tip);
}

void CConfigDlg::CollectHotkeys()
{
    m_hkToggle.GetHotkey(m_cfg.hkToggleVk, m_cfg.hkToggleMod);
    m_hkConfig.GetHotkey(m_cfg.hkConfigVk, m_cfg.hkConfigMod);
    m_hkCmdMgr.GetHotkey(m_cfg.hkCmdMgrVk, m_cfg.hkCmdMgrMod);
    m_hkLastItem.GetHotkey(m_cfg.hkLastItemVk, m_cfg.hkLastItemMod);
    m_hkExit.GetHotkey(m_cfg.hkExitVk, m_cfg.hkExitMod);
}

void CConfigDlg::CollectChecks()
{
    m_cfg.autoRun        = GetRowCheck(CFG_AUTORUN);
    m_cfg.stayOnTop      = GetRowCheck(CFG_TOPMOST);
    m_cfg.showTrayIcon   = GetRowCheck(CFG_TRAY);
    m_cfg.executeIfOnlyOne = GetRowCheck(CFG_ONLYONE);
    m_cfg.rememberFavourite = GetRowCheck(CFG_FAVOURITE);
    // 从任意位置匹配：仅当用户改动勾选时才改写 compareMode，
    // 否则保留原值（compareMode=2 自定义Lua 不在界面显示，手动 ini 配置仍生效）
    {
        bool cur = GetRowCheck(CFG_MATCHANYWHERE);
        if (cur != m_origMatchChecked)
            m_cfg.compareMode = cur ? 0 : 1;   // 勾选=任意位置(0)，不勾选=前缀(1)
    }
    m_cfg.indexFrom0to9  = GetRowCheck(CFG_INDEXFROM0TO9) ? 1 : 0;
    m_cfg.showTopTen     = GetRowCheck(CFG_SHOWTOPTEN);
    m_cfg.orderByPre     = GetRowCheck(CFG_ORDERBYPRE);
    m_cfg.orderByFrequency = GetRowCheck(CFG_ORDERBYFREQ);
    m_cfg.disableWow64   = GetRowCheck(CFG_WOW64);
    m_cfg.addToSendTo    = GetRowCheck(CFG_SENDTO);
    m_cfg.playPopupNotify = GetRowCheck(CFG_POPUPNOTIFY);
    m_cfg.spaceKey       = GetRowCheck(CFG_SPACEKEY);
    m_cfg.duplicateCmd   = GetRowCheck(CFG_DUPCMD);
    m_cfg.saveWinPos     = GetRowCheck(CFG_SAVEWINPOS);
    m_cfg.hideOnStart    = GetRowCheck(CFG_HIDE);
    m_cfg.everythingSearch = GetRowCheck(CFG_EVERYTHING);
    m_cfg.showCommandLine = GetRowCheck(CFG_SHOWCMDLINE);
}

LRESULT CConfigDlg::OnHotkeyRecorded(UINT /*uMsg*/, WPARAM /*wParam*/,
                                     LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    // 任一热键录制完成：全量读取
    CollectHotkeys();
    return 0;
}

LRESULT CConfigDlg::OnListItemChanged(int /*idCtrl*/, LPNMHDR pnmh,
                                      BOOL& /*bHandled*/)
{
    const NMLISTVIEW* pnmv = (const NMLISTVIEW*)pnmh;
    if (pnmv->uNewState & LVIS_SELECTED)
        UpdateTip(pnmv->iItem);
    return 0;
}

BOOL CConfigDlg::OnEraseBkgnd(CDCHandle dc) { return m_skin.OnEraseBkgnd(dc); }

LRESULT CConfigDlg::OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam,
                                BOOL& /*bHandled*/)
{
    // 底部说明文字：强调色（对齐原版粉色提示）
    if (uMsg == WM_CTLCOLORSTATIC && lParam != 0 &&
        ::GetDlgCtrlID((HWND)lParam) == IDC_CFG_TIP)
    {
        ::SetTextColor((HDC)wParam, RGB(0xFF, 0x8A, 0xC0));
        ::SetBkMode((HDC)wParam, TRANSPARENT);
        return (LRESULT)m_skin.hBg;
    }
    return m_skin.OnCtlColor(uMsg, wParam);
}

void CConfigDlg::OnClose()
{
    CollectHotkeys();
    CollectChecks();
    m_cfg.Save();
    m_cfg.ApplyAutoRun();
    m_cfg.ApplySendTo();
    EndDialog(IDOK);
}

// 「插件 设置...」统一入口（v3 起两类配置插件并存）：
//   · 弹窗式（PCF_CONFIG，旧式）：插件自弹模态配置对话框（gesture 等）；
//   · 内嵌页（PCF_PAGE，v3 推荐）：宿主「插件设置」对话框右侧容器承载
//     CreateConfigPage 建的配置页（cmdsample 演示）。
// 0 个无操作提示；1 个直开对应方式；多个弹菜单选择。弹窗式插件关闭时自行
// 写 ini，宿主随后统一 ApplyAll（RunConfig 收尾）；内嵌页改动即时写 ini。
LRESULT CConfigDlg::OnGesturePlugin(WORD /*wNotifyCode*/, WORD /*wID*/,
                                    HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    std::vector<CString> cfgNames, cfgDisp, pgNames, pgDisp;
    const size_t nCfg = CPluginHost::Get().GetConfigPlugins(cfgNames, cfgDisp);
    const size_t nPg  = CPluginHost::Get().GetConfigPages(pgNames, pgDisp);
    const size_t n = nCfg + nPg;
    if (n == 0)
    {
        // 0 个可配置插件 = plugins 目录里没有任何带 PCF_CONFIG/PCF_PAGE 的 dll
        // （常见于插件未随 exe 部署 / 加载失败）。以前直接 return，点了按钮毫无
        // 反馈，这里给出明确提示（详细信息见 ALMRUN_DEBUG 日志）。
        ::MessageBox(m_hWnd,
                     _T("未检测到可配置的插件。\n\n")
                     _T("插件需位于程序目录下的 plugins\\<名称>\\<名称>.dll，")
                     _T("并导出 AlmrunGetPlugin。\n")
                     _T("点「管理...」可查看插件加载状态与失败原因；\n")
                     _T("设置环境变量 ALMRUN_DEBUG 可在 almrun_debug.log 查看加载明细。"),
                     _T("插件"), MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    if (n == 1)
    {
        if (nPg == 1)
            OpenPage(pgNames[0]);              // 唯一的是内嵌页插件
        else
            CPluginHost::Get().ShowConfig(cfgNames[0], m_hWnd);   // 唯一的是弹窗式
        return 0;
    }

    // 多个：菜单（弹窗式在前，内嵌页在后；分隔线隔开两类）
    HMENU menu = ::CreatePopupMenu();
    if (menu == NULL)
        return 0;
    for (size_t i = 0; i < nCfg; ++i)
        ::AppendMenu(menu, MF_STRING, (UINT_PTR)(i + 1), cfgDisp[i]);
    if (nCfg > 0 && nPg > 0)
        ::AppendMenu(menu, MF_SEPARATOR, 0, NULL);
    for (size_t j = 0; j < nPg; ++j)
        ::AppendMenu(menu, MF_STRING, (UINT_PTR)(nCfg + j + 1), pgDisp[j]);
    RECT rc = { 0 };
    ::GetWindowRect(::GetDlgItem(m_hWnd, IDC_CFG_GPLUGIN), &rc);
    int cmd = ::TrackPopupMenu(menu,
                               TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD |
                               TPM_RIGHTBUTTON | TPM_NONOTIFY,
                               rc.left, rc.bottom, 0, m_hWnd, NULL);
    ::DestroyMenu(menu);
    if (cmd >= 1 && (size_t)cmd <= nCfg)
        CPluginHost::Get().ShowConfig(cfgNames[cmd - 1], m_hWnd);
    else if (cmd > (int)nCfg && (size_t)cmd <= n)
        OpenPage(pgNames[cmd - 1 - (int)nCfg]);
    return 0;
}

// 打开 PCF_PAGE 插件设置宿主对话框并预选指定插件
void CConfigDlg::OpenPage(const CString& name)
{
    CPluginPageDlg dlg;
    dlg.m_initialName = name;
    dlg.DoModal(m_hWnd);
}

// 「插件 管理...」：宿主侧插件状态/启停对话框。
// 启停变更在对话框内点「立即重载/关闭」时已实际生效（ReloadIfDirty 内部
// 完成卸载+重扫，LoadAll 末尾统一 ApplyAll）；命令池刷新由 ConfigDlg 关闭
// 后 MainFrame::RunConfig 的 RefreshExtCommands 收尾，此处无需重复处理。
LRESULT CConfigDlg::OnPluginMgr(WORD /*wNotifyCode*/, WORD /*wID*/,
                                HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    CPluginMgrDlg dlg;
    dlg.DoModal(m_hWnd);
    return 0;
}

LRESULT CConfigDlg::OnCloseCmd(WORD /*wNotifyCode*/, WORD /*wID*/,
                               HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    OnClose();
    return 0;
}

// 主题变更：重建缓存画刷并全量重绘（浏览/清除皮肤后由 NotifyChanged 广播到达）
LRESULT CConfigDlg::OnThemeChanged(UINT /*uMsg*/, WPARAM /*wParam*/,
                                   LPARAM /*lParam*/, BOOL& /*bHandled*/)
{
    m_skin.RefreshTheme();
    ApplyListTheme();
    RedrawWindow(NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    return 0;
}

// 复选框列表应用主题色（ListView 不走 WM_CTLCOLOR，需显式设置）
void CConfigDlg::ApplyListTheme()
{
    Theme::ApplyListColors(m_list);
}

// 刷新皮肤路径显示文本（仅展示文件名，不展示完整路径）
void CConfigDlg::UpdateSkinPathText()
{
    // 展示必须与真实加载一致：仅当「启用自定义皮肤」且加载路径文件存在时才算生效。
    // 旧部署 exe\skin.skn 残留但 useCustomSkin=false 时，实际不会加载，不应显示为已启用。
    CString skinPath = CCommandManager::GetSkinLoadPath();
    bool exists = ::GetFileAttributes(skinPath) != INVALID_FILE_ATTRIBUTES;
    bool active = m_cfg.useCustomSkin && exists;
    CString txt;
    if (active)
    {
        // skinFile 记录用户选中的原始文件名；缺失时回退到固定名
        if (m_cfg.skinFile.IsEmpty())
            txt = _T("skin.skn");
        else
            txt = m_cfg.skinFile;
    }
    else
    {
        txt = _T("（使用内置深浅主题）");
    }
    SetDlgItemText(IDC_CFG_SKIN_PATH, txt);
    ::EnableWindow(GetDlgItem(IDC_CFG_SKIN_CLEAR), active ? TRUE : FALSE);
}

// 浏览皮肤：选择 .skn 复制到 config\skin.skn 并即时预览
LRESULT CConfigDlg::OnBrowseSkin(WORD /*wNotifyCode*/, WORD /*wID*/,
                                 HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    TCHAR file[MAX_PATH] = { 0 };
    OPENFILENAME ofn = { sizeof(ofn) };
    ofn.hwndOwner = m_hWnd;
    ofn.lpstrFilter = _T("皮肤文件\0*.skn\0所有文件\0*.*\0\0");
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = _T("skn");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (::GetOpenFileName(&ofn) == FALSE)
        return 0;

    CString skinPath = CCommandManager::GetSkinWritePath();
    if (!::CopyFile(ofn.lpstrFile, skinPath, FALSE))
    {
        ::MessageBox(m_hWnd, _T("复制皮肤文件失败！"), _T("ALMRun"),
                     MB_ICONERROR);
        return 0;
    }
    m_cfg.useCustomSkin = true;
    // 记录用户选中的原始文件名（仅文件名，用于设置界面展示；不影响加载逻辑）
    {
        CString src = ofn.lpstrFile;
        int slash = src.ReverseFind(_T('\\'));
        m_cfg.skinFile = (slash >= 0) ? src.Mid(slash + 1) : src;
    }
    // 皮肤引用的图片素材同步复制到 config\（.skn 已复制，图片需跟随）
    Skin::CopyAssets(ofn.lpstrFile, CCommandManager::GetSkinDir());
    if (Skin::Load(skinPath))
        Theme::NotifyChanged();   // 广播刷新所有窗口配色（Theme 命名空间自由函数）
    UpdateSkinPathText();
    return 0;
}

// 清除皮肤：删除全部候选 skin.skn（config + legacy），恢复内置深浅主题。
// 素材只在 config 目录内清理——exe 根目录属安装目录，越界删除风险大，不动。
LRESULT CConfigDlg::OnClearSkin(WORD /*wNotifyCode*/, WORD /*wID*/,
                                HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    // 1) 写入路径 config\skin.skn：删文件 + 只清 config 目录素材
    CString writePath = CCommandManager::GetSkinWritePath();
    if (::GetFileAttributes(writePath) != INVALID_FILE_ATTRIBUTES)
    {
        Skin::RemoveAssets(writePath, CCommandManager::GetSkinDir());
        ::DeleteFile(writePath);
    }
    // 2) legacy 回退路径 exe\skin.skn：只删 skn 本身，防止重启后回退"复活"皮肤；
    //    不按它清素材，避免删除安装目录下的程序自带资源。
    CString legacyPath = CCommandManager::GetSkinLegacyPath();
    if (::GetFileAttributes(legacyPath) != INVALID_FILE_ATTRIBUTES)
        ::DeleteFile(legacyPath);

    m_cfg.useCustomSkin = false;
    m_cfg.skinFile.Empty();   // 清除皮肤时一并清空文件名记录
    Theme::Get().Load(Theme::SystemPrefersDark());   // 恢复内置主题
    Theme::NotifyChanged();
    UpdateSkinPathText();
    return 0;
}

