// AppConfig.h - 应用配置（ALMRun.ini 读写）
#pragma once

#include "stdafx.h"

// 全局热键默认值
enum DefHotkey
{
    DHK_TOGGLE_VK  = _T('R'),
    DHK_TOGGLE_MOD = MOD_ALT,
    DHK_CONFIG_VK  = _T('C'),
    DHK_CONFIG_MOD = MOD_ALT,
    DHK_CMDMGR_VK  = _T('S'),
    DHK_CMDMGR_MOD = MOD_ALT,
    DHK_EXIT_VK    = _T('X'),
    DHK_EXIT_MOD   = MOD_ALT,
    DHK_LASTITEM_VK  = _T('L'),
    DHK_LASTITEM_MOD = MOD_ALT,
};

struct CAppConfig
{
    // 热键
    UINT hkToggleVk = 0, hkToggleMod = 0;
    UINT hkConfigVk = 0, hkConfigMod = 0;
    UINT hkCmdMgrVk = 0, hkCmdMgrMod = 0;
    UINT hkExitVk   = 0, hkExitMod   = 0;
    UINT hkLastItemVk = 0, hkLastItemMod = 0;   // 运行上一个命令（全局热键）

    // 常规
    bool autoRun      = false;   // 开机自启动
    bool hideOnStart  = true;    // 启动时隐藏主界面
    bool hideOnDeactivate = true; // 失去激活(焦点)时自动隐藏主界面（原版行为，可关闭）
    bool followSystemTheme = true; // 跟随系统深浅主题

    // 行为（兼容原版 ALMRun [Config] 段）
    bool showTrayIcon     = true;    // 显示托盘图标
    bool stayOnTop        = false;   // 窗口置顶
    bool executeIfOnlyOne = false;   // 过滤后仅剩一项时立即执行
    bool showTopTen       = false;   // 仅显示前 10 项
    int  compareMode      = 0;       // 匹配模式：0=任意位置 1=前缀 2=自定义Lua
    bool orderByPre       = true;    // 前缀匹配优先排序
    bool orderByFrequency = true;    // 使用频率优先排序（组内按启动次数降序）
    int  indexFrom0to9    = 0;       // 数字索引：0=1..9,0（第1条Ctrl+1, 推荐） 1=0..9（第1条Ctrl+0）
    int  paramHistoryLimit = 50;     // 参数历史条数
    bool spaceKey         = false;   // 空格键启动当前选中项（原版 SpaceKey）

    // 高级（兼容原版 ALMRun [Config] 段）
    bool saveWinPos      = false;   // 记忆窗口位置（原版 SaveWinPos）
    bool duplicateCmd    = false;   // 命令去重（原版 DuplicateCMD）
    bool expandEnvVars   = true;    // 环境变量提前扩展（原版 ExpandEnvVars；关闭则保留 %VAR% 由系统处理）
    bool disableWow64    = false;   // 禁用 WOW64 文件系统重定向（原版 DisableWow64FsRedirection）
    bool addToSendTo     = false;   // 添加到“发送到”菜单（原版 AddToSendTo）
    bool playPopupNotify = false;   // 弹出时播放提示音（原版 PlayPopupNotify）
    bool rememberFavourite = false; // 记住最常用/收藏匹配（原版 RememberFavouratMatch）
    bool showCommandLine  = true;   // 底部显示命令行（原版 ShowCommandLine）
    bool useCustomSkin    = false;  // 使用自定义皮肤（config\skin.skn）
    CString skinFile      = _T("");  // 选中的皮肤原始文件名（仅用于设置界面展示，不影响加载）

    // Everything 文件搜索扩展（独立 [everything] 段可配置）
    bool    everythingSearch      = true;     // 总开关
    int     everythingMinLen      = 4;        // 最小输入长度（少于不搜；与 Load 默认一致）
    int     everythingDebounceMs  = 500;      // 防抖（停止输入后延时触发，ms）
    int     everythingLocalLimit  = 4;        // 本地命令命中 ≥ 此值跳过（Everything 兜底；与 Load 默认一致）
    CString everythingPrefix      = _T("e:"); // 显式搜索前缀（空=禁用）
    CString everythingDefaultFilter = _T("ext:exe;lnk;bat;cmd"); // 普通搜索默认过滤（原样追加到查询；空=不限制）
    bool    everythingMatchPath   = false;    // 搜索是否匹配路径
    int     everythingIconCount   = 10;       // 初始图标数（其余滚动补取）
    int     scanIntervalSec       = 3600;     // 后台命令刷新周期（秒），未启用目录监测的目录按此周期扫描

    // 鼠标手势配置已迁入 gesture 插件（plugins\gesture\gesture.ini）。
    // 命令与手势的绑定（CCommand::gesture 字段）仍属宿主命令数据；
    // 旧 ALMRun.ini [gesture]/[gesture_rules] 段由插件首次加载时自动迁移。

    // 加载默认热键
    void LoadDefaults();


    // 从 ALMRun.ini 加载
    bool Load();
    // 保存到 ALMRun.ini
    bool Save() const;

    // 应用开机自启动（HKCU Run 键）
    void ApplyAutoRun() const;

    // 应用到“发送到”菜单（创建/删除 ALMRun.lnk）
    void ApplySendTo() const;
};
