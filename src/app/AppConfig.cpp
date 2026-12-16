// AppConfig.cpp - 应用配置实现
#include "stdafx.h"
#include "AppConfig.h"
#include "Command.h"
#include "HotkeyManager.h"
#include "IniUtil.h"
#include "LegacyCompat.h"

// ---------------------------------------------------------------
void CAppConfig::LoadDefaults()
{
    hkToggleVk = DHK_TOGGLE_VK; hkToggleMod = DHK_TOGGLE_MOD;
    hkConfigVk = DHK_CONFIG_VK; hkConfigMod = DHK_CONFIG_MOD;
    hkCmdMgrVk = DHK_CMDMGR_VK; hkCmdMgrMod = DHK_CMDMGR_MOD;
    hkExitVk   = DHK_EXIT_VK;   hkExitMod   = DHK_EXIT_MOD;
    hkLastItemVk = DHK_LASTITEM_VK; hkLastItemMod = DHK_LASTITEM_MOD;
}

bool CAppConfig::Load()
{
    LoadDefaults();
    CString file = CCommandManager::GetConfigIniPath();   // 优先 exe\config

    // 热键（[Config] 段，原版键名；值为空保持默认）
    CString hotkey = IniReadString(_T("Config"), _T("HotKey"), _T(""), file);
    if (!hotkey.IsEmpty()) CHotkeyManager::FromString(hotkey, hkToggleVk, hkToggleMod);
    CString lastHotkey = IniReadString(_T("Config"), _T("LastItemHotKey"), _T(""), file);
    if (!lastHotkey.IsEmpty()) CHotkeyManager::FromString(lastHotkey, hkLastItemVk, hkLastItemMod);
    CString cfgHotkey = IniReadString(_T("Config"), _T("ConfigHotKey"), _T(""), file);
    if (!cfgHotkey.IsEmpty()) CHotkeyManager::FromString(cfgHotkey, hkConfigVk, hkConfigMod);
    CString mgrHotkey = IniReadString(_T("Config"), _T("CmdMgrHotKey"), _T(""), file);
    if (!mgrHotkey.IsEmpty()) CHotkeyManager::FromString(mgrHotkey, hkCmdMgrVk, hkCmdMgrMod);
    CString exitHotkey = IniReadString(_T("Config"), _T("ExitHotKey"), _T(""), file);
    if (!exitHotkey.IsEmpty()) CHotkeyManager::FromString(exitHotkey, hkExitVk, hkExitMod);

    // 常规（[Config] 段）
    autoRun           = ::IniReadInt(_T("Config"), _T("AutoRun"), 0, file) != 0;
    hideOnStart       = ::IniReadInt(_T("Config"), _T("HideOnStart"), 1, file) != 0;
    followSystemTheme = ::IniReadInt(_T("Config"), _T("FollowSystemTheme"), 1, file) != 0;
    hideOnDeactivate  = ::IniReadInt(_T("Config"), _T("HideOnDeactivate"), 1, file) != 0;

    // 行为（原版键名）
    showTrayIcon      = ::IniReadInt(_T("Config"), _T("ShowTrayIcon"), 1, file) != 0;
    stayOnTop         = ::IniReadInt(_T("Config"), _T("StayOnTop"), 0, file) != 0;
    executeIfOnlyOne  = ::IniReadInt(_T("Config"), _T("ExecuteIfOnlyOne"), 0, file) != 0;
    showTopTen        = ::IniReadInt(_T("Config"), _T("ShowTopTen"), 0, file) != 0;
    compareMode       = ::IniReadInt(_T("Config"), _T("CompareMode"), 0, file);
    orderByPre        = ::IniReadInt(_T("Config"), _T("OrderByPre"), 1, file) != 0;
    orderByFrequency  = ::IniReadInt(_T("Config"), _T("OrderByFrequency"), 1, file) != 0;
    indexFrom0to9     = ::IniReadInt(_T("Config"), _T("IndexFrom0to9"), 0, file);
    paramHistoryLimit = ::IniReadInt(_T("Config"), _T("ParamHistoryLimit"), 50, file);
    spaceKey          = ::IniReadInt(_T("Config"), _T("SpaceKey"), 0, file) != 0;

    // 高级（RememberFavourite；兼容旧版笔误键 RememberFavouratMatch，启动时回退读取）
    saveWinPos        = ::IniReadInt(_T("Config"), _T("SaveWinPos"), 0, file) != 0;
    duplicateCmd      = ::IniReadInt(_T("Config"), _T("DuplicateCMD"), 0, file) != 0;
    expandEnvVars     = ::IniReadInt(_T("Config"), _T("ExpandEnvVars"), 1, file) != 0;
    disableWow64      = ::IniReadInt(_T("Config"), _T("DisableWow64FsRedirection"), 0, file) != 0;
    addToSendTo       = ::IniReadInt(_T("Config"), _T("AddToSendTo"), 0, file) != 0;
    showCommandLine   = ::IniReadInt(_T("Config"), _T("ShowCommandLine"), 1, file) != 0;
    playPopupNotify   = ::IniReadInt(_T("Config"), _T("PlayPopupNotify"), 0, file) != 0;
    // 新键 RememberFavourite；兼容旧版笔误键 RememberFavouratMatch（回退读取）
    rememberFavourite = ::IniReadInt(_T("Config"), _T("RememberFavourite"), 0, file) != 0;
    if (!rememberFavourite)
        rememberFavourite = ::IniReadInt(_T("Config"), _T("RememberFavouratMatch"), 0, file) != 0;
    useCustomSkin     = ::IniReadInt(_T("Config"), _T("UseCustomSkin"), 0, file) != 0;
    skinFile          = ::IniReadString(_T("Config"), _T("SkinFile"), _T(""), file);

    // Everything 文件搜索扩展（独立 [everything] 段）
    everythingSearch     = ::IniReadInt(_T("everything"), _T("Search"), 1, file) != 0;
    // 极端值钳制：防批量取图标卡死 / 功能不触发
    int rawMinLen = ::IniReadInt(_T("everything"), _T("MinLen"), 4, file);
    everythingMinLen = rawMinLen < 1 ? 1 : (rawMinLen > 64 ? 64 : rawMinLen);
    int rawDeb = ::IniReadInt(_T("everything"), _T("DebounceMs"), 500, file);
    everythingDebounceMs = rawDeb < 50 ? 50 : (rawDeb > 5000 ? 5000 : rawDeb);
    int rawLim = ::IniReadInt(_T("everything"), _T("LocalLimit"), 4, file);
    everythingLocalLimit = rawLim < 0 ? 0 : (rawLim > 200 ? 200 : rawLim);
    everythingPrefix     = ::IniReadString(_T("everything"), _T("Prefix"), _T("e:"), file);
    everythingDefaultFilter = ::IniReadString(_T("everything"), _T("DefaultFilter"), _T("ext:exe;lnk;bat;cmd"), file);
    everythingMatchPath  = ::IniReadInt(_T("everything"), _T("MatchPath"), 0, file) != 0;
    int rawIcon = ::IniReadInt(_T("everything"), _T("IconCount"), 10, file);
    everythingIconCount = rawIcon < 0 ? 0 : (rawIcon > 500 ? 500 : rawIcon);

    // 后台刷新周期（新增项）
    scanIntervalSec = ::IniReadInt(_T("Config"), _T("ScanInterval"), 3600, file);
    if (scanIntervalSec < 5)   // 下限 5s：防误配 0/负数导致后台忙循环
        scanIntervalSec = 5;

    // 手势配置已迁至插件（plugins\gesture\gesture.ini）；插件首次加载时
    // 自动把本文件旧 [gesture]/[gesture_rules] 段迁移过去并改名留档。

    return true;
}

bool CAppConfig::Save() const
{
    CString file = CCommandManager::GetConfigIniPathForWrite();   // exe\config

    // 热键（[Config] 段，原版键名）
    ::IniWriteString(_T("Config"), _T("HotKey"),
        CHotkeyManager::ToString(hkToggleVk, hkToggleMod), file);
    ::IniWriteString(_T("Config"), _T("LastItemHotKey"),
        CHotkeyManager::ToString(hkLastItemVk, hkLastItemMod), file);
    ::IniWriteString(_T("Config"), _T("ConfigHotKey"),
        CHotkeyManager::ToString(hkConfigVk, hkConfigMod), file);
    ::IniWriteString(_T("Config"), _T("CmdMgrHotKey"),
        CHotkeyManager::ToString(hkCmdMgrVk, hkCmdMgrMod), file);
    ::IniWriteString(_T("Config"), _T("ExitHotKey"),
        CHotkeyManager::ToString(hkExitVk, hkExitMod), file);

    // 常规
    ::IniWriteString(_T("Config"), _T("AutoRun"),
        autoRun ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("HideOnStart"),
        hideOnStart ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("FollowSystemTheme"),
        followSystemTheme ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("HideOnDeactivate"),
        hideOnDeactivate ? _T("1") : _T("0"), file);

    // 行为（原版键名）
    ::IniWriteString(_T("Config"), _T("ShowTrayIcon"),
        showTrayIcon ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("StayOnTop"),
        stayOnTop ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("ExecuteIfOnlyOne"),
        executeIfOnlyOne ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("ShowTopTen"),
        showTopTen ? _T("1") : _T("0"), file);
    CString tmp;
    tmp.Format(_T("%d"), compareMode);
    ::IniWriteString(_T("Config"), _T("CompareMode"), tmp, file);
    ::IniWriteString(_T("Config"), _T("OrderByPre"),
        orderByPre ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("OrderByFrequency"),
        orderByFrequency ? _T("1") : _T("0"), file);
    tmp.Format(_T("%d"), indexFrom0to9);
    ::IniWriteString(_T("Config"), _T("IndexFrom0to9"), tmp, file);
    tmp.Format(_T("%d"), paramHistoryLimit);
    ::IniWriteString(_T("Config"), _T("ParamHistoryLimit"), tmp, file);
    ::IniWriteString(_T("Config"), _T("SpaceKey"),
        spaceKey ? _T("1") : _T("0"), file);

    // 高级（RememberFavourite；兼容旧版笔误键 RememberFavouratMatch，启动时回退读取）
    ::IniWriteString(_T("Config"), _T("SaveWinPos"),
        saveWinPos ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("DuplicateCMD"),
        duplicateCmd ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("ExpandEnvVars"),
        expandEnvVars ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("DisableWow64FsRedirection"),
        disableWow64 ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("AddToSendTo"),
        addToSendTo ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("ShowCommandLine"),
        showCommandLine ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("PlayPopupNotify"),
        playPopupNotify ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("RememberFavourite"),
        rememberFavourite ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("UseCustomSkin"),
        useCustomSkin ? _T("1") : _T("0"), file);
    ::IniWriteString(_T("Config"), _T("SkinFile"), skinFile, file);

    // Everything 文件搜索扩展（独立 [everything] 段）
    ::IniWriteString(_T("everything"), _T("Search"),
        everythingSearch ? _T("1") : _T("0"), file);
    CString sTmp;
    sTmp.Format(_T("%d"), everythingMinLen);
    ::IniWriteString(_T("everything"), _T("MinLen"), sTmp, file);
    sTmp.Format(_T("%d"), everythingDebounceMs);
    ::IniWriteString(_T("everything"), _T("DebounceMs"), sTmp, file);
    sTmp.Format(_T("%d"), everythingLocalLimit);
    ::IniWriteString(_T("everything"), _T("LocalLimit"), sTmp, file);
    ::IniWriteString(_T("everything"), _T("Prefix"), everythingPrefix, file);
    ::IniWriteString(_T("everything"), _T("DefaultFilter"), everythingDefaultFilter, file);
    ::IniWriteString(_T("everything"), _T("MatchPath"),
        everythingMatchPath ? _T("1") : _T("0"), file);
    sTmp.Format(_T("%d"), everythingIconCount);
    ::IniWriteString(_T("everything"), _T("IconCount"), sTmp, file);

    // 后台刷新周期（新增项）
    sTmp.Format(_T("%d"), scanIntervalSec);
    ::IniWriteString(_T("Config"), _T("ScanInterval"), sTmp, file);

    // 手势配置不再由宿主写回（归属 gesture 插件的 gesture.ini）

    return true;
}

void CAppConfig::ApplyAutoRun() const
{
    HKEY hKey = NULL;
    if (::RegCreateKeyEx(HKEY_CURRENT_USER,
            _T("Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
            0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return;

    if (autoRun)
    {
        TCHAR szExe[MAX_PATH] = { 0 };
        ::GetModuleFileName(NULL, szExe, MAX_PATH);
        CString cmd;
        cmd.Format(_T("\"%s\" -min"), szExe);
        ::RegSetValueEx(hKey, _T("ALMRun"), 0, REG_SZ,
                        (const BYTE*)(LPCTSTR)cmd,
                        (cmd.GetLength() + 1) * sizeof(TCHAR));
    }
    else
    {
        ::RegDeleteValue(hKey, _T("ALMRun"));
    }
    ::RegCloseKey(hKey);
}

namespace {
// 创建 .lnk 快捷方式
bool CreateShortcutFile(const CString& target, const CString& lnkPath,
                        const CString& args, const CString& desc)
{
    CComPtr<IShellLink> psl;
    if (FAILED(::CoCreateInstance(CLSID_ShellLink, NULL,
                                  CLSCTX_INPROC_SERVER,
                                  IID_IShellLink, (void**)&psl)))
        return false;
    psl->SetPath(target);
    if (!args.IsEmpty())
        psl->SetArguments(args);
    if (!desc.IsEmpty())
        psl->SetDescription(desc);
    CComPtr<IPersistFile> ppf;
    if (FAILED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf)))
        return false;
    if (FAILED(ppf->Save(lnkPath, TRUE)))
        return false;
    return true;
}
}   // namespace

void CAppConfig::ApplySendTo() const
{
    TCHAR szSendTo[MAX_PATH] = { 0 };
    if (::SHGetFolderPath(NULL, CSIDL_SENDTO, NULL, SHGFP_TYPE_CURRENT,
                          szSendTo) != S_OK)
        return;
    CString lnk = CString(szSendTo) + _T("\\ALMRun.lnk");

    if (addToSendTo)
    {
        if (::GetFileAttributes(lnk) != INVALID_FILE_ATTRIBUTES)
            return;   // 已存在，无需重建
        TCHAR szExe[MAX_PATH] = { 0 };
        ::GetModuleFileName(NULL, szExe, MAX_PATH);
        if (!CreateShortcutFile(szExe, lnk, _T(""), _T("ALMRun 快速启动器")))
            ::MessageBox(NULL, _T("添加到<发送到>菜单失败！"), _T("ALMRun"),
                         MB_ICONERROR);
    }
    else
    {
        ::DeleteFile(lnk);   // 取消勾选时移除（原版行为）
    }
}
