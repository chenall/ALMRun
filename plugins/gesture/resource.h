// resource.h - gesture 插件专用资源 ID（DLL 局部，不参与宿主 ID 池）
//
// v4 迁移说明：IDD_GESTURE_CFG 与 IDC_GC_* 已随 CGestureCfgDlg.h 删除；
// PCF_PAGE 内嵌页改用 GesturePage.cpp 内代码建控件（IDC_GP_* = 201..216）。
// 保留 IDD_GESTURE_RULES 给 CGestureRulesDlg 嵌套弹窗（其控件 ID GRID_*
// 定义在 GestureRulesDlg.h，区间 0x3100..）。
#pragma once

#define IDD_GESTURE_RULES   108   // 手势例外程序（嵌套弹窗，主色沿用宿主皮肤）
