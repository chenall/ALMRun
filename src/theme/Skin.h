// Skin.h - 皮肤系统（E1）
// 解析 Executor 风格 .skn（INI 格式），将颜色映射覆盖到主题
#pragma once

#include "stdafx.h"
#include "Theme.h"

namespace Skin
{
    // 加载皮肤文件（不存在或失败返回 false，主题保持内置）
    bool Load(const CString& sknPath);
    // 解析一行 "R,G,B" / "RRGGBB" / "0xRRGGBB"
    bool ParseColor(const CString& text, COLORREF& color);
    // 内置主题（深/浅）
    void LoadBuiltin(bool dark);
    // 复制皮肤引用的图片素材（skintilepicture/listtilepicture/icondefault）到目标目录
    bool CopyAssets(const CString& srcSkn, const CString& dstDir);
    // 删除皮肤引用的图片素材（清除皮肤时清理 config 目录）
    void RemoveAssets(const CString& sknPath, const CString& dir);
}
