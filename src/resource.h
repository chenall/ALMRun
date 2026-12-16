// resource.h - 资源 ID 定义
#pragma once

// 图标
#define IDI_MAIN_ICON 101

// ---- 对话框 ----
#define IDD_CMDMANAGER  102
#define IDD_CONFIG      103
#define IDD_ADDCMD      104
#define IDD_PARAM       105
#define IDD_ABOUT       106
#define IDD_ADDDIR      107
#define IDD_PLUGINMGR   108
#define IDD_PLUGINPAGE  109   // 插件设置宿主对话框（内嵌配置页承载）

// 命令管理器
#define IDC_CMDLIST      1001
#define IDC_CMD_ADD      1002
#define IDC_CMD_EDIT     1003
#define IDC_CMD_DEL      1004
#define IDC_CMD_CHECK    1008   // 校验
#define IDC_CMD_IMPORT   1009   // 导入（已移入添加▾菜单，保留 ID）
#define IDC_CMD_EXPORT   1012   // 导出
#define IDC_CMD_UP       1010   // 上移（原版 SetcmdOrder）
#define IDC_CMD_DOWN     1011   // 下移（原版 SetcmdOrder）
#define IDC_CMD_SAVE     1006   // 保存编辑缓冲到 DB
#define IDC_CMD_ADDMENU  1007   // 添加三角（下拉：添加目录）
#define IDC_CMD_FILTER   1018   // 搜索过滤框
#define IDC_CMD_VIEWFINAL 1019  // 视图切换下拉（items / final_items）

// 添加/编辑命令
#define IDC_EDT_NAME     1020
#define IDC_EDT_PATH     1021
#define IDC_EDT_ARGS     1022
#define IDC_BTN_BROWSE   1023
#define IDC_BTN_OK       1024
#define IDC_BTN_CANCEL   1025
#define IDC_BTN_HOTKEY   1026
#define IDC_BTN_PARAMHELP 1027
#define IDC_CHK_LUA       1028   // Lua 命令（路径为 Lua 代码）
#define IDC_EDT_LUA       1029   // Lua 代码编辑框
#define IDC_LBL_PATH      1050   // 路径标签（Lua 模式隐藏）
#define IDC_LBL_ARGS      1051   // 参数标签（Lua 模式隐藏）
#define IDC_BTN_LUATEST   1053   // Lua 测试按钮
#define IDC_CHK_SINGLEPROC 1054   // 唯一进程(?)
#define IDC_CHK_FORCEADMIN  1055   // 强制管理员(*)
#define IDC_CHK_HIDE        1056   // 隐藏运行(@)
#define IDC_CHK_FORCEARGS   1057   // 强制参数(+)
#define IDC_LBL_WORKDIR    1058   // 工作目录标签（Lua 模式隐藏）
#define IDC_EDT_WORKDIR    1059   // 工作目录编辑框
#define IDC_LBL_DESC       1060   // 备注标签（Lua 模式隐藏）
#define IDC_EDT_DESC       1061   // 备注编辑框
#define IDC_BTN_GESTURE    1062   // 鼠标手势（点击 → gesture 插件浮层录制）
#define IDC_PARAM_PROMPT 1030
#define IDC_PARAM_EDIT   1031
#define IDC_PARAM_OK     1032
#define IDC_PARAM_CANCEL 1033
#define IDC_ABOUT_OK     1040
#define IDC_ABOUT_URL    1041   // 作者网址（可点击）
#define IDC_ABOUT_VERSION 1052  // 版本号（动态读取）

// 扫描目录对话框
#define IDC_DIR_PATH    1042
#define IDC_DIR_BROWSE  1043
#define IDC_DIR_INCLUDE 1044
#define IDC_DIR_EXCLUDE 1045
#define IDC_DIR_SUB     1046
#define IDC_DIR_OK      1047
#define IDC_DIR_CANCEL  1048
#define IDC_DIR_MONITOR 1049

// 列表右键菜单命令（0x4100+）
#define IDM_CMD_RUN       0x4100
#define IDM_CMD_RUNAS     0x4101
#define IDM_CMD_OPENDIR   0x4102
#define IDM_CMD_EDIT      0x4103
#define IDM_CMD_DEL       0x4104
#define IDM_CMD_ADD       0x4105

#ifndef IDC_STATIC
#define IDC_STATIC       -1
#endif
