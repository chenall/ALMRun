// GestureConfig.h - 手势插件自持配置（plugins\gesture\gesture.ini）
//
// 配置已从宿主 ALMRun.ini 迁出。首次加载时若插件 ini 不存在而宿主 ini
// 存在旧段 → 自动迁移（旧段改名 [gesture_migrated] 保留备份）。
#pragma once

#include "stdafx.h"
#include "MouseGesture.h"

struct GestureConfig
{
    bool     enabled    = false;   // 总开关（默认关：全局钩子会吞系统右键）
    int      button     = 0;       // 触发键：0=右键 1=中键 2=左键
    int      modifier   = 0;       // 辅助键（EGestureModifier）
    int      minDist    = 20;      // 方向判定阈值（像素，运行时按 DPI 缩放）
    int      timeoutMs  = 3000;    // 手势超时（0=不限）
    bool     showTrail  = true;    // 绘制轨迹
    CString  trailColor;           // RRGGBB（空 = 跟随宿主主题 accent）
    int      trailWidth = 3;       // 1..12
    int      matchMode  = 0;       // 0=精确 1=宽松（前缀取最短绑定）
    bool     inMainWnd  = false;   // 主窗口内也启用
    CString  blacklist;            // 【旧字段】只参与迁移，不再读取
    int      ruleMode   = 0;       // 0=黑名单 1=白名单
    std::vector<CGestureRule> rules;

    bool Load(LPCTSTR file);
    void Save(LPCTSTR file) const;

    // 旧 Blacklist 字段（分号分隔进程名）→ action=0 规则（一次性的幂等迁移）
    void MigrateBlacklist();

    // 宿主 ini 旧段 → 插件 ini。仅当插件 ini 不存在且宿主 ini 有 [gesture] 段
    // 时执行；迁移后旧段改名 [gesture_migrated] 保留备份。返回是否发生迁移。
    static bool MigrateFromHostIni(LPCTSTR hostIni, LPCTSTR pluginIni);
};
