// AlmrunPluginApi.h - ALMRun 外置插件接口（宿主与插件共用的唯一契约）
//
// 设计原则：
//   · 纯 C ABI（函数指针表 + wchar_t 字符串），无 STL/CRT 对象跨界 —— 插件
//     可以用任何编译器/运行库构建。
//   · 通用生命周期 + 能力位（kinds）：宿主只约定 Init/Apply/Shutdown 等公共
//     生命周期；各能力专属入口按 kinds 声明、按位裁剪，未来新增插件类型
//     （如 Everything 增强等）只加能力位与对应的可选指针，不动公共契约。
//     现有能力：
//       ALMRUN_PCF_CONFIG   参数配置对话框（ShowConfig，弹窗式）—— 已废弃
//                           （见下方能力位注释）：仅当配置 UI 装不下内嵌页时
//                           才用（宿主「插件设置」对话框固定大小、容器约
//                           370px 宽且不可缩放）
//       ALMRUN_PCF_GESTURE  鼠标手势（钩子/轨迹/录制）—— 第一个实现者
//                           plugins\gesture\gesture.dll
//       ALMRUN_PCF_COMMANDS 命令列表提供者（向主列表/搜索注入命令）——
//                           示例实现者 plugins\cmdsample\cmdsample.dll
//       ALMRUN_PCF_QUERY    动态查询（Query：每次输入把原文分发给插件，
//                           返回实时命令项注入结果列表底部）
//       ALMRUN_PCF_PAGE     宿主内嵌配置页（CreateConfigPage：在宿主设置对话框
//                           的容器子窗口里创建配置控件）；推荐新插件用它替代
//                           弹窗式 CONFIG（无需自带 rc/对话框模板）
//   · 版本强绑定（v3 起）：插件 AlmrunPluginApiT.apiVer 必须 ==
//     ALMRUN_PLUGIN_API_VER —— 插件与宿主同仓库、同版本构建分发（dist 随
//     exe 一起发布），不承诺加载历史版本的旧二进制。apiVer 只是宿主加载时
//     的硬校验（防错配），不做范围协商、不做按尺寸的自适应读取。契约布局
//     变化（增删字段/入口）必须同步提升 ALMRUN_PLUGIN_API_VER，宿主与全部
//     插件一并重编译。
//
// 插件形态：
//   exe\plugins\<name>\<name>.dll
//   导出：extern "C" __declspec(dllexport) AlmrunPluginApi* __cdecl AlmrunGetPlugin();
//   插件自持配置：exe\plugins\<name>\<name>.ini（由 GetPluginDataDir 给出目录）。
//
// 生命周期：
//   LoadLibrary → AlmrunGetPlugin → apiVer 强校验 + kinds 校验/裁剪 →
//   Init(host, hostCtx) → （配置/命令变化时）Apply → （用户点设置）
//   CreateConfigPage / ShowConfig（后者已废弃）
//   → （每次输入过滤，仅 PCF_QUERY）Query → ... → Shutdown → FreeLibrary
//   全部调用发生在主线程，插件内部无需加锁。
//
// 回调时机注意：
//   ExecGesture/HintGesture 由手势插件在【主线程消息处理】中调用（不在钩子
//   回调里），宿主可安全执行命令、查库、弹 UI。
//   GetCommands 同样只在主线程调用（插件加载后与每次 Apply 之后）。
//   Query 在宿主每次输入过滤时同步调用，插件内必须轻量（毫秒级）；宿主按
//   score 合并排序后立即拷贝结果，指针无需跨调用存活。
#pragma once

#ifndef ALMRUN_PLUGIN_API
#define ALMRUN_PLUGIN_API
#endif

#define ALMRUN_PLUGIN_API_VER       3   // 当前契约版本（插件 apiVer 必须等于它）

// ---- 能力位（AlmrunPluginApiT.kinds，按位或） ----
// 已废弃（DEPRECATED）：新插件一律用 ALMRUN_PCF_PAGE。
// 仅当配置 UI 塞不进内嵌页时才用本能力 —— 宿主「插件设置」对话框是固定
// 尺寸（Theme::S(560) x Theme::S(420)，见 src\PluginPageDlg.cpp），内嵌容器
// 约 370px 宽且不可缩放，大表单 / 多页向导 / 自绘画布类 UI 只能走弹窗。
// 本能力位保留仅为兼容已发布的第三方插件：删除它属于契约变更，必须同步
// 提升 ALMRUN_PLUGIN_API_VER 并重编宿主与全部插件；静默忽略会让老插件的
// 「设置…」点了没反应，比报错更糟。
#define ALMRUN_PCF_CONFIG    0x00000001   // ShowConfig 可用（弹窗式配置，DEPRECATED）
#define ALMRUN_PCF_GESTURE   0x00000002   // 手势能力（RecordGesture 等）
#define ALMRUN_PCF_COMMANDS  0x00000004   // 命令列表提供者（GetCommands/ExecuteCommand）
#define ALMRUN_PCF_QUERY     0x00000008   // 动态查询（Query）
#define ALMRUN_PCF_PAGE      0x00000010   // 宿主内嵌配置页（CreateConfigPage）。
                                          // 推荐新插件用它替代弹窗式 CONFIG：
                                          // 页面控件直接建在宿主提供的容器里，插件无需
                                          // 自带 rc/对话框模板 —— 根治「自弹模态框 +
                                          // 自带资源 + 资源实例」整类缺陷。

struct AlmrunHostApiT;
typedef AlmrunHostApiT*          AlmrunHostApi;
typedef void*                    AlmrunHostCtx;   // 宿主上下文（服务函数第一参数）

// ---- 宿主提供给插件的服务（函数指针表） ----
struct AlmrunHostApiT
{
    DWORD apiVer;   // = ALMRUN_PLUGIN_API_VER（宿主契约版本）

    // 主窗口句柄（插件用于「主窗口内放行」判定、UI 父窗口等）
    HWND (*MainWnd)(AlmrunHostCtx ctx);

    // 手势序列已识别：宿主按既定优先级执行（Lua registerGesture > 命令绑定
    // > addCommand{gesture=}）。返回 TRUE = 已执行；FALSE = 无绑定。
    BOOL (*ExecGesture)(AlmrunHostCtx ctx, const wchar_t* seq);

    // 拖动中实时提示：查当前序列对应的命令名。返回 TRUE 且填 buf；FALSE = 无匹配。
    BOOL (*HintGesture)(AlmrunHostCtx ctx, const wchar_t* seq,
                        wchar_t* buf, DWORD cchBuf);

    // 读取插件自持配置（宿主代读 plugins\<name>\<name>.ini）。
    // 供宿主路由层查询插件参数（如手势 MatchMode），避免插件反向导出。
    int  (*GetPluginInt)(AlmrunHostCtx ctx, const wchar_t* pluginName,
                         const wchar_t* section, const wchar_t* key, int defVal);

    void (*Log)(AlmrunHostCtx ctx, const wchar_t* msg);

    // 插件数据目录（exe\plugins\<name>\，含尾分隔符）。插件 ini 放这里。
    void (*GetPluginDataDir)(AlmrunHostCtx ctx, const wchar_t* pluginName,
                             wchar_t* buf, DWORD cchBuf);
};

// ---- 命令项：命令列表（PCF_COMMANDS）与动态查询（PCF_QUERY）通用 ----
//
// 执行模型二选一（对齐 Lua addCommand 的能力）：
//   · 静态命令：path 非空 → 宿主复用现有启动路由（SystemServices::Launch），
//     args/desc 可选；
//   · 回调命令：path 为空/NULL → 宿主执行时回调插件的 ExecuteCommand(id)，
//     适合剪贴板历史这类动态场景（回调命令要求插件声明 PCF_COMMANDS 或
//     PCF_QUERY 且 ExecuteCommand 入口非 NULL）。
// 结构体由插件填充并保证字段指针到下一次 Apply/Query 前有效（宿主收到后
// 立即拷贝）。版本强绑定：宿主按 sizeof(AlmrunExtCmd) 定长遍历数组，
// 插件必须以本头声明的布局构造（无自适应步长 / 无尾部守卫）。
typedef struct AlmrunExtCmdT
{
    const wchar_t* id;        // 插件内稳定唯一（执行回调凭它分发），必填
    const wchar_t* name;      // 显示名（主列表/搜索匹配），必填
    const wchar_t* desc;      // 备注（可 NULL）
    const wchar_t* path;      // 静态命令路径；NULL/空 = 回调命令
    const wchar_t* args;      // 静态命令参数（可 NULL）
    const wchar_t* icon;      // 图标提示（可 NULL）：可执行/图标/dll 路径。
                              // 宿主当前仅透传记录（列表以字母徽标呈现），
                              // 后续渲染层按此取图标。
    int            score;     // 排序权重（可 0/负）：PCF_QUERY 结果跨插件按
                              // score 降序稳定合并（越大越靠前）。命令列表
                              // 提供者固定枚举时不排序，此字段可留 0。
} AlmrunExtCmd;

// ---- 宿主内嵌配置页（ALMRUN_PCF_PAGE）主题板 ----
// CreateConfigPage 时宿主按当前主题填充；插件用它给页面/控件着色，
// 使内嵌页在宿主深浅主题下保持一致观感。宿主总是填满整个结构。
//
// 【生命周期契约（强制）】theme 指向宿主【栈上临时对象】，仅在
// CreateConfigPage 调用期间有效；函数返回后该内存即失效。插件若需在页面
// 存活期间（如 WM_CTLCOLOR* 异步绘制回调）使用，必须在调用内【按值拷贝】
// 一份到自有状态（例：g_state.theme = *theme），严禁保存指针长期解引用。
// 违反此约定会导致随机颜色 / 黑块且难以定位。本条是对原「只读、不必持久
// 保存」的明确化——字段布局与函数签名均未变，故不提升 API_VER；但插件与
// 宿主必须同版重编，使该约束生效。
typedef struct AlmrunPageThemeT
{
    COLORREF bg;        // 页面背景
    COLORREF bgPanel;   // 面板 / 输入底色
    COLORREF text;      // 主文字
    COLORREF textDim;   // 弱化文字（说明/备注）
} AlmrunPageTheme;

// ---- 插件暴露给宿主的接口（AlmrunGetPlugin 返回静态实例） ----
//
// 除 Init/Apply/Shutdown 外均为能力专属可选入口：kinds 未声明的位，宿主不
// 调用对应指针；声明了能力则指针必须非 NULL（宿主加载时会校验并裁剪）。
struct AlmrunPluginApiT
{
    DWORD          apiVer;        // 必须 == ALMRUN_PLUGIN_API_VER（版本强绑定，
                                  // 宿主加载时硬校验，错配直接拒载）
    DWORD          kinds;         // 能力位（ALMRUN_PCF_* 按位或），不得为 0
    const wchar_t* name;          // 稳定标识（目录名），如 L"gesture"
    const wchar_t* displayName;   // UI 显示名

    // 一次性初始化。返回 FALSE = 拒绝加载（宿主 FreeLibrary 跳过）。
    BOOL (*Init)(AlmrunPluginApiT* self, AlmrunHostApi host, AlmrunHostCtx hostCtx);

    // 配置/命令映射变化（启动、参数保存、脚本重载后命令重建）：
    // 重读 ini、重建内部状态、装/卸钩子。幂等。
    // ALMRUN_PCF_COMMANDS 插件：命令集变化也经 Apply 重新声明（见 GetCommands）。
    void (*Apply)();

    // [ALMRUN_PCF_CONFIG] DEPRECATED —— 新插件改用下面的 CreateConfigPage。
    // 用户在参数配置对话框点「设置…」：插件弹出自己的模态配置对话框，关闭时
    // 自行写 ini（宿主随后统一 ApplyAll）。仅当配置 UI 装不下内嵌页（宿主容器
    // 约 370px 宽且不可缩放）时才声明本能力。
    void (*ShowConfig)(HWND parent);

    // [ALMRUN_PCF_GESTURE] 命令编辑区「录制手势」：全屏浮层录制。
    // 成功填 buf（规范化 "UDLR" 序列）返回 TRUE；取消返回 FALSE。
    BOOL (*RecordGesture)(HWND parent, wchar_t* buf, DWORD cchBuf);

    // [ALMRUN_PCF_COMMANDS] 枚举当前命令集：*items 指向插件自有数组（静态或
    // Apply 间稳定），返回条目数（可为 0）。宿主仅在 LoadAll 后与每次 Apply
    // 后调用一次并立即拷贝。数组按 sizeof(AlmrunExtCmd) 定长排布。
    DWORD (*GetCommands)(const AlmrunExtCmd** items);

    // [ALMRUN_PCF_COMMANDS / ALMRUN_PCF_QUERY] 回调命令执行（path 为空/带
    // 回调语义的命令）。返回 TRUE = 已处理。声明任一种能力且提供回调命令
    // 时本入口必须非 NULL。
    BOOL (*ExecuteCommand)(const wchar_t* id);

    // 卸载前清理（卸钩子、销毁窗口、GdiplusShutdown）。之后宿主 FreeLibrary。
    void (*Shutdown)();

    // 插件自身产品版本号（1 起；0 = 未声明）。宿主在插件管理对话框展示。
    unsigned         pluginVer;

    // [ALMRUN_PCF_QUERY] 动态查询：宿主每次输入过滤（文本非空）时调用一次，
    // 把当前输入原文给插件做匹配。命中则 *items 指向插件自有的 AlmrunExtCmd
    // 数组，并以一个 id==NULL 的哨兵条目结束（宿主据此停止，无需计数）；
    // 无命中时 *items 置 NULL 或只给哨兵均可。返回 FALSE = 本轮不参与。
    // 同步且轻量（毫秒级）：结果在过滤函数内立即被宿主拷贝，指针无需存活。
    BOOL (*Query)(const wchar_t* text, const AlmrunExtCmd** items);

    // [ALMRUN_PCF_PAGE] 宿主内嵌配置页：宿主「插件设置」对话框为插件准备一个
    // 已建好、已应用主题的容器子窗口 hwndPage（WS_CHILD，背景由 theme->bg
    // 填充），插件在其中创建自己的配置控件（标准控件/子窗口皆可，直接以
    // hwndPage 为父；需要接收控件通知（WM_COMMAND 等）时，插件应自建根子
    // 窗口或子类化 hwndPage）。theme 指向宿主【栈上临时】主题板，只在本次
    // 调用有效——插件跨消息使用必须按值拷贝（见 AlmrunPageTheme 生命周期
    // 契约），不得保存指针。返回 TRUE = 页面创建成功。页面生命周期随容器：
    // 宿主切换插件或关闭对话框时销毁 hwndPage，全部子控件随之销毁，不再回调清理。
    // 控件值变更时插件应立即写回自身 ini（沿用现有「插件自行持配置」约定）。
    // 声明本能力时 CreateConfigPage 必须非 NULL。
    BOOL (*CreateConfigPage)(HWND hwndPage, const AlmrunPageTheme* theme);
};
typedef AlmrunPluginApiT AlmrunPluginApi;

// 插件唯一必须导出的符号：
//   extern "C" __declspec(dllexport) AlmrunPluginApi* __cdecl AlmrunGetPlugin();
typedef AlmrunPluginApi* (__cdecl* PFN_AlmrunGetPlugin)();
