// HotkeyManager.h - 全局热键管理（C1）
// RegisterHotKey 注册系统级热键，由主窗口 WM_HOTKEY 分发
#pragma once

#include "stdafx.h"

// 热键动作 ID
enum HotkeyAction
{
    HK_TOGGLE = 0xA001,   // 唤起/隐藏
    HK_CONFIG = 0xA002,   // 参数配置
    HK_CMDMGR = 0xA003,   // 命令管理器
    HK_EXIT   = 0xA004,   // 退出
    HK_LASTITEM = 0xA005, // 运行上一个命令（全局）
    HK_LUA_BASE = 0xA800, // Lua 命令热键起始（+ lua 下标），系统级注册
    HK_CMD_BASE = 0xB000, // items 命令热键起始（+ slot 映射固定 id），系统级注册
};

class CHotkeyManager
{
public:
    CHotkeyManager() {}
    ~CHotkeyManager() { UnregisterAll(); }

    // 最近一次 Register 使用的窗口句柄，供 Unregister 配对注销
    // （避免原实现按 NULL 查找的脆弱隐含契约：注册用真实 hWnd、注销用 NULL）
    HWND m_hWnd = NULL;

    // 注销全部默认热键（参数配置/命令管理/退出为程序内热键，不注册全局）
    void UnregisterAll();

    // 单个注册/注销
    bool Register(HWND hWnd, UINT action, UINT vk, UINT mod);
    void Unregister(UINT action);

    // 热键字符串 ↔ Mod/VK 互转（供配置/录制用）
    static CString  ToString(UINT vk, UINT mod);
    static bool     FromString(const CString& s, UINT& vk, UINT& mod);

    // 按键 VK → 友好名称
    static CString KeyName(UINT vk);
};
