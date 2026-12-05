// sideanim.cpp —— 副岛动画 DLL（2026-11-21）
// 三段式形变：细缝(贴主岛) → 拉伸(细长条向外抽) → 变宽(圆→长方圆) → 到位
#define SIDEANIM_EXPORTS
#include "sideanim.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <cstdio>

// ===== 参数（从 sideanim.ini 读，改数字就能调手感）=====
struct Cfg
{
    int stretchMs;      // 拉伸阶段时长
    int widenMs;        // 变宽阶段时长
    int settleMs;       // 到位微调时长
    int collapseMs;     // 收起时长
    double startThick;  // 细长条高度占主岛比例
    int    startW;      // 起点宽度 px
    int    bridgeGap;   // 影子桥最大间距
    int    bridgeA;     // 影子桥强度
    double notchW;      // 时间副岛宽度（占高度倍数）
};
static Cfg C;
static void DefaultCfg()
{
    C.stretchMs = 170; C.widenMs = 150; C.settleMs = 60; C.collapseMs = 260;
    C.startThick = 0.30; C.startW = 3; C.bridgeGap = 40; C.bridgeA = 110; C.notchW = 3.1;
}
static int IniInt(const wchar_t* ini, const wchar_t* key, int def)
{
    return (int)GetPrivateProfileIntW(L"Morph", key, def, ini);
}
SAAPI void SideAnim_Init(const wchar_t* iniPath)
{
    DefaultCfg();
    if (iniPath && iniPath[0])
    {
        C.stretchMs  = IniInt(iniPath, L"StretchMs",  C.stretchMs);
        C.widenMs    = IniInt(iniPath, L"WidenMs",    C.widenMs);
        C.settleMs   = IniInt(iniPath, L"SettleMs",   C.settleMs);
        C.collapseMs = IniInt(iniPath, L"CollapseMs", C.collapseMs);
        C.startW     = IniInt(iniPath, L"StartW",     C.startW);
        C.bridgeGap  = IniInt(iniPath, L"BridgeGap",  C.bridgeGap);
        C.bridgeA    = IniInt(iniPath, L"BridgeA",    C.bridgeA);
        wchar_t buf[64];
        GetPrivateProfileStringW(L"Morph", L"StartThick", L"0.30", buf, 64, iniPath);
        double d = _wtof(buf); if (d > 0.05 && d < 1.0) C.startThick = d;
        GetPrivateProfileStringW(L"Morph", L"NotchW", L"3.1", buf, 64, iniPath);
        d = _wtof(buf); if (d > 1.0 && d < 8.0) C.notchW = d;
    }
}

// ===== 副岛状态 =====
struct Side
{
    int    kind;         // SA_*
    int    slot;         // 0=右 1=左
    LONGLONG bornMs;     // 出生时刻
    LONGLONG dieMs;      // >0 收起中
    wchar_t msg[128];
};
static Side S[2];
static int g_mainX=0, g_mainY=0, g_mainW=0, g_mainH=0;

// ===== 副岛顶主岛（占用主位）=====
// g_occSlot: -1=没占用；>=0=该 slot 的副岛正占用主位
// g_occT: 0→1 顶上去，1→0 缩回来
static int   g_occSlot = -1;
static float g_occT = 0.0f;
static bool  g_occLinear = false;       // G4（2026-11-24 用户）：线性平移（回收/召唤过渡指定线性）
static bool  g_occKeepAlive = false;   // G4（2026-11-25）：ReleaseKeep —— 滑回副位后不销毁副岛
static bool  g_occAnimating = false;   // 展开/缩回动画进行中（false=静止保持）
static bool  g_occReleasing = false;   // true=正在缩回
static LONGLONG g_occStart = 0;
static int   OCC_MS = 720;             // 展开/缩回动画时长（用户：340太快看不清 → 720）
static int   g_occTargetX=0, g_occTargetY=0, g_occTargetW=0, g_occTargetH=0;  // 展开成的大岛矩形（屏幕坐标）

// ===== 副岛并回迷你岛（2026-11-30）=====
static int   g_mgSlot = -1;
static LONGLONG g_mgT0 = 0;
static int   g_mgMs = 560;
static int   g_mgX=0, g_mgY=0, g_mgW=0, g_mgH=0, g_mgRx=0, g_mgRy=0;
static int   g_mgCR=12, g_mgCG=12, g_mgCB=14;
static int   g_mgFrom[6] = {0,0,0,0,0,0};
static bool  g_mgGo = false;

static float EaseIo(float t)
{
    if (t < 0) t = 0; if (t > 1) t = 1;
    if (t < 0.5f) return 4.0f * t * t * t;
    float u = -2.0f * t + 2.0f;
    return 1.0f - u * u * u * 0.5f;
}

static float MergeP()
{
    if (g_mgSlot < 0) return -1.0f;
    if (!g_mgGo) return 0.0f;
    float p = (float)(GetTickCount64() - g_mgT0) / (float)g_mgMs;
    if (p < 0) p = 0; if (p > 1) p = 1;
    return p;
}

// MergeGo 之前原地不动（等主岛收干净），之后才滑 —— 否则副岛会从正在缩小的主岛上压过去
static float MergeEase()
{
    return EaseIo(MergeP());
}

static int MergeAlpha(int slot)
{
    if (slot != g_mgSlot) return 255;
    float p = MergeP();
    if (p < 0.93f) return 255;
    float k = (p - 0.93f) / 0.07f;
    if (k > 1) k = 1;
    return (int)(255.0f * (1.0f - k));
}

// 动画总时长
static int TotalMs() { return C.stretchMs + C.widenMs + C.settleMs; }

// 计算某副岛"当前进度" t (0..1)，收起时反向
static float Progress(const Side& s, LONGLONG /*now*/)
{
    // 统一用内部 GetTickCount64（跟 bornMs/dieMs 同源）；now 参数是主程序 QPC 时钟，基准不同
    LONGLONG now = (LONGLONG)GetTickCount64();
    if (s.kind == SA_NONE) return 0;
    if (s.dieMs > 0)
    {
        float t = 1.0f - (float)(now - s.dieMs) / C.collapseMs;
        if (t < 0) t = 0;
        return t;
    }
    float t = (float)(now - s.bornMs) / TotalMs();
    if (t < 0) t = 0; if (t > 1) t = 1;
    return t;
}

// 三段式缓动：返回 {宽,高,x偏移伸出比例,圆角系数}
// t: 0..1；阶段A 拉伸(细长条向外抽) / 阶段B 变宽(圆→长方圆) / 阶段C 到位
struct Morph { int w, h, rx, ry; float reach; };
static Morph CalcMorph(int kind, int slot, float t, int mainH)
{
    Morph m;
    // 2026-11-23 用户："副岛大小固定，应该等于测试中心'主岛+右侧时间'那一栏的岛"
    // 原来 targetH/W 跟着 mainH 走 —— 主岛从倒计时小岛(56)变大岛(80)时副岛也跟着长，
    // 看着像"副岛跟着主岛走"。现在固定用 NOTCH 基准高(56)，不管主岛什么形态。
    const int FIXED_H = 56;                       // = MINI_HEIGHT，测试中心主岛+右侧时间那一栏的尺寸
    int targetH = FIXED_H;
    int targetW = (kind == SA_TIME) ? (int)(FIXED_H * C.notchW) : FIXED_H;
    int thinW = C.startW;
    int thinH = std::max(4, (int)(FIXED_H * C.startThick));

    // ★ 用户要的：平移和变大【同步线性】+ 果冻感（冲过头再回弹）
    // 一个 easing 同时驱动 reach / 宽 / 高 —— 不再"先平移后变大"。
    // easeOutBack: 冲到 ~1.1 再落回 1.0，就是果冻那一下。
    float p = t;
    if (p < 0) p = 0; if (p > 1) p = 1;
    const float c1 = 1.30f, c3 = c1 + 1.0f;                  // 过冲量（可调，越小越柔）
    float u = p - 1.0f;
    float back = 1.0f + c3 * u * u * u + c1 * u * u;         // easeOutBack
    // 果冻阻尼：前半段用 back 冲过头，后半段回落到 1（back 本身在 p=1 时=1）
    float e = back;

    // 位移和尺寸同步用 e：一边往外冲，一边从小圆长成目标形状
    m.reach = e;
    m.w = thinW + (int)((targetW - thinW) * e);
    m.h = thinH + (int)((targetH - thinH) * e);
    if (m.w > targetW * 12 / 10) m.w = targetW * 12 / 10;    // 别冲太离谱
    if (m.h > targetH * 12 / 10) m.h = targetH * 12 / 10;

    // 圆角：起点是"细长圆端"(rx≈w/2, ry=h/2)，终点按内容（时间=胶囊 ry=h/2；其它=圆 ry=w/2）
    int rxStart = std::min(thinW, thinH) / 2;
    int ryStart = thinH / 2;
    int rxEnd   = std::min(targetW, targetH) / 2;
    int ryEnd   = (kind == SA_TIME) ? targetH / 2 : targetW / 2;
    m.rx = rxStart + (int)((rxEnd - rxStart) * e);
    m.ry = ryStart + (int)((ryEnd - ryStart) * e);

    if (m.w < 3) m.w = 3;
    if (m.h < 4) m.h = 4;
    if (m.rx < 2) m.rx = 2;
    if (m.ry < 2) m.ry = 2;
    return m;
}

// 计算副岛屏幕矩形（帧首算一次，缓存给主程序补alpha用）
struct Rect { int x, y, w, h, rx, ry; };
static Rect g_rect[2];
static int  g_rectCnt = 0;

static void ComputeRects(LONGLONG now)
{
    g_rectCnt = 0;
    for (int i = 0; i < 2; i++)
    {
        const Side& s = S[i];
        if (s.kind == SA_NONE) continue;
        float t = Progress(s, now);
        if (t <= 0.001f) continue;
        Morph m = CalcMorph(s.kind, s.slot, t, g_mainH);
        // 起点：贴主岛边缘内；终点：主岛旁边（留 gap）
        int edge  = (s.slot == 0) ? (g_mainX + g_mainW - 2) : (g_mainX + 2);
        // 2026-11-23 用户："两边留白减少" → 间距从 gap/3 减到 gap/6（20px→10px）
        int finalX = (s.slot == 0) ? (g_mainX + g_mainW + C.bridgeGap/6)
                                   : (g_mainX - m.w - C.bridgeGap/6);
        int x = (int)(edge + (finalX - edge) * m.reach);
        int y = g_mainY + (g_mainH - m.h) / 2;
        if (i == g_mgSlot)
        {
            float e = MergeEase();
            x = (int)(g_mgFrom[0] + (g_mgX - g_mgFrom[0]) * e);
            y = (int)(g_mgFrom[1] + (g_mgY - g_mgFrom[1]) * e);
            m.w  = (int)(g_mgFrom[2] + (g_mgW  - g_mgFrom[2]) * e);
            m.h  = (int)(g_mgFrom[3] + (g_mgH  - g_mgFrom[3]) * e);
            m.rx = (int)(g_mgFrom[4] + (g_mgRx - g_mgFrom[4]) * e);
            m.ry = (int)(g_mgFrom[5] + (g_mgRy - g_mgFrom[5]) * e);
        }
        g_rect[g_rectCnt].x = x; g_rect[g_rectCnt].y = y;
        g_rect[g_rectCnt].w = m.w; g_rect[g_rectCnt].h = m.h;
        g_rect[g_rectCnt].rx = m.rx; g_rect[g_rectCnt].ry = m.ry;
        g_rectCnt++;
    }
}

// ===== 导出函数 =====
SAAPI int SideAnim_Tick(LONGLONG nowMs, int mainX, int mainY, int mainW, int mainH)
{
    g_mainX = mainX; g_mainY = mainY; g_mainW = mainW; g_mainH = mainH;
    bool moving = false;

    // 占用主位动画推进（副岛顶上去 / 缩回来）
    if (g_occSlot >= 0)
    {
        // ★ 2026-11-21 修"展开后一小会立刻缩回"：
        // 原来展开完成把 g_occRising 设 false，下一帧直接进 else 缩回分支（g_occStart 没重置）
        // → 刚展开就往回缩。现在展开完成后【静止保持 g_occT=1】，只有 Release() 才启动缩回。
        if (g_occAnimating)
        {
            float p = (float)(GetTickCount64() - g_occStart) / OCC_MS;
            if (p < 0) p = 0; if (p > 1) p = 1;
            if (!g_occReleasing)
            {
                g_occT = p;
                if (p >= 1) { g_occT = 1; g_occAnimating = false; }   // 展开完成，保持
            }
            else
            {
                g_occT = 1.0f - p;
                if (p >= 1)
                {
                    g_occT = 0;
                    // G4（2026-11-25）：停靠召唤用的 ReleaseKeep —— 滑回副位后**不销毁**，
                    // 副岛要留在倒计时旁边当实时时间。普通 Release 仍保持"收紧即销毁"的老语义。
                    if (!g_occKeepAlive && S[g_occSlot].dieMs <= 0) S[g_occSlot].dieMs = nowMs;
                    g_occKeepAlive = false;
                    g_occSlot = -1; g_occAnimating = false; g_occReleasing = false;
                }
            }
            moving = true;
        }
    }

    if (g_mgSlot >= 0)
    {
        if (S[g_mgSlot].kind == SA_NONE || MergeP() >= 1.0f)
        {
            if (S[g_mgSlot].kind != SA_NONE) memset(&S[g_mgSlot], 0, sizeof(S[g_mgSlot]));
            g_mgSlot = -1;
        }
        moving = true;
    }

    for (int i = 0; i < 2; i++)
    {
        if (S[i].kind == SA_NONE) continue;
        if (S[i].dieMs > 0 && Progress(S[i], nowMs) <= 0)
        {
            memset(&S[i], 0, sizeof(S[i]));
            moving = true;
        }
        else if (Progress(S[i], nowMs) < 1.0f) moving = true;
    }
    ComputeRects(nowMs);
    return moving ? 1 : 0;
}

SAAPI int SideAnim_Show(int kind, const wchar_t* msg)
{
    int slot = 0;
    if (S[0].kind != SA_NONE && S[1].kind != SA_NONE)
        slot = (S[0].bornMs <= S[1].bornMs) ? 0 : 1;   // 顶掉最旧
    else if (S[0].kind == SA_NONE) slot = 0;
    else slot = 1;
    return SideAnim_ShowAt(kind, slot, msg);
}

SAAPI int SideAnim_ShowAt(int kind, int slot, const wchar_t* msg)
{
    if (slot < 0 || slot >= 2) slot = 0;
    // 2026-11-29 修"占用主位状态残留"：被顶掉的正好是占用中的那位 → 先把占用复位
    if (slot == g_occSlot)
    {
        g_occSlot = -1; g_occT = 0.0f;
        g_occAnimating = false; g_occReleasing = false; g_occLinear = false;
    }
    if (slot == g_mgSlot) g_mgSlot = -1;
    memset(&S[slot], 0, sizeof(S[slot]));
    S[slot].kind = kind;
    S[slot].slot = slot;
    S[slot].bornMs = GetTickCount64();
    S[slot].dieMs = 0;
    if (msg) wcsncpy_s(S[slot].msg, 128, msg, _TRUNCATE);
    return slot;
}

SAAPI void SideAnim_Hide(int kind)
{
    LONGLONG now = GetTickCount64();
    for (int i = 0; i < 2; i++)
    {
        if (S[i].kind == SA_NONE) continue;
        if (kind < 0 || S[i].kind == kind)
        {
            if (i == g_mgSlot) { memset(&S[i], 0, sizeof(S[i])); g_mgSlot = -1; continue; }
            if (S[i].dieMs <= 0) S[i].dieMs = now;
            // 2026-11-29：强制收起占用中的那位 → 占用状态一起复位，别让 Occupying() 一直为真
            if (i == g_occSlot)
            {
                g_occSlot = -1; g_occT = 0.0f;
                g_occAnimating = false; g_occReleasing = false; g_occLinear = false;
            }
        }
    }
}

SAAPI int SideAnim_Active()
{
    return (S[0].kind != SA_NONE || S[1].kind != SA_NONE) ? 1 : 0;
}

SAAPI void SideAnim_GetRects(int rects[2][4], int* cnt)
{
    for (int i = 0; i < 2; i++)
    {
        rects[i][0] = g_rect[i].x; rects[i][1] = g_rect[i].y;
        rects[i][2] = g_rect[i].w; rects[i][3] = g_rect[i].h;
    }
    if (cnt) *cnt = g_rectCnt;
}

// 圆角矩形覆盖率（DLL 内部，只在画岛时用，不在逐像素补alpha里调）
static float Cover(int lx, int ly, int w, int h, int rx, int ry)
{
    if (w <= 0 || h <= 0) return 0;
    if (lx < 0 || ly < 0 || lx >= w || ly >= h) return 0;
    // ★ 2026-11-21 修"只有半边有圆、且不固定"：rx/ry 必须 clamp 到半宽/半高。
    // 展开动画里圆角半径按插值可能 > w/2，导致下面 w-rx < rx，clamp 翻车 → 只有一半裁圆。
    if (rx > w / 2) rx = w / 2;
    if (ry > h / 2) ry = h / 2;
    if (rx < 1) rx = 1;
    if (ry < 1) ry = 1;
    int cx = (lx < rx) ? rx : (lx > w - rx ? w - rx : lx);
    int cy = (ly < ry) ? ry : (ly > h - ry ? h - ry : ly);
    float dx = (float)(lx - cx), dy = (float)(ly - cy);
    // 简化：只在四角做圆判断
    bool inX = (lx < rx || lx >= w - rx);
    bool inY = (ly < ry || ly >= h - ry);
    if (inX && inY)
    {
        float nx = dx / rx, ny = dy / ry;
        float d = nx * nx + ny * ny;
        if (d > 1.0f) return 0;
    }
    (void)cx; (void)cy;
    return 1.0f;
}

static void Put(BYTE* p, int stride, int W, int H, int cx, int cy,
                int r, int g, int b, int a)
{
    if (a <= 0 || cx < 0 || cy < 0 || cx >= W || cy >= H) return;
    BYTE* q = p + ((size_t)cy * stride + cx) * 4;
    q[0] = (BYTE)((b * a + q[0] * (255 - a)) / 255);
    q[1] = (BYTE)((g * a + q[1] * (255 - a)) / 255);
    q[2] = (BYTE)((r * a + q[2] * (255 - a)) / 255);
    q[3] = (BYTE)(a + q[3] * (255 - a) / 255);
}

// 影子桥：画在主岛和副岛之间、上层（用户要"明显"）
static bool g_noBridge = false;
SAAPI void SideAnim_SetNoBridge(int on) { g_noBridge = (on != 0); }
static void Bridge(BYTE* p, int stride, int cw, int ch, int cnv,
                   int ax, int aw, int bx, int bw, int y, int h, int t)
{
    if (g_noBridge) return;   // 副岛走天空背景时不要桥（金色影子压在天空上很怪）
    int left  = std::min(ax + aw, bx + bw);
    int right = std::max(ax, bx);
    int gap = left - right;
    if (gap <= 0 || gap > C.bridgeGap) return;
    // 动画期强度渐入（用户要"明显"，全程可见不淡出）
    int maxA = C.bridgeA;
    for (int x = right; x < left; x++)
    {
        float d0 = (float)(x - right) / (gap + 1);
        float pull = 1.0f - 4.0f * d0 * (1.0f - d0);   // 两端强、中间弱
        int a = (int)(maxA * pull);
        if (a <= 0) continue;
        int cx = x - cnv;
        if (cx < 0 || cx >= cw) continue;
        for (int yy = y + h/3; yy < y + h*2/3; yy++)
        {
            if (yy < 0 || yy >= ch) continue;
            float vy = 1.0f - fabsf((float)(yy - (y + h/2)) / (float)(h/3 + 1));
            int aa = (int)(a * vy);
            // 暖金色影子桥（用户要"明显"），比底板亮，在黑底上清晰可见
            Put(p, stride, cw, ch, cx, yy, 196, 165, 96, aa);
        }
    }
}

SAAPI void SideAnim_Draw(BYTE* p, int stride, int cw, int ch, int cnv,
                         int mainX, int mainY, int mainW, int mainH,
                         const BYTE* cov, int covS)
{
    LONGLONG now = GetTickCount64();
    ComputeRects(now);
    for (int i = 0; i < g_rectCnt; i++)
    {
        // 找到对应 slot（g_rect 顺序 = 遍历顺序，S[kind!=NONE] 的顺序）
        int slot = -1, seen = 0;
        for (int k = 0; k < 2; k++)
        {
            if (S[k].kind == SA_NONE) continue;
            if (seen == i) { slot = k; break; }
            seen++;
        }
        if (slot < 0) continue;
        Rect& r = g_rect[i];
        float t = Progress(S[slot], now);

        // ★ 占用主位：被点的副岛自己移动+放大到主岛位置（不是主岛变身）
        // g_occT: 0=在副位, 1=完全占据主位；默认 easeOutBack 带果冻过冲，
        // G4 停靠（SideAnim_OccupyLin）走线性平移（用户指定回收/召唤过渡为线性）。
        if (slot == g_occSlot && g_occT > 0)
        {
            float e;
            if (g_occLinear) e = g_occT;
            else
            {
                float u = g_occT - 1.0f;
                const float c1 = 1.22f, c3 = c1 + 1.0f;
                e = 1.0f + c3 * u * u * u + c1 * u * u;   // 冲过头再回弹
                if (e < 0) e = 0;
            }
            // 目标 = 独立大岛矩形（不是主岛位置，不覆盖迷你岛）
            r.x = (int)(r.x + (g_occTargetX - r.x) * e);
            r.y = (int)(r.y + (g_occTargetY - r.y) * e);
            r.w = (int)(r.w + (g_occTargetW - r.w) * e);
            r.h = (int)(r.h + (g_occTargetH - r.h) * e);
            r.rx = std::min(r.w, r.h) / 2;
            r.ry = std::min(r.w, r.h) / 2;
        }
        int sx = r.x - cnv;

        bool merging = (slot == g_mgSlot);
        float mge = merging ? MergeEase() : 0.0f;

        // 影子桥（画在副岛之前 → 但位置在两岛之间，不会被副岛盖住，因为桥在间隙里）
        if (!merging)
            Bridge(p, stride, cw, ch, cnv, mainX, mainW, r.x, r.w,
                   mainY + (mainH - r.h)/2, r.h, t);

        // 岛身：圆角底板 + 柔和垂直渐变（用户："硬直角边框、没有天气"）
        // 展开成的大岛用深蓝灰→近黑的渐变 + 顶部一抹暖光，跟主岛天空风格接近，不再是死黑方块。
        // 用户："不是透明，是像一层浅白沙" → 满不透明，别透出亮桌面发白
        int alpha = (int)(255 * (t < 0.2f ? t / 0.2f : 1.0f));
        if (merging) alpha = alpha * MergeAlpha(slot) / 255;
        bool expanded = (slot == g_occSlot && g_occT > 0.5f);
        for (int dy = 0; dy < r.h; dy++)
        {
            float v = (float)dy / (float)(r.h > 1 ? r.h - 1 : 1);
            int br, bg, bb;
            if (expanded)
            {
                // 展开的大岛：深色底（用户："浅白沙"——去掉顶部高光，别发白）
                br = (int)(20 + 10 * (1.0f - v));
                bg = (int)(22 + 11 * (1.0f - v));
                bb = (int)(27 + 13 * (1.0f - v));
            }
            else if (merging)
            {
                br = 12 + (int)((g_mgCR - 12) * mge);
                bg = 12 + (int)((g_mgCG - 12) * mge);
                bb = 14 + (int)((g_mgCB - 14) * mge);
            }
            else { br = 12; bg = 12; bb = 14; }   // 未展开：纯深色，不透白
            for (int dx = 0; dx < r.w; dx++)
            {
                float cv = Cover(dx, dy, r.w, r.h, r.rx, r.ry);
                if (cv <= 0) continue;
                Put(p, stride, cw, ch, sx + dx, r.y + dy,
                    br, bg, bb, (int)(alpha * cv));
            }
        }

        // 内容
        if (S[slot].kind == SA_PLAYER && cov && covS >= 8)
        {
            // 用户：展开后要跟正常音乐岛一样 —— 封面在【左】，字幕居中，开关在右。
            bool expandedPlayer = (slot == g_occSlot && g_occT > 0.5f && r.w > r.h * 2);
            // 小副岛（圆形）封面居中；展开大岛封面靠左（岛高左右，右边留给字幕+按钮）
            int cs;
            int ox, oy;
            if (expandedPlayer)
            {
                cs = r.h - 8; if (cs > covS) cs = covS;
                ox = sx + 6; oy = r.y + (r.h - cs)/2;
            }
            else
            {
                cs = std::min(r.w, r.h) - 6; if (cs > covS) cs = covS;
                ox = sx + (r.w - cs)/2; oy = r.y + (r.h - cs)/2;
            }
            if (cs >= 4)
            {
                bool roundSide = (abs(r.w - r.h) <= 4);   // 小圆副岛封面裁成正圆
                float cr = cs / 2.0f;
                for (int dy = 0; dy < cs; dy++)
                    for (int dx = 0; dx < cs; dx++)
                    {
                        // 裁剪：圆形副岛用圆心距裁成正圆；其它用岛的圆角
                        if (roundSide)
                        {
                            float ddx = dx + 0.5f - cr, ddy = dy + 0.5f - cr;
                            if (ddx*ddx + ddy*ddy > cr*cr) continue;
                        }
                        else if (Cover(dx + (ox - sx), dy + (oy - r.y), r.w, r.h, r.rx, r.ry) <= 0) continue;
                        int sy = dy * covS / cs, sx2 = dx * covS / cs;   // 按比例采样整张图
                        int src = (sy * covS + sx2) * 4;
                        int a = cov[src+3] * alpha / 255;
                        Put(p, stride, cw, ch, ox+dx, oy+dy,
                            cov[src+2], cov[src+1], cov[src], a);
                    }
            }
        }
        // 时间/消息文字：DLL 内不画字（交给主程序画，避免跨DLL字体句柄问题）
        // 主程序在 SideAnim_Draw 之后，用 GetRects 自己画文字。
    }
}

SAAPI int SideAnim_HitTest(int px, int py)
{
    for (int i = 0; i < g_rectCnt; i++)
        if (px >= g_rect[i].x && px < g_rect[i].x + g_rect[i].w &&
            py >= g_rect[i].y && py < g_rect[i].y + g_rect[i].h)
        {
            // 找对应 slot
            int slot = -1, seen = 0;
            for (int k = 0; k < 2; k++)
            {
                if (S[k].kind == SA_NONE) continue;
                if (seen == i) { slot = k; break; }
                seen++;
            }
            return slot;
        }
    return -1;
}

SAAPI int SideAnim_Kind(int slot)
{
    if (slot < 0 || slot >= 2) return SA_NONE;
    return S[slot].kind;
}

SAAPI void SideAnim_GetMsg(int slot, wchar_t* out, int n)
{
    if (slot < 0 || slot >= 2 || !out || n <= 0) { if (out) out[0] = 0; return; }
    wcsncpy_s(out, n, S[slot].msg, _TRUNCATE);
}

// ===== 副岛顶主岛：导出实现 =====
SAAPI int SideAnim_Occupying() { return g_occSlot >= 0 ? 1 : 0; }

SAAPI int SideAnim_OccupyingMoving()
{
    if (g_occSlot < 0) return 0;
    return g_occAnimating ? 1 : 0;
}

SAAPI int SideAnim_OccupiedKind()
{
    return (g_occSlot >= 0) ? S[g_occSlot].kind : SA_NONE;
}

SAAPI void SideAnim_Occupy(int slot, int targetX, int targetY, int targetW, int targetH)
{
    if (slot < 0 || slot >= 2 || S[slot].kind == SA_NONE) return;
    g_occLinear = false;                    // 常规展开：果冻感
    g_occSlot = slot;
    g_occT = 0;
    g_occAnimating = true;
    g_occReleasing = false;
    g_occStart = GetTickCount64();
    g_occTargetX = targetX; g_occTargetY = targetY;
    g_occTargetW = targetW; g_occTargetH = targetH;
}

// G4（2026-11-24 用户）：线性平移版占用 —— 多岛回收倒计时/召唤的过渡指定线性
SAAPI void SideAnim_OccupyLin(int slot, int targetX, int targetY, int targetW, int targetH)
{
    if (slot < 0 || slot >= 2 || S[slot].kind == SA_NONE) return;
    g_occLinear = true;
    g_occSlot = slot;
    g_occT = 0;
    g_occAnimating = true;
    g_occReleasing = false;
    g_occStart = GetTickCount64();
    g_occTargetX = targetX; g_occTargetY = targetY;
    g_occTargetW = targetW; g_occTargetH = targetH;
}

SAAPI void SideAnim_Release()
{
    if (g_occSlot < 0) return;
    g_occKeepAlive = false;
    g_occAnimating = true;
    g_occReleasing = true;
    g_occStart = GetTickCount64();
}

// G4（2026-11-25）：滑回副位但**不销毁**副岛 —— 停靠召唤回来时，实时时间副岛要留在倒计时旁边
SAAPI void SideAnim_ReleaseKeep()
{
    if (g_occSlot < 0) return;
    g_occKeepAlive = true;
    g_occAnimating = true;
    g_occReleasing = true;
    g_occStart = GetTickCount64();
}

// ===== 副岛并回迷你岛（2026-11-30）=====
static Rect* RectOfSlot(int slot)
{
    if (slot < 0 || slot >= 2 || S[slot].kind == SA_NONE) return NULL;
    int idx = 0;
    for (int k = 0; k < 2; k++)
    {
        if (S[k].kind == SA_NONE) continue;
        if (k == slot) return (idx < g_rectCnt) ? &g_rect[idx] : NULL;
        idx++;
    }
    return NULL;
}

SAAPI int SideAnim_MergeTo(int slot, int x, int y, int w, int h, int rx, int ry, int ms, COLORREF base)
{
    if (slot < 0 || slot >= 2 || S[slot].kind == SA_NONE) return 0;
    if (slot == g_occSlot)
    {
        g_occSlot = -1; g_occT = 0.0f;
        g_occAnimating = false; g_occReleasing = false; g_occLinear = false;
    }
    LONGLONG now = GetTickCount64();
    ComputeRects(now);
    Rect* r = RectOfSlot(slot);
    if (!r) return 0;
    g_mgFrom[0] = r->x; g_mgFrom[1] = r->y; g_mgFrom[2] = r->w;
    g_mgFrom[3] = r->h; g_mgFrom[4] = r->rx; g_mgFrom[5] = r->ry;
    g_mgSlot = slot;
    g_mgT0 = 0;
    g_mgGo = false;
    g_mgMs = (ms < 160) ? 160 : ms;
    g_mgX = x; g_mgY = y; g_mgW = w; g_mgH = h; g_mgRx = rx; g_mgRy = ry;
    g_mgCR = GetRValue(base); g_mgCG = GetGValue(base); g_mgCB = GetBValue(base);
    return 1;
}

SAAPI int SideAnim_MergeP()
{
    float p = MergeP();
    if (p < 0) return -1;
    return (int)(p * 1000.0f + 0.5f);
}

SAAPI void SideAnim_MergeGo()
{
    if (g_mgSlot < 0 || g_mgGo) return;
    g_mgGo = true;
    g_mgT0 = GetTickCount64();
}

SAAPI int SideAnim_MergeSlot() { return g_mgSlot; }

SAAPI int SideAnim_MergeAlpha(int slot) { return MergeAlpha(slot); }

SAAPI void SideAnim_MergeAbort()
{
    if (g_mgSlot < 0) return;
    if (S[g_mgSlot].kind != SA_NONE) memset(&S[g_mgSlot], 0, sizeof(S[g_mgSlot]));
    g_mgSlot = -1;
}

SAAPI void SideAnim_HideSlot(int slot)
{
    if (slot < 0 || slot >= 2 || S[slot].kind == SA_NONE) return;
    if (slot == g_mgSlot)
    {
        memset(&S[slot], 0, sizeof(S[slot]));
        g_mgSlot = -1;
        return;
    }
    if (S[slot].dieMs <= 0) S[slot].dieMs = GetTickCount64();
}
