#ifndef SIDEANIM_H
#define SIDEANIM_H

#include <windows.h>   // BYTE / LONGLONG / wchar_t

// 副岛动画 DLL 接口（C ABI，跨边界只传指针/整数，不传 C++ 对象）
// 主程序 = Mobile1.3.cpp，DLL = sideanim.dll
#ifdef SIDEANIM_EXPORTS
#define SAAPI __declspec(dllexport)
#else
#define SAAPI __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

// 内容类型（跟主程序 enum 对齐）
// 0=无 1=时间 2=播放器 3=消息
#define SA_NONE    0
#define SA_TIME    1
#define SA_PLAYER  2
#define SA_MSG     3

// 初始化（读 sideanim.ini）。dll 与主 exe 同目录。
SAAPI void  SideAnim_Init(const wchar_t* iniPath);

// 时钟推进：nowMs = 当前毫秒；mainX/Y/W/H = 主岛屏幕矩形；返回是否有动画在跑
SAAPI int   SideAnim_Tick(LONGLONG nowMs, int mainX, int mainY, int mainW, int mainH);

// 显示一个副岛，返回 slot（0=右 1=左）；满 2 个顶掉最旧
SAAPI int   SideAnim_Show(int kind, const wchar_t* msg);
// 指定槽位显示（测试中心要精确控制左/右）：slot 0=右 1=左
SAAPI int   SideAnim_ShowAt(int kind, int slot, const wchar_t* msg);

// 收起：kind=-1 全收
SAAPI void  SideAnim_Hide(int kind);

// 是否有任何副岛在显示/动画中（主程序用来决定要不要 16ms 刷）
SAAPI int   SideAnim_Active();

// 取副岛矩形（画布坐标），给主程序补 alpha 用，避免每像素重算几何。
// rects[2][4] = {x,y,w,h}（画布内坐标），cnt = 有效个数。
SAAPI void  SideAnim_GetRects(int rects[2][4], int* cnt);

// 画副岛 + 影子桥。
// p = 画布 BGRA 首地址；stride = 每行字节；cw/ch = 画布尺寸；cnv = 画布在屏幕的 x 偏移
// mainX/Y/W/H = 主岛屏幕矩形；cov = 封面 BGRA（可为 NULL），covS = 封面边长
SAAPI void  SideAnim_Draw(BYTE* p, int stride, int cw, int ch, int cnv,
                          int mainX, int mainY, int mainW, int mainH,
                          const BYTE* cov, int covS);

// 点中哪个副岛：返回 slot(0/1)，-1=没点中。传屏幕坐标。
SAAPI int   SideAnim_HitTest(int px, int py);

// 取指定副岛的内容类型（主程序点击展开时用）
SAAPI int   SideAnim_Kind(int slot);

// 取消息文字（主程序点击展开时用）
SAAPI void  SideAnim_GetMsg(int slot, wchar_t* out, int n);

// ===== 副岛"顶主岛"状态机（2026-11-21 用户纠正的语义）=====
// 点副岛：副岛自己移动+放大到主岛位置（吞掉主岛）；收起：反向缩回副位。
// 返回 1 表示"副岛正在占用主位"，主程序应暂停画主岛（让 DLL 画放大的副岛）。
SAAPI int   SideAnim_Occupying();
// 让 slot 这个副岛"展开成独立大岛"（自己放大，不覆盖主岛）。传目标大岛矩形（屏幕坐标）
SAAPI void  SideAnim_Occupy(int slot, int targetX, int targetY, int targetW, int targetH);
SAAPI void  SideAnim_OccupyLin(int slot, int targetX, int targetY, int targetW, int targetH);   // G4：线性平移版（回收/召唤过渡）
// 收回占用中的副岛（反向动画，结束后主程序恢复原主岛状态）
SAAPI void  SideAnim_Release();
SAAPI void  SideAnim_ReleaseKeep();   // G4：滑回副位但不销毁
SAAPI void  SideAnim_SetNoBridge(int on);   // 2026-11-29：副岛用天空背景时禁用金色影子桥
// 占用动画是否还在跑（主程序用来决定 16ms 刷）
SAAPI int   SideAnim_OccupyingMoving();
// 当前占用主位的副岛类型（SA_PLAYER/SA_MSG/SA_NONE）
SAAPI int   SideAnim_OccupiedKind();
// 展开动画已完成且保持展开（主程序据此切到真正的播放器大岛）
SAAPI int   SideAnim_OccupiedDone();

// ===== 副岛并回迷你岛（2026-11-30）=====
// 把某个副岛从当前位置平滑收进目标矩形（迷你岛），走 easeInOutCubic（非线性）。
// 末段自动淡出，主程序在 MergeP 到 900 左右切真迷你岛，接缝看不出来。
// base = 目标底板色（RGB），动画里从当前深色插值过去。
SAAPI int   SideAnim_MergeTo(int slot, int x, int y, int w, int h, int rx, int ry, int ms, COLORREF base);
SAAPI void  SideAnim_MergeGo();       // 主岛收完了，开始滑（之前原地等）
SAAPI int   SideAnim_MergeP();        // 0..1000；-1 = 没在合并
SAAPI int   SideAnim_MergeSlot();     // -1 = 没在合并
SAAPI int   SideAnim_MergeAlpha(int slot);   // 0..255（末段淡出用）
SAAPI void  SideAnim_MergeAbort();    // 立即撤销（外部打断）
SAAPI void  SideAnim_HideSlot(int slot);     // 只收某一个槽（不影响另一槽）

#ifdef __cplusplus
}
#endif
#endif
