// mobile · 教室上下课提醒 · 单文件 Win32（分层窗口全自绘）
// 编译: g++ -O2 -std=c++17 -mwindows -static -s -o mobile.exe mobile.cpp app_res.o \
//       -luser32 -lgdi32 -lmsimg32 -ladvapi32 -lshell32 -lwinmm -lole32 -luuid -lcomctl32

#define UNICODE
#define _UNICODE
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include "sideanim.h"     // V1.3 F1：副岛动画 DLL（跟 exe 同目录）
#include <mmsystem.h>
#include <string>
#include <vector>
#include <deque>
#include <map>
#include <cmath>
#include <cstdlib>   // malloc/free：形状覆盖率缓存
#include <algorithm>
#include <shellapi.h>
#include <commctrl.h>   // 滑块控件（音量）
#include <windowsx.h>   // GET_X_LPARAM / GET_Y_LPARAM
#include <shlobj.h>   // SHGetFolderPathW（取我目录/桌面等路径）
#include <winhttp.h>  // 取实时天气（后台线程、超时短、失败静默）
#include <mmdeviceapi.h>  // WASAPI：抓系统输出算音量（MCI 拿不到 PCM，只能回环）
#include <audioclient.h>
#include <gdiplus.h>  // 解码 Home.jpg / Home.png 当专辑封面（GDI+ 比 OleLoadPicturePath 稳）
#include <wincrypt.h>   // DPAPI：API Key 加密存储
#include <zlib.h>       // 2026-11-29：课表 Excel 导入（xlsx = zip，解压用 raw inflate）
#pragma comment(lib, "gdiplus.lib")

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "comctl32.lib")

const int ISLAND_WIDTH_PERCENT = 50;
const int ISLAND_HEIGHT = 80;
const int ISLAND_MIN_WIDTH = 120;  // 弹出起始小岛宽度
const int ISLAND_MIN_HEIGHT = 28;  // 弹出起始小岛高度
const int ISLAND_FINAL_Y = 20;     // 定格时的 y 坐标
// 动画速度（2026-11-05）：动画是"每帧走一步"，所以改速度 = 改总步数。
// 1.0x=原步数；2.0x=步数减半（更快）；0.5x=步数加倍（更慢）。
float g_animSpeed = 1.0f;
static inline int AnimSteps(int base)
{
    int cnt = (int)(base / g_animSpeed + 0.5f);
    if (cnt < 8) cnt = 8;
    if (cnt > 400) cnt = 400;
    return cnt;
}
const int ANIMATION_STEPS = 62;          // 弹出动画步数（62 帧；节拍 FRAME_INTERVAL_MS=16ms，
                                         //  实测含消息循环开销约 19.5ms/帧 → 实际约 1.2s）
const int SLIDEOUT_STEPS  = 31;          // 收回动画步数（31 × 16ms ≈ 500ms）
const int FRAME_INTERVAL_MS = 16;        // 动画帧间隔 16ms ≈ 60fps
// 低配模式：弱机器跑 60fps 掉帧时，注册表 LowPerf=1 降到 30fps。
// 实测这台机器 DrawIsland 约 3ms/帧（60fps 预算 16.7ms），完全够；只有弱机才需要它。
static int gFrameMs = 16;
const int DISPLAY_DURATION_MS = 5000;
// ---- 常驻小岛 ----
const int MINI_WIDTH    = 320;   // 常驻小岛宽度
const int MINI_HEIGHT   = 56;    // 常驻小岛高度

// ===== 迷你岛（1.1.13 加）：贴在屏幕顶边的"刘海"，只显示实时时间 =====
// 顶边与屏幕边齐平（上两角不圆角），下两角圆角 —— 就像手机刘海那样挂在屏幕边上。
// 我要求：小岛只管倒计时，实时时间归迷你岛；迷你岛静止一段时间后降到半透明。
const int NOTCH_WIDTH   = 150;   // 迷你岛宽度
const int NOTCH_HEIGHT  = 48;    // 迷你岛高度

// ===== 超级岛（2026-12-05 用户）：贴顶薄条，宽度固定、高 28、胶囊 =====
const int SUPER_WIDTH   = 560;
const int SUPER_HEIGHT  = 28;
const int SUPER_Y       = 0;

// 迷你岛改成"悬浮"样式（2026-10-13 我要求）：不再贴着屏幕顶边，而是像大岛/小岛那样浮在下面，
// 只留 2 个像素的缝 —— 大改动是"四角都圆角"（原来上两角是直角）。
// 好处是和大岛/小岛之间切换时形状不用变，视觉上顺得多；缝只有 2px，不仔细看还是"贴顶"的感觉。
const int NOTCH_Y       = 2;     // 迷你岛距屏幕顶边的缝隙（我要 1~2px）
const int NOTCH_DIM_MS  = 6000;  // 静止多久才降半透明（原来 10 秒，我嫌一直不变透明，缩到 6 秒）
const int NOTCH_DIM_A   = 115;   // 半透明程度（255=不透明；115 ≈ 45%）
const int MINI_STEPS    = 46;    // 小岛弹出 / 小→大变身 的步数（46 帧，实测约 0.9s）
                                 // 注意：大→小变身不用它，用的是 ANIMATION_STEPS（与展开大岛同速率）
const int HINT_GAP      = 30;    // 小岛下方"长按关闭常驻岛"那行字要占的高度

// ===== 音乐播放器样式（放学《回家》在放的时候，大岛变成播放器）=====
// 我要求：只要一个最主要的"播放/暂停"键，不要歌词、不要进度条；
// 版式 = 左边专辑封面(Home.jpg) + 中间歌名 + 右边播放/暂停键；
// 整体是一个"比普通大岛大一圈的长方形"（长宽都加，主要加长）。
const int PLAYER_W     = 640;    // 播放器岛宽（普通大岛是自适应 424 左右）
const int PLAYER_H     = 124;    // 播放器岛高（普通大岛是 80）
const int PLAYER_BTN_D = 60;     // 播放/暂停键直径
const int PLAYER_PAD_R = 26;     // 按钮距离岛右边
const int PLAYER_PAD_L = 22;     // 封面距离岛左边
const int COVER_S      = 88;     // 专辑封面边长（正方形，居中裁切）
// 2026-11-13 用户报"封面四个角都被挖掉一块"：16 的圆角配 88 的边长 = 18%，
// 视觉上不是"圆角"而是"缺角"。降到 8（9%）就只是轻微磨圆。
const int COVER_RAD    = 8;      // 封面圆角半径
const int PLAYER_LONG  = 180000; // 播放器兜底时长（3 分钟）。正常靠 MM_MCINOTIFY 放完就收，这只是防通知丢失的保险
const int PLAYER_PAUSE_CLOSE_MS = 5000; // 按下暂停后超过 5 秒还没继续播 → 自动收掉播放器

// ===== 麦克风 / 摄像头占用提示（2026-10-13 我要求）=====
// 侦测到麦克风或摄像头被占用 → 弹大岛提示："[图标] 麦克风被使用中"。
// 图标是自绘的（左上角那个位置），岛宽跟着文字自适应，外面再给图标留出位置。
const int PRIV_ICON_W = 34;      // 图标边长（按大岛高度缩放）
const int PRIV_PAD_L  = 20;      // 图标距岛左边
const int PRIV_GAP    = 14;      // 图标与文字之间的间距
const int LONGPRESS_MS  = 800;   // 长按多久算长按
const int SWIPE_HOLD_MS = 3000;  // 顶部下滑后停留多久展开常驻岛
const int SWIPE_DY      = 60;    // 下滑多少像素才算"下滑"

enum AlarmType {
    ALARM_TYPE_CLASS_START = 0,
    ALARM_TYPE_CLASS_END = 1,
    ALARM_TYPE_SINGLE = 2
};

struct AlarmTime {
    int hour, minute, second;
    AlarmType type;
    bool enabled;
    int period;      // 属于第几个时段(0..pc-1)：排序后靠它跟菜单勾选对齐，别再用 i*2 猜
};

// 画布尺寸：按动画过冲范围自动推导
int bigW = 0;
int cw = 0, ch = 0, cnv = 0;


HWND hMain     = NULL;
// ---- 提醒音 ----
wchar_t nn[MAX_PATH] = {0};   // alin.mp3 的绝对路径（空=没找到）
bool    fuck  = true;             // 是否播放（托盘「提醒音」里可关）
bool q = false;

bool z = false;
int B = 0, scrH = 0;

// ===== 一个岛的全部状态（2026-10-24 结构体化，为了"并排显示两个岛"）=====
// 以前这些是一堆散落的全局变量，一个岛就能把它们全占满；
// 现在每个岛一份：主岛 gA 一份（消息岛/多岛并行已于 2026-11-13 删除）。
struct IslandState
{
    // 位置尺寸
    int islandX, islandY, islandW, islandH;
    // 状态机：0空闲 / 1-4大岛 / 5大↔小变身 / 6-8小岛 / 9小→大 / 10节日 / 11-13迷你岛
    int islandMode, P, animStep;
    float I;
    // 时间：R=下一帧，hideAtMs=定格结束
    LONGLONG R, hideAtMs;
    // 文字交叉渐变（0=大岛字，1=小岛字）
    float vv, vv0, vt;
    int ta, ww;
    // 形状因子（1=吸顶刘海形）
    float sf, sf0, sf1;
    // 变身目标 / 起始（从当前实际尺寸接着长，接缝处不跳变）
    int gw, gh, gy, gJ;
    int ae, an, ao;
    int bigH;
    // 标志
    bool bb, pp, hh, nt;
    int oo;
    // 播放器样式
    bool ply, plyMix;
    float plyA;
    // 消息文字（大岛中间那行字）。搬进结构体，两个岛才不会串
    wchar_t gg[128];
    // 天空背景（日出日落 + 天气）。也要按岛分开，否则消息岛拿不到
    bool     skyAlarm;
    bool     skyClear;
    bool     skyReplay;
    int      skyBr;
    LONGLONG skyT0;
    // 迷你岛的"静止变淡"状态。搬进来之后，AI 岛下面挂着的那个原岛才能自己走，
    // 不然它永远停在快照那一刻的不透明度上。
    LONGLONG na;
    int      nv;
};

// ===== 多岛并行（2026-11-21，F1）=====
// 一个窗口画多个岛：主岛用现有全局状态；副岛各持一份 IslandState + 动画状态。
// 副岛优先出现在右边，右边占了才左边；最多 2 个；高度与主岛一致。
// 内容类型：0=空 1=实时时间 2=播放器 3=消息
enum { SIDE_NONE=0, SIDE_TIME=1, SIDE_PLAYER=2, SIDE_MSG=3 };
struct SideIsland
{
    int  kind;              // SIDE_*；0 = 没在用
    int  slot;              // 0=右 1=左
    IslandState st;         // 副岛自己的绘制状态（画的时候 StateToGlobals 载入）
    float anim;             // 0→1：从主岛身体里"钻出来"的进度
    LONGLONG bornMs;        // 出生时刻
    LONGLONG dieMs;         // >0 表示正在收起（动画倒放）
    wchar_t msg[128];       // SIDE_MSG 的消息文字
};
static SideIsland g_side[2];
static const int SIDE_GAP = 6;          // 主副岛间距（影子桥要够近）
static const int SIDE_MARGIN = 3;       // 画布留白（原 16，用户要砍 85% → 约 2.4，取 3 保证圆角不被裁）

IslandState gA;   // 主岛：迷你岛 / 小岛 / 大岛 / 播放器 / AI 岛，都是它
IslandState gSavedMain;    // 副岛顶主岛时，保存被吞掉前的主岛状态
bool        gMainSaved = false;


// =====================================================================
// 变量字典 —— 读代码先看这段，比猜名字快
// =====================================================================
//
// 【几何】单位都是像素
//   islandX / islandY   岛左上角的【屏幕】坐标。X 由屏幕宽居中算出来，Y 是离屏幕顶多远。
//   islandW / islandH   岛当前的宽高，动画过程中会变，别当常量用。
//   bigW                大岛的"目标宽度"（按文字量出来，424~560 之间）
//   cw / ch / cnv       画布宽 / 画布高 / 画布在屏幕上的左偏移
//   hMain               主窗口句柄；scrH = 屏幕高
//
// 【状态机】islandMode 的取值（13 个都在用，别删也别乱加）
//   0   空闲，什么都不显示
//   1   大岛进场（弹出动画）
//   2   大岛变形
//   3   大岛稳定 —— 最常住的状态，看到 3 就当"正常显示着"
//   4   大岛收回
//   5   大岛 → 迷你岛 变身
//   6   迷你岛进场
//   7   迷你岛稳定
//   8   迷你岛收回
//   9   迷你岛 → 大岛 变身
//   10  节日彩蛋
//   11  迷你岛（刘海形）进场
//   12  迷你岛（刘海形）稳定
//   13  迷你岛（刘海形）收回
//
// 【时间】都在 NowMs() 的毫秒时间轴上
//   hideAtMs   这次显示的截止时刻，到点开始收回
//   animStep   动画进行到第几帧（0 起），总帧数用 AnimSteps() 算
//   R          下一帧的调度时刻
//
// 【颜色】
//   z          true = 深色主题（亮字）/ false = 浅色主题（暗字）
//   notchA     迷你岛整体透明度（5~100）
//
// =====================================================================

// islandMode 的取值 —— 用常量代替数字，读代码不用再翻字典
enum IslandMode
{
    MODE_IDLE        = 0,    // 空闲，什么都不显示
    MODE_BIG_IN      = 1,    // 大岛进场（弹出动画）
    MODE_BIG_MORPH   = 2,    // 大岛变形
    MODE_BIG_HOLD    = 3,    // 大岛稳定 —— 最常住的状态
    MODE_BIG_OUT     = 4,    // 大岛收回
    MODE_TO_MINI     = 5,    // 大岛 → 迷你岛 变身
    MODE_MINI_IN     = 6,    // 迷你岛进场
    MODE_MINI_HOLD   = 7,    // 迷你岛稳定
    MODE_MINI_OUT    = 8,    // 迷你岛收回
    MODE_TO_BIG      = 9,    // 迷你岛 → 大岛 变身
    MODE_HOLIDAY     = 10,   // 节日彩蛋
    MODE_NOTCH_IN    = 11,   // 迷你岛（刘海形）进场
    MODE_NOTCH_HOLD  = 12,   // 迷你岛（刘海形）稳定
    MODE_NOTCH_OUT   = 13,   // 迷你岛（刘海形）收回
};

int islandX = 0, islandY = 0;
// 2026-11-29：G4 停靠中（副岛占主位）—— 课间兜底靠它别把倒计时又弹回来
static bool g_docked = false;
int islandW = 0, islandH = 0;
float I = 0.0f;
int islandMode = MODE_IDLE;
bool L = false;
AlarmType M = ALARM_TYPE_SINGLE;
int N = -1;

// ===== 注册表根路径 =====
//   V1.2 / V1.3 → Software\IslandAlarm       （V1.3 是主线续作，直接接过 V1.2 的键）
//   v1.2 Turbo  → Software\IslandAlarmTurbo  （Turbo 是独立支线，永不合并）
// V1.3 首次运行会把 Turbo 的配置整体盖过来一次（见 MigrateFromTurbo），之后各写各的。
// 所有读写一律走这个宏，别再硬编码字符串。
#define REGKEY L"Software\\IslandAlarm"

// ===== 自定义文字颜色（4d）=====
// ⚠️ 坑（2026-11-04 卡了两小时）：这块千万不能定义成普通全局数组。
//    一开始把它插在 islandX/islandY/islandW/islandH/I/islandMode/L/M/N/animStep/P/Q 这组单字母全局变量中间，
//    结果每次画岛颜色都被改掉（两个元素变成 4737279 = 调色板里的红色），
//    表现就是"我没设过颜色，字却是红的"。
//    原因：GlobalsToState / StateToGlobals 那套 RAII 是按这块区域整体搬来搬去的。
//    → 改成**堆分配**，彻底离开那片内存。
struct ColCfg
{
    COLORREF c[4];
    bool     set[4];
    bool     on;        // 总开关：默认关 → 一律用主题金色
    ColCfg() { for (int i = 0; i < 4; i++) { c[i] = 0; set[i] = false; } on = false; }
};
static ColCfg& Col()
{
    static ColCfg* p = new ColCfg();   // 只分配一次，永不释放（进程退出时系统回收）
    return *p;
}
static const COLORREF kPal[16] = {
    RGB(255,255,255), RGB(224,224,224), RGB(168,168,168), RGB( 96, 96, 96),
    RGB(  0,  0,  0), RGB(255, 72, 72), RGB(255,150,  0), RGB(255,225, 60),
    RGB(128,220, 96), RGB(  0,200,128), RGB(  0,200,200), RGB( 64,144,255),
    RGB(128, 96,255), RGB(200, 96,255), RGB(255, 96,176), RGB(160,110, 60)
};
int animStep = 0;
int P = 0;
bool Q = false;
LONGLONG R = 0;   // 下一帧时间（QPC 毫秒）
LONGLONG hideAtMs = 0;     // 定格结束时间
DWORD osBuild = 0;

// GDI 缓存
// 别每帧重新 Create，不然跑一会儿句柄就爆了（血泪）
static HDC      U = NULL;
static HBITMAP  V = NULL;
static BYTE*    X = NULL;
static HDC      Y = NULL;
static HBITMAP  Z = NULL;
static BYTE*    aa = NULL;
static int      cc = 0;               // 画布缓存宽度
static int      cch = 0;              // 画布缓存高度（2026-10-24 加回：之前只判宽度，画布加高后 DIB 不重建，UpdateLayeredWindow 读越界直接崩）
static std::map<int, HFONT> ee[2];

// 三套作息表，运行时切换（注册表 TimeTable：0=初四夏季 11 节 / 1=冬季 9 节 / 2=初四冬季 9 节）
const wchar_t* ffA[] = {          // 初四夏季（含早读 / 午自习）
    L"早读", L"第1时间段", L"第2时间段", L"第3时间段", L"第4时间段",
    L"午自习", L"第5时间段", L"第6时间段", L"第7时间段", L"第8时间段", L"第9时间段"
};
const wchar_t* ffB[] = {          // 冬季
    L"第1时间段", L"第2时间段", L"第3时间段", L"第4时间段", L"第5时间段",
    L"第6时间段", L"第7时间段", L"第8时间段", L"第9时间段"
};
// 初四冬季（早读已删，2026-11-29）
const wchar_t* ffC[] = {
    L"第一时间段", L"第二时间段", L"第三时间段", L"第四时间段",
    L"午自习", L"第五时间段", L"第六时间段", L"第七时间段", L"第八时间段", L"第九时间段"
};
const wchar_t** ff = ffA;     // 当前用的名字表
int  pc = 11;                 // 当前时段数（原 PERIOD_COUNT）
int  tbl = 0;                 // 当前作息表：0=初四夏季 / 1=冬季 / 2=初四冬季
void LoadTimeTable();
void SaveTimeTable();
void LoadSchedules();
void SaveSchedules();
void SaveCourses();

wchar_t gg[128] = {0};
// P2：大岛"原地换字"用 —— 换之前的旧大字、以及这次交叉渐变的起点
static wchar_t  g_prevBig[128] = {0};
static LONGLONG g_swapT0 = 0;
bool hh = false;
POINT ii = {0,0};
std::vector<AlarmTime> jj;

// ===== 自定义提醒（4b，2026-11-04）=====
// 跟 jj 完全分开：jj 是"上课+下课"成对的作息表，这里是我自己加的单点提醒。
// 两种：每天（daily=true）/ 一次性（触发后 used=true 不再响）
struct OneShot
{
    int  hour, minute;
    wchar_t text[32];
    bool daily;      // true = 每天；false = 只响一次
    bool used;       // 一次性提醒用掉了
};
std::vector<OneShot> g_shots;
wchar_t g_customText[32] = L"时间到！";   // SINGLE 类型弹岛时显示的文字

// ===== 一次性倒计时（4e）=====
// 跟课间倒计时共用小岛，但不受"必须在课间"限制 —— 自己记结束时刻 rr，到点自己收。
bool     g_cdManual = false;
static bool gCdStartPending = false;        // 正在跑手动倒计时

// 2026-11-13 课表三段流程：下课 →「下课了」→ 课表 → 倒计时
// 存"该弹课表的时刻"（NowMs 口径），0 = 没有待弹。
// 放主循环里检查，不能放 MiniHoldTick —— 下课那会儿还是大岛，MiniHoldTick 不跑。
LONGLONG g_schedPopupAt = 0;
wchar_t  g_cdLabel[24] = L"倒计时";  // 小岛上那行字的前缀

// ===== 电表式翻页状态（2026-11-23 用户：只在数字变化瞬间滚一下，滚完静止，禁止持续慢滚）=====
// 逐位（11-24 用户终审）：每一位数字一个独立的轮，哪位的字符变了哪位滚，
// 没变的位钉死不动（33→32 只滚个位秒；30→29 十位个位齐滚；04:00→03:59 借位分个位/秒两位齐滚）。
// 冒号/空格等非数字位不滚，照常画。Big = 大岛/迷你岛/课间大岛共用的 HH:MM；Cd = 小岛倒计时 MM:SS（每秒翻）。
static wchar_t  g_fBCur[8] = {0};    // 每个字符位的当前值（0=该位空）
static wchar_t  g_fBOld[8] = {0};    // 该位滚走的旧值
static LONGLONG g_fBT0[8]  = {0};    // 该位翻页起点，0=没在翻
static int      g_fBN     = 0;       // 上帧位数（位数变了=换岛/换格式 → 状态重置）
static int      g_flipAnyBig = 0;    // 本帧大岛系有位在翻（主循环 60fps 用）
static wchar_t  g_fCCur[8] = {0};
static wchar_t  g_fCOld[8] = {0};
static LONGLONG g_fCT0[8]  = {0};
static int      g_fCN     = 0;
static int      g_flipAnyCd  = 0;
int g_lastShotMin = -1;                   // 同一分钟只弹一次

HANDLE ll = NULL;
HANDLE kk = NULL;
HANDLE mm = NULL;

// ---- 常驻小岛 / 交互 / 双音量（短名照旧，含义看注释）----
bool      bb = false;              // 常驻小岛"应该显示"（目标状态，有课间倒计时或手动展开时为真）
int       oo = 0;                  // 小岛/变身动画已走步数
bool      pp = false;              // 小岛当前显示的是倒计时(true)还是时间(false)
LONGLONG  rr = 0;                  // 倒计时目标时刻（毫秒）
LONGLONG  ja = 0;                  // 课间刚结束的时刻：给"上课"闹钟留的衔接窗口（0=不在窗口内）
bool      holidayPending = false;              // 特殊日期：这一轮"下课"显示完之后要接一句「国庆节快乐」
int       holidayStep = 0;                  // 上面那段的阶段步数
int       ta = 255;                // 文字总透明度倍率（255=正常）—— 只给"两段式"淡出淡入用
bool      nt = false;              // 当前是不是"迷你岛"（贴顶边的刘海）→ 决定用哪种形状画
bool      sp = false;
float     spMix = 0.0f, spMix0 = 0.0f, spMixT = 0.0f;   // 0=迷你岛配色 1=超级岛渐变（过渡用）
bool      secJump = false;           // 秒针：false=滚动 true=跳秒（560×28 薄条，HH:MM:SS），和迷你岛互切
bool      ns = true;               // 迷你岛是否启用（托盘二级菜单可开关，存注册表）
bool      holidayEnabled = true;              // 是否开启"特殊节日提醒"（节日皮肤 + 放学问候），存注册表 HolidaySkin
int       nv = 255;                // 迷你岛当前的全局不透明度（降到半透明时 ≈115）
LONGLONG  na = 0;                  // 迷你岛"变活跃"的时刻，用来算多久后降半透明
// 变身（islandMode= MODE_TO_MINI 缩小 / islandMode= MODE_TO_BIG 放大）的**目标**：这样六种方向（大↔小、大↔迷你、小↔迷你）共用同一套代码
int       gw = MINI_WIDTH, gh = MINI_HEIGHT, gy = ISLAND_FINAL_Y, gJ = 7;
// 大岛当前"应有的高度"：普通闹钟是 80，播放器是 124。
// 弹出/收回/变身/画布尺寸都按它算，这样播放器才能长成一个更高的长方形。
int       bigH = ISLAND_HEIGHT;
float     vv = 0.0f;               // 文字交叉渐变：0=显示大岛文字，1=显示小岛文字
int       ww = 0;                  // 提示文字("长按关闭常驻岛")的透明度 0~255
bool      xx = false;              // 当前有按下（鼠标/触控）
// 2026-11-13 触控专项：触控不会置位 VK_LBUTTON，PollGesture 之前只认鼠标 → 手指永远"没按下"。
// 这里单独记一份触控的按下状态和坐标，PollGesture 一起用。
bool      g_touchDown = false;
POINT     g_touchPt   = { 0, 0 };
// 2026-11-14：按下那一刻的位置。抬起时挪出去超过 12px 就当拖动，不算点击。
POINT     g_tapDownPt = { 0, 0 };
LONGLONG  yy = 0;                  // 本次按下的起始时刻
bool      swipeDownDetected = false;              // 检测到"从顶部往下滑"的手势
LONGLONG  swipeStartMs = 0;                  // 手势起始时刻
int       swipeStartY = 0;                  // 手势起始 y
bool      hintVisible = false;              // 提示文字是否该显示
int       bellUpVolume = 30;                 // 上课铃音量 0~100
int       bellDnVolume = 30;               // 下课铃音量 0~100（小写 fuck=要不要响，本变量=响多大声）
int       ai = -1;                  // 上次重绘用的"秒"（避免无谓重画）
int       ae = 0, an = 0, ao = 0;   // 变身的**起始**尺寸/位置（从当前实际尺寸接着长，接缝处不跳变）
float     vv0 = 0.0f, vt = 1.0f;    // 变身的起始/目标文字权重（大岛字=0，小岛字=1）
// ---- 音乐播放器 / 放学《回家》----
// 这几个状态必须声明在 DrawIsland 之前（岛要按 bgmPause 画三角还是双竖条）
bool      ply = false;              // 大岛是不是"播放器样式"（在放/暂停中；收回动画走完才清）
bool      gSelfTest = false;        // 「立即测试」跑着的时候为 true（屏蔽真实闹钟）
// 每节课的上课铃/下课铃开关（N3）。默认全开，保持老版本行为。
bool      bellUp[11] = { true,true,true,true,true,true,true,true,true,true,true };
bool      bellDn[11] = { true,true,true,true,true,true,true,true,true,true,true };
// 每节课两个铃各自的音量（0~100），默认 30 跟全局默认一致
int       bellUpVol[11] = { 30,30,30,30,30,30,30,30,30,30,30 };
int       bellDnVol[11] = { 30,30,30,30,30,30,30,30,30,30,30 };
float     plyA = 255.0f;            // 播放器内容的不透明度（"下课了 → 播放器"过渡时 0→255）
bool      plyMix = false;           // 正在做"下课了 → 播放器"的过渡：ta/plyA 交给 islandMode= MODE_TO_BIG 的进度驱动
LONGLONG  plyPauseAt = 0;           // 按下暂停的时刻（用来判"暂停 5 秒还没播就收掉"）
// 麦克风/摄像头提示
// ===== 天空背景用的全局（绘制部分在 DrawIsland 前面，这里只放状态）=====
LONGLONG  skyT0 = 0;                // 本次"日出 → 现在"动画的起点（NowMs）
// 小岛 → 大岛、且我选了"重播"时：先花这段把当前天色/天气**倒着收回去**，
// 再演日出 → 现在。我要求"能看出来是收回去的，别像直接切"，所以给到 1.1 秒。
const int SKY_CLEAR_MS = 1150;
bool     skyClear = false;            // 这次动画前面有没有"收回段"
// 只有"上课了 / 下课了 / 课间倒计时"这三处才跑天空，其它消息一律不跑：
// 由 TriggerAlarm 按闹钟类型置位，ShowMessageIsland 一律清零。
bool      skyAlarm = false;
int       skyBr = 38;               // 天空亮度 0~100（下面 LoadSkyCfg 会把旧默认 38 迁到 100）
// ---- 临时：帧率统计（诊断用，查完删）----
static int      g_fpsCnt = 0;
static LONGLONG g_fpsT0  = 0;
static double   g_fpsVal = 0.0;
LONGLONG  g_rollUntil = 0;          // 时间滚动的结束时刻（期间开 16ms 定时器强制重绘）
// 消息岛顶部那行小字（空=用默认的"上课了/下课了"）
wchar_t   infoCustom[64] = {0};
bool      schedMode = false;        // 课表展开中 → 文字靠左排

// ===== 课表：九年级 13 班（2026-11-12 真实数据）=====
// kSchedule[星期-1][period]：**行是星期、列是节次**
// 列序（0 基）：0 早读 / 1-4 上午四节 / 5 午自习 / 6-8 下午三节 / 9-10 课后服务
// 周六日没课，整行为空。原表说明：英语/外语按原样保留，未统一；"外语/心理"是原表写法。
static const wchar_t* kSchedule[7][12] = {
    { L"数学", L"英语", L"物理", L"语文", L"道德与法治", L"道法", L"数学", L"体育与健康", L"班会", L"数学", L"英语", L""                                     },   // 周一
    { L"英语", L"化学", L"外语", L"语文", L"校本课程", L"数学", L"外语/心理", L"物理", L"道德与法治", L"语文", L"英语", L""                                   },   // 周二
    { L"语文", L"外语", L"数学", L"化学", L"数学", L"英语", L"物理", L"语文", L"语文", L"化学", L"物理", L""                                           },   // 周三
    { L"英语", L"外语", L"语文", L"校本课程", L"物理", L"语文", L"体育", L"音乐", L"化学", L"数学", L"英语", L""                                         },   // 周四
    { L"语文", L"语文", L"劳动", L"数学", L"体育", L"物理", L"数学", L"道德与法治", L"美术", L"物理", L"语文", L""                                        },   // 周五
    { L"", L"", L"", L"", L"", L"", L"", L"", L"", L"", L"", L""                                                               },   // 周六
    { L"", L"", L"", L"", L"", L"", L"", L"", L"", L"", L"", L""                                                               },   // 周日
};

// ===== V1.3 数据模型（2026-11-21）：作息表 + 课表，可编辑、按作息表绑定 =====
// 设计见 <工作区>\数据模型设计-待确认.md（用户已拍板 5 条）。
// 课表是独立实体：删作息表 → 课表变"无宿主"(host=-1)，数据保留，不能启用。
const int MAX_SCHEDULES = 16;     // 作息表套数上限
const int MAX_COURSES   = 32;     // 课表张数上限
const int MAX_SLOTS     = 22;     // 每套作息最多 22 节（用户 2026-11-21 定）
const int MAX_NAME_CHARS = 32;    // 名字 UTF-16 字符数（含结尾 0）

struct SlotDef { int start, end; wchar_t name[MAX_NAME_CHARS]; };
struct ScheduleDef { int id, used, count; wchar_t name[MAX_NAME_CHARS]; SlotDef slot[MAX_SLOTS]; };
struct CourseDef { int id, used, host, count; wchar_t name[MAX_NAME_CHARS];
                   wchar_t cell[5][MAX_SLOTS][MAX_NAME_CHARS]; };  // [周1-5][节]

static ScheduleDef g_sched[MAX_SCHEDULES];
static CourseDef   g_course[MAX_COURSES];
static int g_curSched = 0, g_curCourse = 0;
static int g_schedCount = 0, g_courseCount = 0;
static int g_courseExpire = 20270701;   // YYYYMMDD，过期后 GUI 显示"无课表"

// 当前作息表第 i 节的显示名（运行时可改；无数据时回退老 ff[]）
static const wchar_t* SlotName(int i)
{
    if (g_schedCount > 0 && g_curSched >= 0 && g_curSched < g_schedCount &&
        i >= 0 && i < g_sched[g_curSched].count && g_sched[g_curSched].slot[i].name[0])
        return g_sched[g_curSched].slot[i].name;
    if (i >= 0 && ff && i < (int)(sizeof(ffA)/sizeof(ffA[0]))) return ff[i];
    return L"";
}

// 当前作息表的节数（运行时可增删；无数据时回退 pc）
static int SlotCount()
{
    if (g_schedCount > 0 && g_curSched >= 0 && g_curSched < g_schedCount)
        return g_sched[g_curSched].count;
    return pc;
}

static const int V13_SCHED_VER = 1, V13_COURSE_VER = 1;

// 中文数字的节次名：第一时间段、第二时间段……第廿二时间段
static void MakeSlotName(int i, wchar_t* out, int n)
{
    static const wchar_t* cn[] = { L"零",L"一",L"二",L"三",L"四",L"五",L"六",L"七",L"八",L"九",
                                   L"十",L"十一",L"十二",L"十三",L"十四",L"十五",L"十六",L"十七",L"十八",L"十九",L"二十",L"廿一",L"廿二" };
    const wchar_t* num = (i >= 0 && i < 22) ? cn[i + 1] : L"?";   // cn 只有 23 项：i=22 时 cn[23] 越界
    swprintf_s(out, n, L"第%s时间段", num);
}

// 查某个星期、某个时段的科目。
// ⚠️ period 是 **0 基**（AlarmItem.period 从 0 开始，11 节 = 0..10），别当成"第几节"。
// 越界、无宿主、过期或空串都返回 NULL。
static bool CourseExpired()
{
    if (g_courseExpire <= 0) return false;
    SYSTEMTIME st; GetLocalTime(&st);
    int today = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    return today > g_courseExpire;
}

static const wchar_t* SchedSubject(int weekDay, int period)
{
    if (weekDay < 1 || weekDay > 7) return NULL;
    if (period  < 0 || period >= MAX_SLOTS) return NULL;
    if (CourseExpired()) return NULL;                    // 过期 → 无课表
    if (g_curCourse < 0 || g_curCourse >= MAX_COURSES) return NULL;
    CourseDef& c = g_course[g_curCourse];
    if (!c.used || c.host < 0) return NULL;              // 无宿主 → 不启用
    if (period >= c.count) return NULL;
    const wchar_t* t = c.cell[weekDay - 1][period];
    return (t && t[0]) ? t : NULL;
}

// ---- 注册表序列化（REG_BINARY，定长结构，读时校验版本/长度）----
static void W16(BYTE* p, const wchar_t* s, int chars)
{
    for (int i = 0; i < chars; i++) { ((wchar_t*)p)[i] = (s && i < (int)wcslen(s)) ? s[i] : 0; }
}
static const wchar_t* R16(const BYTE* p, int chars)
{
    static wchar_t tmp[64];
    tmp[0] = 0;
    int n = 0;
    for (int i = 0; i < chars && n < 63; i++)
    {
        wchar_t ch = ((const wchar_t*)p)[i];
        if (!ch) break;
        tmp[n++] = ch;
    }
    tmp[n] = 0;
    return tmp;
}

static int SchedBinarySize()  { return 8 + MAX_SCHEDULES * (4 + MAX_NAME_CHARS * 2 + 4 + MAX_SLOTS * (4 + MAX_NAME_CHARS * 2)); }
static int CourseBinarySize() { return 8 + MAX_COURSES * (4 * 4 + MAX_NAME_CHARS * 2 + 5 * MAX_SLOTS * MAX_NAME_CHARS * 2); }

void SaveSchedules()
{
    std::vector<BYTE> buf(SchedBinarySize(), 0);
    BYTE* p = buf.data();
    *(int*)p = V13_SCHED_VER; p += 4;
    *(int*)p = g_schedCount;  p += 4;
    for (int i = 0; i < g_schedCount; i++)
    {
        ScheduleDef& s = g_sched[i];
        *(int*)p = s.id; p += 4;
        W16(p, s.name, MAX_NAME_CHARS); p += MAX_NAME_CHARS * 2;
        *(int*)p = s.count; p += 4;
        for (int k = 0; k < MAX_SLOTS; k++)
        {
            *(short*)p = (short)s.slot[k].start; p += 2;
            *(short*)p = (short)s.slot[k].end;   p += 2;
            W16(p, s.slot[k].name, MAX_NAME_CHARS); p += MAX_NAME_CHARS * 2;
        }
    }
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
    {
        RegSetValueExW(k, L"Schedules", 0, REG_BINARY, buf.data(), (DWORD)((p - buf.data()) > 0 ? (p - buf.data()) : buf.size()));
        RegCloseKey(k);
    }
}

void SaveCourses()
{
    std::vector<BYTE> buf(CourseBinarySize(), 0);
    BYTE* p = buf.data();
    *(int*)p = V13_COURSE_VER; p += 4;
    *(int*)p = g_courseCount;  p += 4;
    for (int i = 0; i < g_courseCount; i++)
    {
        CourseDef& c = g_course[i];
        *(int*)p = c.id; p += 4;
        *(int*)p = c.host; p += 4;
        *(int*)p = c.count; p += 4;
        *(int*)p = 5; p += 4;
        W16(p, c.name, MAX_NAME_CHARS); p += MAX_NAME_CHARS * 2;
        for (int d = 0; d < 5; d++)
            for (int k = 0; k < MAX_SLOTS; k++)
            {
                W16(p, c.cell[d][k], MAX_NAME_CHARS);
                p += MAX_NAME_CHARS * 2;
            }
    }
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
    {
        RegSetValueExW(k, L"CourseTables", 0, REG_BINARY, buf.data(), (DWORD)((p - buf.data()) > 0 ? (p - buf.data()) : buf.size()));
        RegCloseKey(k);
    }
}

// 内置出厂设置：初四冬季 11 节 + 现在写死的 kSchedule
static void MakeBuiltIn(ScheduleDef& s, CourseDef& c)
{
    memset(&s, 0, sizeof(s)); memset(&c, 0, sizeof(c));
    s.id = 0; s.used = 1; s.count = 10;
    wcscpy_s(s.name, L"初四冬季作息（内置）");
    // 2026-11-29 用户：早读那一节删掉（不再提醒）
    static const int h [] = { 8, 9,10,11,12,13,14,15,16,17};
    static const int m [] = { 0, 0,15,10,30,30,30,25,15, 5};
    static const int he[] = { 8, 9,11,11,12,14,15,16,16,17};
    static const int me[] = {45,45, 0,55,50,15,15,10,55,45};   // 午自习 12:30-12:50（2026-11-25 修）
    static const wchar_t* nm[] = { L"第一时间段", L"第二时间段", L"第三时间段", L"第四时间段",
                                   L"午自习", L"第五时间段", L"第六时间段", L"第七时间段", L"第八时间段", L"第九时间段" };
    for (int i = 0; i < 10; i++)
    {
        s.slot[i].start = h[i] * 60 + m[i];
        s.slot[i].end   = he[i] * 60 + me[i];
        wcscpy_s(s.slot[i].name, nm[i]);
    }
    c.id = 0; c.used = 1; c.host = 0; c.count = 10;
    wcscpy_s(c.name, L"内置课表");
    // 2026-11-29 修"内置课表整体错位一节"：kSchedule 第 0 列还是早读，而新作息第 0 节已是
    // 第一时间段 → 必须从 kSchedule 的第 1 列开始抄（并防越界）。
    for (int d = 0; d < 5; d++)
        for (int k = 0; k < 10; k++)
            if (k + 1 < 12 && kSchedule[d][k + 1] && kSchedule[d][k + 1][0])
                wcscpy_s(c.cell[d][k], kSchedule[d][k + 1]);
}

// ===== 2026-11-30：把 V1.2 的两套老作息补回来（初四夏季 / 冬季 9 节），只补一次 =====
static const int kSummerT[10][4] = {
    {8,0,8,45},{9,0,9,45},{10,15,11,0},{11,10,11,55},{12,30,13,15},
    {14,0,14,45},{15,0,15,45},{15,55,16,40},{16,45,17,25},{17,35,18,15}
};
static const wchar_t* kSummerN[10] = {
    L"第一时间段", L"第二时间段", L"第三时间段", L"第四时间段", L"午自习",
    L"第五时间段", L"第六时间段", L"第七时间段", L"第八时间段", L"第九时间段"
};
static const int kWinterT[9][4] = {
    {8,0,8,45},{9,0,9,45},{10,15,11,0},{11,10,11,55},{13,30,14,15},
    {14,30,15,15},{15,45,16,30},{16,40,17,20},{17,30,18,10}
};
static const wchar_t* kWinterN[9] = {
    L"第一时间段", L"第二时间段", L"第三时间段", L"第四时间段", L"第五时间段",
    L"第六时间段", L"第七时间段", L"第八时间段", L"第九时间段"
};

// 节次 key：午自习=99，第N节/第N时间段/第N时间段=1..N，认中文数字
static int SlotKey(const wchar_t* s)
{
    if (!s) return -100;
    if (wcsstr(s, L"午自习") || wcsstr(s, L"午休")) return 99;
    const wchar_t* p = s;
    while (*p && *p != L'第') p++;
    if (!*p) return -100;
    p++;
    if (*p >= L'0' && *p <= L'9')
    {
        int n = 0;
        while (*p >= L'0' && *p <= L'9') { n = n * 10 + (*p - L'0'); p++; }
        return n;
    }
    static const wchar_t cn[] = L"一二三四五六七八九";
    int d = 0;
    for (int i = 0; i < 9; i++) if (cn[i] == *p) { d = i + 1; break; }
    if (d)
    {
        p++;
        if (*p == L'十')
        {
            p++;
            int e = 0;
            for (int i = 0; i < 9; i++) if (cn[i] == *p) { e = i + 1; break; }
            return d * 10 + e;
        }
        return d;
    }
    if (*p == L'十')
    {
        p++;
        int e = 0;
        for (int i = 0; i < 9; i++) if (cn[i] == *p) { e = i + 1; break; }
        return 10 + e;
    }
    return -100;
}
static int AddLegacySchedule(const wchar_t* name, const int (*t)[4], int n, const wchar_t** nm)
{
    for (int i = 0; i < g_schedCount; i++) if (!wcscmp(g_sched[i].name, name)) return 0;
    if (g_schedCount >= MAX_SCHEDULES) return 0;
    ScheduleDef& s = g_sched[g_schedCount];
    memset(&s, 0, sizeof(s));
    int nid = 0;
    for (int i = 0; i < g_schedCount; i++) if (g_sched[i].id + 1 > nid) nid = g_sched[i].id + 1;
    s.id = nid; s.used = 1; s.count = n;
    wcscpy_s(s.name, name);
    for (int i = 0; i < n; i++)
    {
        s.slot[i].start = t[i][0] * 60 + t[i][1];
        s.slot[i].end   = t[i][2] * 60 + t[i][3];
        wcscpy_s(s.slot[i].name, nm[i]);
    }
    g_schedCount++;
    if (g_courseCount < MAX_COURSES && g_curSched >= 0 && g_curSched < g_schedCount - 1)
    {
        const ScheduleDef& src = g_sched[g_curSched];
        const CourseDef& cs = g_course[(g_curCourse >= 0 && g_curCourse < g_courseCount) ? g_curCourse : 0];
        CourseDef& c = g_course[g_courseCount];
        memset(&c, 0, sizeof(c));
        int cid = 0;
        for (int i = 0; i < g_courseCount; i++) if (g_course[i].id + 1 > cid) cid = g_course[i].id + 1;
        c.id = cid; c.used = 1; c.host = s.id; c.count = n;
        swprintf_s(c.name, L"%s课表", name);
        for (int r = 0; r < n; r++)
        {
            int key = SlotKey(s.slot[r].name);
            int j = -1;
            if (key >= 0)   // -100 = 认不出的名字，别拿它跟另一个"认不出"配成同一节
                for (int q = 0; q < src.count; q++) if (SlotKey(src.slot[q].name) == key) { j = q; break; }
            if (j >= 0 && j < cs.count)
                for (int d = 0; d < 5; d++) wcscpy_s(c.cell[d][r], cs.cell[d][j]);
        }
        g_courseCount++;
    }
    return 1;
}

static void SeedLegacySchedules()
{
    HKEY k;
    DWORD v = 0, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        if (RegQueryValueExW(k, L"LegacySched", NULL, NULL, (BYTE*)&v, &sz) == ERROR_SUCCESS && v == 1)
        { RegCloseKey(k); return; }
        RegCloseKey(k);
    }
    int add = 0;
    add += AddLegacySchedule(L"初四夏季作息", kSummerT, 10, kSummerN);
    add += AddLegacySchedule(L"冬季作息（9节）", kWinterT, 9, kWinterN);
    if (add) { SaveSchedules(); SaveCourses(); }
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
    {
        v = 1; RegSetValueExW(k, L"LegacySched", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}

void LoadSchedules()
{
    memset(g_sched, 0, sizeof(g_sched));
    memset(g_course, 0, sizeof(g_course));
    g_schedCount = g_courseCount = 0;
    g_curSched = g_curCourse = 0;

    HKEY k;
    bool hasS = false, hasC = false;
    std::vector<BYTE> sb, cb;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        DWORD sz = 0, t = 0;
        if (RegQueryValueExW(k, L"Schedules", NULL, &t, NULL, &sz) == ERROR_SUCCESS && t == REG_BINARY && sz >= 8)
        { sb.resize(sz); RegQueryValueExW(k, L"Schedules", NULL, NULL, sb.data(), &sz); hasS = true; }
        sz = 0; t = 0;
        if (RegQueryValueExW(k, L"CourseTables", NULL, &t, NULL, &sz) == ERROR_SUCCESS && t == REG_BINARY && sz >= 8)
        { cb.resize(sz); RegQueryValueExW(k, L"CourseTables", NULL, NULL, cb.data(), &sz); hasC = true; }
        DWORD v = 0; sz = sizeof(v);
        if (RegQueryValueExW(k, L"CourseExpire", NULL, NULL, (BYTE*)&v, &sz) == ERROR_SUCCESS) g_courseExpire = (int)v;
        v = 0; sz = sizeof(v);
        if (RegQueryValueExW(k, L"CurSchedule", NULL, NULL, (BYTE*)&v, &sz) == ERROR_SUCCESS) g_curSched = (int)v;
        v = 0; sz = sizeof(v);
        if (RegQueryValueExW(k, L"CurCourse", NULL, NULL, (BYTE*)&v, &sz) == ERROR_SUCCESS) g_curCourse = (int)v;
        RegCloseKey(k);
    }

    if (!hasS || !hasC)
    {
        // 迁移：老用户首次运行 → 生成内置一套 + 一张课表
        ScheduleDef s; CourseDef c; MakeBuiltIn(s, c);
        g_sched[0] = s; g_schedCount = 1;
        g_course[0] = c; g_courseCount = 1;
        g_curSched = g_curCourse = 0;
        SaveSchedules(); SaveCourses();
        // 默认选中和有效期也落盘，免得每次启动都当"缺键"
        {
            HKEY k;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
            {
                DWORD v = 0;
                v = 0; RegSetValueExW(k, L"CurSchedule", 0, REG_DWORD, (BYTE*)&v, 4);
                v = 0; RegSetValueExW(k, L"CurCourse",   0, REG_DWORD, (BYTE*)&v, 4);
                v = (DWORD)g_courseExpire; RegSetValueExW(k, L"CourseExpire", 0, REG_DWORD, (BYTE*)&v, 4);
                // 2026-11-29：全新安装也得落这个标记，否则第二次启动会跑"早读掩码右移"
                // 迁移，把 PeriodEnabled 从默认（第6-9节）整体挪到（第5-8节）——第九节直接消失
                v = 1; RegSetValueExW(k, L"EarlyGoneV2", 0, REG_DWORD, (BYTE*)&v, 4);
                RegCloseKey(k);
            }
        }
        SeedLegacySchedules();
        return;
    }

    // 读作息表
    const BYTE* p = sb.data();
    int ver = *(const int*)p; p += 4;
    int n = *(const int*)p; p += 4;
    // 2026-11-29 修堆越界读：注册表被截断/写坏时不能凭 n 硬读
    // 单套作息 = 4(id)+64+4(count)+22*(2+2+64) = 1568 字节
    const size_t schedEnt = 4 + MAX_NAME_CHARS * 2 + 4 + (size_t)MAX_SLOTS * (2 + 2 + MAX_NAME_CHARS * 2);
    bool schedOK = (ver == V13_SCHED_VER && n >= 1 && n <= MAX_SCHEDULES &&
                    sb.size() >= 8 + (size_t)n * schedEnt);
    if (schedOK)
    {
        for (int i = 0; i < n; i++)
        {
            ScheduleDef& s = g_sched[i];
            s.id = *(const int*)p; p += 4;
            wcscpy_s(s.name, R16(p, MAX_NAME_CHARS)); p += MAX_NAME_CHARS * 2;
            s.count = *(const int*)p; p += 4;
            if (s.count < 1) s.count = 1; if (s.count > MAX_SLOTS) s.count = MAX_SLOTS;
            for (int k = 0; k < MAX_SLOTS; k++)
            {
                s.slot[k].start = *(const short*)p; p += 2;
                s.slot[k].end   = *(const short*)p; p += 2;
                wcscpy_s(s.slot[k].name, R16(p, MAX_NAME_CHARS)); p += MAX_NAME_CHARS * 2;
            }
            s.used = 1;
        }
        g_schedCount = n;
    }
    // 读课表
    p = cb.data();
    ver = *(const int*)p; p += 4;
    n = *(const int*)p; p += 4;
    // 单套课表 = 4(id)+4(host)+4(count)+4(cols)+64 + 5*22*64 = 7120 字节
    const size_t courseEnt = 4 + 4 + 4 + 4 + MAX_NAME_CHARS * 2 + (size_t)5 * MAX_SLOTS * MAX_NAME_CHARS * 2;
    bool courseOK = (ver == V13_COURSE_VER && n >= 1 && n <= MAX_COURSES &&
                     cb.size() >= 8 + (size_t)n * courseEnt);
    if (courseOK)
    {
        for (int i = 0; i < n; i++)
        {
            CourseDef& c = g_course[i];
            c.id = *(const int*)p; p += 4;
            c.host = *(const int*)p; p += 4;
            c.count = *(const int*)p; p += 4;
            p += 4;   // 列数（固定 5）
            wcscpy_s(c.name, R16(p, MAX_NAME_CHARS)); p += MAX_NAME_CHARS * 2;
            if (c.count < 1) c.count = 1; if (c.count > MAX_SLOTS) c.count = MAX_SLOTS;
            for (int d = 0; d < 5; d++)
                for (int k = 0; k < MAX_SLOTS; k++)
                {
                    wcscpy_s(c.cell[d][k], R16(p, MAX_NAME_CHARS));
                    p += MAX_NAME_CHARS * 2;
                }
            c.used = 1;
        }
        g_courseCount = n;
    }
    // 2026-11-29：blob 校验不过（截断/写坏）→ 直接用内置顶掉，别让后面的代码在 0 套上瞎跑
    if (!schedOK || !courseOK)
    {
        ScheduleDef s0; CourseDef c0; MakeBuiltIn(s0, c0);
        if (!schedOK) { g_sched[0] = s0; g_schedCount = 1; SaveSchedules(); }
        if (!courseOK) { g_course[0] = c0; g_courseCount = 1; SaveCourses(); }
    }
    // 校正当前选中
    if (g_curSched < 0 || g_curSched >= g_schedCount || !g_sched[g_curSched].used) g_curSched = 0;
    if (g_curCourse < 0 || g_curCourse >= g_courseCount || !g_course[g_curCourse].used) g_curCourse = 0;
    // 2026-11-30：课表跟着作息走 —— 启动时也选回绑定到当前作息的那张，别让格子错行
    {
        int sid = g_sched[g_curSched].id;
        for (int i = 0; i < g_courseCount; i++)
            if (g_course[i].used && g_course[i].host == sid) { g_curCourse = i; break; }
    }

    // 2026-11-25 迁移：初四冬季内置的午自习原来是 12:30-13:15，实际 12:50 就下课睡觉。
    // 只迁移"内置那套且午自习还是原值"的数据（名字 + 750/795 双条件），用户改过其它时间的不碰。
    {
        bool dirty = false;
        for (int i = 0; i < g_schedCount; i++)
        {
            ScheduleDef& s = g_sched[i];
            if (wcscmp(s.name, L"初四冬季作息（内置）") != 0) continue;
            for (int k2 = 0; k2 < s.count; k2++)
                if (wcscmp(s.slot[k2].name, L"午自习") == 0 && s.slot[k2].start == 750 && s.slot[k2].end == 795)
                { s.slot[k2].end = 770; dirty = true; }
        }
        if (dirty) SaveSchedules();
    }

    // 2026-11-29 用户：早读那一节删掉 —— 已有数据一次性迁移：
    //   作息里去掉"早读"这一格（后面的节次整体上移），挂在这套作息下的课表格子也一起上移。
    {
        bool dirty2 = false;
        for (int i = 0; i < g_schedCount; i++)
        {
            ScheduleDef& s = g_sched[i];
            int i0 = -1;
            for (int k = 0; k < s.count; k++)
                if (wcsstr(s.slot[k].name, L"早读")) { i0 = k; break; }
            if (i0 < 0 || s.count <= 1) continue;
            for (int k = i0; k < s.count - 1; k++) s.slot[k] = s.slot[k + 1];
            memset(&s.slot[s.count - 1], 0, sizeof(SlotDef));
            s.count--;
            for (int c2 = 0; c2 < g_courseCount; c2++)
            {
                if (g_course[c2].host != s.id) continue;
                CourseDef& cc = g_course[c2];
                for (int d = 0; d < 5; d++)
                {
                    for (int r = i0; r < cc.count - 1; r++) wcscpy_s(cc.cell[d][r], cc.cell[d][r + 1]);
                    if (cc.count > 0) cc.cell[d][cc.count - 1][0] = 0;
                }
                if (cc.count > 0) cc.count--;
            }
            dirty2 = true;
        }
        // 迁移只做一次：本机早就删过早读（dirty2=false）也要把掩码补移一次，用标记兜住
        bool earlyDone = false;
        {
            HKEY hk0;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hk0) == ERROR_SUCCESS)
            {
                DWORD v0 = 0, s0 = sizeof(v0);
                earlyDone = (RegQueryValueExW(hk0, L"EarlyGoneV2", NULL, NULL, (LPBYTE)&v0, &s0) == ERROR_SUCCESS);
                RegCloseKey(hk0);
            }
        }
        if (dirty2) { SaveSchedules(); SaveCourses(); }
        if (!earlyDone)
        {
            // 2026-11-29：按节次下标存的配置也得整体右移一位（丢掉早读那一位），
            // 否则老用户改过的时间、关掉的节次、铃声/弹窗勾选全部错位一节。
            HKEY hk;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ | KEY_SET_VALUE, &hk) == ERROR_SUCCESS)
            {
                const wchar_t* dws[] = { L"SegOn", L"PeriodEnabled", L"BellUpMask", L"BellDownMask", L"PopOnMask", L"SchedPopMask" };
                for (int q = 0; q < 6; q++)
                {
                    DWORD v = 0, sz2 = sizeof(v);
                    if (RegQueryValueExW(hk, dws[q], NULL, NULL, (LPBYTE)&v, &sz2) == ERROR_SUCCESS)
                    { v = (v >> 1) & 0x7FFu; RegSetValueExW(hk, dws[q], 0, REG_DWORD, (LPBYTE)&v, sizeof(v)); }
                }
                short ov[22];
                DWORD sz3 = sizeof(ov);
                if (RegQueryValueExW(hk, L"TimeOv", NULL, NULL, (LPBYTE)ov, &sz3) == ERROR_SUCCESS && sz3 >= sizeof(ov))
                {
                    short nv[22];
                    for (int i = 0; i < 10; i++) { nv[i] = ov[i + 1]; nv[11 + i] = ov[12 + i]; }
                    nv[10] = -1; nv[21] = -1;
                    RegSetValueExW(hk, L"TimeOv", 0, REG_BINARY, (LPBYTE)nv, sizeof(nv));
                }
                // BellVols 是 BYTE[22]（前 11 上课 + 后 11 下课）—— 上轮按 short[11] 读是整个错的
                unsigned char bvv[22];
                DWORD sz4 = 22;
                if (RegQueryValueExW(hk, L"BellVols", NULL, NULL, (LPBYTE)bvv, &sz4) == ERROR_SUCCESS && sz4 >= 22)
                {
                    unsigned char nb[22];
                    for (int i = 0; i < 10; i++) { nb[i] = bvv[i + 1]; nb[11 + i] = bvv[12 + i]; }
                    nb[10] = 30; nb[21] = 30;
                    RegSetValueExW(hk, L"BellVols", 0, REG_BINARY, (LPBYTE)nb, 22);
                }
                RegCloseKey(hk);
            }
            HKEY hkE;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hkE, NULL) == ERROR_SUCCESS)
            {
                DWORD one = 1;
                RegSetValueExW(hkE, L"EarlyGoneV2", 0, REG_DWORD, (LPBYTE)&one, sizeof(one));
                RegCloseKey(hkE);
            }
        }
    }
    SeedLegacySchedules();
}

bool      g_hud = false;            // 调试 HUD：岛下方显示状态（注册表 DebugHud=1 打开）
// ===== 考试模式（2026-11-16）=====
// 开考之后只留一条会走时间的迷你岛，别的岛一律不许弹；天空切纯色（关掉实时天气）。
// 退出必须从托盘进设置、再输一次二级密码 —— 学生点不到"关闭"。
double    g_notchDrop = 0.0;        // 上课时迷你岛下移的插值 0~1（3.5px）
bool      g_examOn = false;
wchar_t   g_examPwd[32] = L"426426";   // 二级密码，默认 426426，可在自定义页改
HWND      sExam = NULL;                // 作息表页顶部的开关
HWND      sExamPwdEdit = NULL;         // 自定义页的密码框
HWND      sSchedPop = NULL;            // 自定义页：下课后自动弹课表
bool      g_schedPop = true;           // 下课后自动弹课表（注册表 SchedPop，默认开）
float     g_speedDbg = 1.0f;        // HUD 里显示的速度（动画速度功能回滚了，先占位）
// 小岛/迷你岛 → 大岛 时，天空动画要"重新播一遍"还是"直接接着变"（注册表 SkyAnimReplay）
// 默认不重播：我说"大岛毫无征兆地把动画抢过来重播一遍"很别扭。从空屏弹出时无所谓，一定会演。
bool     skyReplay = false;
bool     pageFlipAnim = true;       // 2026-11-25（C）：页面切换是否用翻页渐隐（false=直接切换老样式）
int      notchA = 45;              // 迷你岛静止后的透明度 %（注册表 NotchAlpha，默认 45）
int      skyEn = 1;                // 天空背景总开关（注册表 SkyOn，0=纯色底板）
// 联网取到的**真实**日出/日落（当天分钟数，-1=没有）。SkyToday() 优先用它们，
// 拿不到才退回本地天文算法 —— 实测本地简化公式能差 7~8 分钟（2026-10-18 核对过）。
int      sunRiseMin = -1, sunSetMin = -1, sunDay = 0;
// 迷你岛时间"背后"的实际亮度：太亮就把字改成深色（只改字，不动背景）

int       privKind = 0;             // 当前这条提示是哪种：0=不是隐私提示 1=麦克风 2=摄像头 3=两个都在
int       privWant = 0;             // 挂着待弹的那条（岛正忙时先存着）
bool      privWait = false;         // 有挂着的没弹出去
bool      bgmOn = true;             // 是否播放《回家》（GUI 可关）
int       bgmV  = 15;               // 《回家》音量 0~100，默认 15%
bool      bgmPlay = false;          // 当前是否在播（MCI 已打开）
bool      bgmPause = false;         // 暂停中（曲子还在，只是没往前走）
RECT      plyBtn = {0,0,0,0};       // 播放/暂停键的屏幕矩形（命中测试用，每帧更新）
BYTE*     covPx = NULL;             // 专辑封面解码后的预乘 BGRA（COVER_S×COVER_S），NULL=没有封面
float     sf = 0.0f;                // 形状因子：0=普通圆角弹窗，1=吸顶刘海形
float     sf0 = 0.0f, sf1 = 0.0f;   // 变身过程中的形状起止

// 只有"岛形"那一块让窗口接收输入，其它地方一律穿透 —— 否则顶部 100px 会挡住下面窗口的点击
bool IslandHitTest(POINT ptScreen)
{
    if (islandMode == MODE_IDLE || islandW < 2 || islandH < 2) return false;
    // islandX/islandY 是岛在**屏幕坐标**下的左上角（画布里的位置是 islandX-n，见 DrawIsland 的 ox = islandX - n）。
    // 这里以前写成 ptScreen.x - n 再跟 islandX 比 —— 多减了一个窗口偏移 n，
    // 于是整个可点区域被右移了 n 像素（n 最多能到几百），大岛/小岛根本点不到。
    return (ptScreen.x >= islandX && ptScreen.x < islandX + islandW &&
            ptScreen.y >= islandY && ptScreen.y < islandY + islandH);
}

#define WM_ALARM_TRIGGER (WM_USER + 1)
#define WM_TRAYICON (WM_USER + 2)
#define ID_TRAY_EXIT 1001
#define ID_TRAY_TEST 1002
#define ID_TRAY_NEXT 1003
#define ID_TRAY_AUTOSTART 1004
#define ID_MINI_SHOW       1030
#define ID_MINI_HIDE       1031
#define ID_NOTCH_TOGGLE    1032
#define ID_TRAY_HOLIDAY    1017
#define ID_TRAY_SETTINGS   1018
#define ID_TRAY_SKY        1019   // 天空背景开关（老复选框，已被下面两个单选取代）
#define ID_SKY_MODE_SKY    1062   // 底板：天气模式（日出日落 / 天气）
#define ID_SKY_MODE_SOLID  1063   // 底板：纯色模式
#define ID_TBL_OLD         1040
#define ID_TBL_WINTER      1041   // = 冬季作息
#define ID_TBL_W4          1042   // = 初四冬季作息
#define ID_TRAY_AUDIO_ON   1020
#define ID_PERIOD_BASE 2001
#define ID_TIMER_RESHOW_MENU 99
#define ID_TRAY_STATUS 1013
#define ID_TRAY_TRANSPARENCY 1014
#define ID_TRAY_UNINSTALL 1016
#define HOTKEY_ID_DEBUG 1
#define HOTKEY_ID_SETTINGS 2
#define HOTKEY_ID_PLAYER 3

LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
void CreateIslandWindow(HINSTANCE hInstance);
void StartTimerThread();
DWORD WINAPI TimerThreadProc(LPVOID lpParam);
void LoadAlarmTimes();
void CreateTrayIcon(HWND hWnd);
void RemoveTrayIcon(HWND hWnd);
void ShowNextAlarmTime();
bool NextClassStart(int* hh, int* mm, int* period = NULL, bool forSchedule = false);
void ToggleAutoStart();
void TriggerAlarm(AlarmType type);
void UpdateIslandDisplay(HWND hWnd, float scale, BYTE alpha);
// 沿胶囊轮廓画"课堂进度光弧"：起点顶部中点，顺时针，弧长 = 进度 × 周长。
// 注意：点在岛内坐标上算（0..w / 0..h），最后再加 ox/oy。
static void DrawProgressRing(BYTE* p, int stride, int width, int height,
                             int ox, int oy, int w, int h, double prog,
                             int cr, int cg, int cb)
{
    if (prog <= 0.0 || w < 10 || h < 10) return;
    const double PI = 3.14159265358979323846;
    double r  = h * 0.5;
    double L1 = w * 0.5 - r;                    // 顶部直边（中点到半圆起点）
    if (L1 < 0) L1 = 0;
    double bot = w - 2.0 * r; if (bot < 0) bot = 0;
    double P = 2.0 * L1 + 2.0 * PI * r + bot;   // 周长
    if (P < 6) return;
    double L = P * prog;
    double inset = 1.7;                         // 往岛内缩 1.7px，别糊在圆角羽化上
    double rr = r - inset; if (rr < 1.0) rr = 1.0;

    auto dot = [&](int x, int y, int a)
    {
        if (x < 0 || y < 0 || x >= width || y >= height || a <= 0) return;
        BYTE* q = p + ((size_t)y * stride + x) * 4;
        q[0] = (BYTE)((cb * a + q[0] * (255 - a)) / 255);
        q[1] = (BYTE)((cg * a + q[1] * (255 - a)) / 255);
        q[2] = (BYTE)((cr * a + q[2] * (255 - a)) / 255);
        q[3] = (BYTE)(a + q[3] * (255 - a) / 255);
    };

    for (double s = 0; s < L; s += 0.6)
    {
        double x, y;
        if (s < L1)                                   { x = w * 0.5 + s;                     y = inset; }
        else if (s < L1 + PI * r)                     { double a = (s - L1) / r;
                                                        x = (w - r) + rr * sin(a);           y = r - rr * cos(a); }
        else if (s < L1 + PI * r + bot)               { x = (w - r) - (s - L1 - PI * r);     y = h - inset; }
        else if (s < L1 + 2 * PI * r + bot)           { double a = (s - L1 - PI * r - bot) / r;
                                                        x = r - rr * sin(a);                 y = r + rr * cos(a); }
        else                                          { x = r + (s - (L1 + 2 * PI * r + bot)); y = inset; }

        int ix = ox + (int)(x + 0.5), iy = oy + (int)(y + 0.5);
        // 2.5px 宽：芯 + 一半的一格 + 更淡的外圈（太细了看不见）
        dot(ix,     iy,     235);
        dot(ix + 1, iy,     160);
        dot(ix,     iy + 1, 160);
        dot(ix + 1, iy + 1, 110);
        dot(ix + 2, iy,      60);
        dot(ix,     iy + 2,  60);
    }
}

void DrawIsland(BYTE* p, int stride, int width, int height, IslandState& IS, bool clearCanvas = true);
void CompositeGlyph(BYTE* p, const BYTE* mask, int stride, int x0, int y0, int x1, int y1, COLORREF color);
bool EnsureBuffers();
void CleanupCachedResources();
void AnimTick(IslandState& IS);
LONGLONG NowMs();
void ShowMessageIsland(const wchar_t* text, int extraW = 0, const wchar_t* small = NULL, bool sched = false);
void ShowScheduleIsland();
void UpdateSchedTabs();
void ShowTimetableWnd();
static bool gTabsWant = false;
void ShowPlayerIsland();                   // 让大岛以"音乐播放器"样式出现并定格
void PlayerTick();                         // 播放器的低频心跳（只负责那行提示淡出）
void ClosePlayer();                        // 停音乐 + 收回播放器岛
bool PlayerButtonHit(POINT ptScreen);      // 命中播放/暂停键 → 切一下
void BgmToggle();                          // 播放 / 暂停
void BgmStop();                            // 停掉并关掉播放器
void LoadPeriodEnabled();
void AudioPlay(AlarmType type, int vol);
HICON AppIcon(bool small = false);
void AudioPlayAsync(AlarmType type);       // 后台线程播放，不占 UI 线程
void AudioStop();
void AudioResolvePath();
void LoadAudioCfg();
void SaveAudioCfg();
void SavePeriodEnabled();
void LoadNotchCfg();
void SaveNotchCfg();
void SaveHolidayCfg();
void ShowSettingsWindow(HWND owner);
void RefreshCourseUI();
void RefreshSchedList();          // 2026-11-25（D）：主页作息列表刷新
static void ImportCourseFromXlsx(const wchar_t* path);   // 2026-11-29：Excel 课表导入
bool AskRename(HWND owner, int kind, const wchar_t* current, wchar_t* out);
static LRESULT CALLBACK CleanProc(HWND h, UINT m, WPARAM wParam, LPARAM lParam);
static bool ShowCleanDialog(HWND owner);
extern int g_cleanDeleted;
// 考试模式（2026-11-16）
void ApplyExamMode(bool on);
static void SaveExamCfg();
static void LoadExamCfg();
static void SaveSchedCfg();       // 下课后自动弹课表（V1.3）
void ShowTrayMenu(HWND hWnd);
void AlarmLabel(AlarmType t, wchar_t* out);
void FitBigWidth(const wchar_t* label, const wchar_t* big, const wchar_t* extra, int extraPx = 0);
void EnableDpiAwareness();
DWORD GetOsBuild();

LONGLONG NowMs();
void ComputeCanvasSize();
void PrepareBackdropBeforeShow();
void PopTick(int tw, int th, int maxStep, int* step);
void ShowMiniIsland();
void HideMiniIsland();
static void SideHide(int kind);   // HideMiniIsland 里收副岛用（定义在 SideShow 那段）
static void SideMergeCancel();    // 副岛并回迷你岛途中被别的岛打断
static void SideShowTimeIfNeeded();   // 2026-11-29：倒计时弹出时保证副岛在（定义在 SideShow 之后）
void MiniHoldTick();
void ShowNotch();
void HideNotch();
void NotchHoldTick();
void SelfTestStart(int which);   // C4：单项测试（SetProc 里转发用）
static void TcRun(int cmd);      // 2026-11-23：内嵌测试中心的测试项执行
static void TcEndTest();         // 2026-11-25：结束测试 —— 一键回到正常状态
static int  g_tcCat = 0;             // 测试中心当前分类（定义早于 SetProc 自绘分支）
static void TcApplyCat(int cat);
bool GetPeriodTime(int period, AlarmType type, int* hh, int* mm);
bool BreakInfoActive(LONGLONG* outTargetMs);
bool ClassInProgress(LONGLONG* startMs, LONGLONG* endMs);
bool NextBreakTarget(LONGLONG* outTargetMs);
bool PeriodEnabled(int i);
void GestureTick();
void PollGesture();
bool EnsureBuffers();
void UpdateIslandDisplay(HWND hWnd, float scale, BYTE alpha);
void AnimTick(IslandState& IS);

// ===== 缓动 =====
float easeOutCubic(float t)
{
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

// 两端速度为 0 的平滑缓动（收回用）
float easeInOutCubic(float t)
{
    if (t < 0.5f) return 4.0f * t * t * t;
    float u = -2.0f * t + 2.0f;
    return 1.0f - (u * u * u) / 2.0f;
}

// 欠阻尼弹簧：冲过目标再回弹。宽/高/位移三条参数故意不同步 → 才像果冻在颤
float springCurve(float t, float a, float b)
{
    return 1.0f - expf(-a*t) * (cosf(b*t) + (a/b)*sinf(b*t));
}
// 2026-11-21 用户："全局果冻效果太冲了，稍微减缓" → 增大阻尼a、减小振荡b，过冲减半
float springW(float t) { return springCurve(t, 10.0f, 10.0f); }  // 宽度：过冲约 8%（原14%）
float springH(float t) { return springCurve(t,  9.0f, 11.0f); }  // 高度：过冲约 10%（原16%）
float springY(float t) { return springCurve(t,  7.0f,  9.0f); }  // 竖向位移：过冲约 14%（原28%）

// 扫描整段曲线取最大范围：过冲时不被裁
void ComputeCanvasSize()
{
    float maxW = (float)bigW;
    float maxBottom = (float)(ISLAND_FINAL_Y + bigH);
    for (int i = 0; i <= 512; i++)
    {
        float t = i / 512.0f;
        float w = ISLAND_MIN_WIDTH  + (bigW - ISLAND_MIN_WIDTH) * springW(t);
        float h = ISLAND_MIN_HEIGHT + (bigH - ISLAND_MIN_HEIGHT) * springH(t);
        float y = ISLAND_FINAL_Y * springY(t);
        if (w > maxW) maxW = w;
        if (y + h > maxBottom) maxBottom = y + h;
    }
    cw = (int)maxW + SIDE_MARGIN;      // 留白砍 85%：原 8 → 3
    ch = (int)maxBottom + SIDE_MARGIN;
    if (cw < bigW) cw = bigW;
    if (ch < ISLAND_FINAL_Y + bigH) ch = ISLAND_FINAL_Y + bigH;
    // 常驻小岛 + 它下方那行提示文字也要完整画出来
    int miniBottom = ISLAND_FINAL_Y + MINI_HEIGHT + HINT_GAP;
    if (ch < miniBottom) ch = miniBottom;
    // 大岛下面那行提示（长按关闭…）也要画得下
    if (ch < ISLAND_FINAL_Y + bigH + HINT_GAP) ch = ISLAND_FINAL_Y + bigH + HINT_GAP;
    // 2026-11-23 卡顿根治之一：画布地板抬到 1120×200。
    // 以前画布跟着"这次弹的是谁"变（迷你岛 154×130 / 大岛 438×130），UpdateIslandDisplay 的档位
    // 又按 islandW 在 520/1120 之间切 —— 变身动画中途 islandW 跨过 400 的那一帧必然
    // 重建画布 + SetWindowPos 改窗口，层叠窗口一重分配 DWM 就顿一下，
    // 用户看到的就是"每点一次卡一下"。现在弹出第一帧就定型成大画布，全程零重建零改窗。
    // 1120×200 装得下：大岛(422/683)±果冻过冲、播放器 640×124、双侧副岛、提示行。
    // 只有内容真比 1120 还宽的超长消息岛才由下面的 envelope 往上放宽。
    if (cw < 1120) cw = 1120;
    if (ch < 200) ch = 200;
    if (cw > B) cw = B;
    cnv = (B - cw) / 2;
}

// 毫秒时钟
LONGLONG NowMs()
{
    LARGE_INTEGER f, c;
    if (!QueryPerformanceFrequency(&f) || f.QuadPart == 0) return GetTickCount64();
    QueryPerformanceCounter(&c);
    return (LONGLONG)(c.QuadPart * 1000LL / f.QuadPart);
}

// ===== E2 性能基线（2026-11-21）=====
// 只在 -DPERF_LOG 的测试构建里编译，交付版一个字节都不多。
// 日志 D:/aab/perf.log：tag,耗时(ms),细节。微秒计时，毫秒太小测不准单帧。
#ifdef PERF_LOG
static FILE*    g_perfF    = NULL;
static LONGLONG g_perfBoot = 0;
static bool     g_perfDrawn = false;

static LONGLONG PerfUs()
{
    LARGE_INTEGER f, c;
    if (!QueryPerformanceFrequency(&f) || f.QuadPart == 0) return GetTickCount64() * 1000LL;
    QueryPerformanceCounter(&c);
    return (LONGLONG)(c.QuadPart * 1000000LL / f.QuadPart);
}

static void PerfLogW(const char* tag, LONGLONG us, const char* detail)
{
    if (!g_perfF) g_perfF = fopen("D:/aab/perf.log", "w");
    if (g_perfF)
    {
        fprintf(g_perfF, "%s,%.3f,%s\n", tag, us / 1000.0, detail ? detail : "");
        fflush(g_perfF);
    }
}
#endif

// 节日皮肤：中秋（按年查表）/ 国庆（固定 10/1~10/7）；HolidayForce=1/2 强制预览，HolidaySkin=0 关掉
struct HolidayDate { int y, m, d; };
static const HolidayDate g_midautumn[] = {
    {2026, 9,25}, {2027, 9,15}, {2028,10, 3}, {2029, 9,22}, {2030, 9,12},
    {2031,10, 1}, {2032, 9,19}, {2033, 9, 8}, {2034, 9,27}, {2035, 9,16},
};

static bool IsMidAutumn(int y, int m, int d)
{
    for (const auto& hd : g_midautumn)
        if (y == hd.y && m == hd.m && d == hd.d) return true;
    return false;
}
static int DaysInMonth(int y, int m)
{
    static const int dm[13] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return (m >= 1 && m <= 12) ? dm[m] : 30;
}

// 返回 0=无 / 1=中秋 / 2=国庆。范围含"前一天"——学校当天不上学，只有前一天有人看
// 2026-11-23 提到全局：测试中心要能即时切"中秋/国庆彩蛋"，不用重启
// -1=还没读过；0=没强制；1/2=强制；9=强制关闭
int g_holidayForce = -1;
int g_holidayForceDate = 0;

int HolidayToday()
{
    int& force = g_holidayForce;        // -1=还没读过；0=没强制；1/2=强制；9=强制关闭
    int& forceDate = g_holidayForceDate; // yyyymmdd：按指定日期假装"今天"（预览/测试用）
    if (force < 0)
    {
        force = 0;
        HKEY hKey;
        if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
        {
            DWORD v = 0, sz = sizeof(v);
            if (RegQueryValueEx(hKey, L"HolidayForce", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) force = (int)v;
            v = 0; sz = sizeof(v);
            if (RegQueryValueEx(hKey, L"HolidayForceDate", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) forceDate = (int)v;
            v = 1; sz = sizeof(v);
            if (RegQueryValueEx(hKey, L"HolidaySkin", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) holidayEnabled = (v != 0);
            RegCloseKey(hKey);
        }
        if (force != 1 && force != 2 && force != 9) force = 0;
        if (forceDate < 19000101 || forceDate > 29991231) forceDate = 0;
    }
    if (force == 9) return 0;           // 9 = 强制关闭
    if (force) return force;            // 强制预览优先（测试/预览用）
    if (!holidayEnabled) return 0;                 // 我把"特殊节日提醒"关掉了 → 当作平常日子

    int y, m, d;
    if (forceDate) { y = forceDate / 10000; m = (forceDate / 100) % 100; d = forceDate % 100; }
    else { SYSTEMTIME st; GetLocalTime(&st); y = st.wYear; m = st.wMonth; d = st.wDay; }

    static int lastDay = -1, cached = 0;    // 按"日期"缓存，跨零点也会自动更新
    int day = y * 10000 + m * 100 + d;
    if (day != lastDay)
    {
        lastDay = day;
        cached = 0;
        if (IsMidAutumn(y, m, d))                                cached = 1;
        else if (m == 10 && d >= 1 && d <= 7)                    cached = 2;   // 国庆假期
        else                                                     // 否则看"明天"是不是节日
        {
            int ny = y, nm = m, nd = d + 1;
            if (nd > DaysInMonth(ny, nm)) { nd = 1; if (++nm > 12) { nm = 1; ++ny; } }
            if (IsMidAutumn(ny, nm, nd))                         cached = 1;
            else if (nm == 10 && nd == 1)                        cached = 2;
        }
    }
    return cached;
}

// 节日文案：我要求就写「中秋快乐」/「国庆快乐」，不要"明天就是…"那套
const wchar_t* HolidayGreet()
{
    int h = HolidayToday();
    return h == 1 ? L"中秋快乐" : (h == 2 ? L"国庆快乐" : L"");
}
const wchar_t* HolidayMark() { return HolidayToday() == 1 ? L" ●" : (HolidayToday() == 2 ? L" ★" : L""); }

// 岛形覆盖率：一个函数画完"普通圆角矩形"到"吸在屏幕边缘的刘海形"的连续过渡
//   sf=0 → 普通弹窗（四角圆角）；sf=1 → 迷你岛（上边齐平 + 顶边两侧向外拐的小圆弧）
//   中间值给变身动画用，形状随 sf 平滑变形，收尾时不会再"咯噔"一下
// 圆角的"连续曲率"指数：2 = 正圆弧，越大越方，2~3 之间最像 iOS 那种圆角。
// 全文件只在这里改，改完岛形/描边/命中区一起变。
static const float SHAPE_N = 2.0f;

static inline float IslandCoverage(int lx, int ly, int w, int h, int rx, int ry, float sf, float* outDist = NULL)
{
    if (w <= 0 || h <= 0) return 0.0f;
    int bx0 = 0, bx1 = w;                          // 主体就是整宽（外拐圆弧已去掉）
    int topR = (int)(rx * (1.0f - sf) + 0.5f);     // 上两角：普通圆角 → 迷你岛时收成直角
    float best;
    {
        float d = 0.0f;
        if (lx < bx0) d = (float)(bx0 - lx);
        else if (lx >= bx1) d = (float)(lx - bx1 + 1);
        if (ly < 0) d = (float)(-ly);
        else if (ly >= h) { float t = (float)(ly - h + 1); if (t > d) d = t; }
        if (ry > 1 && ly >= h - ry && (lx < bx0 + ry || lx >= bx1 - ry))
        {
            int dx = (lx < bx0 + ry) ? (bx0 + ry - lx) : (lx - (bx1 - ry));
            int dy = ly - (h - ry);
            // 2026-11-14：圆角用"连续曲率"（超椭圆）：(|dx|/r)^SHAPE_N + (|dy|/r)^SHAPE_N <= 1。
            //   SHAPE_N = 2   → 普通圆弧（数学上最圆，但直边接圆弧那一点曲率突变，看着"顶"）
            //   SHAPE_N = 4   → iOS 那种方中带圆，但半径给到 h/2 时两端会拉平
            //   SHAPE_N = 2.6 → 现在的取值：曲率连续、轮廓又还很圆
            // 想更圆往 2 调，想更"方"往 4 调，改这一个常量就行。
            float a = (float)dx / (float)ry, b = (float)dy / (float)ry;
            float f = powf(powf(a, SHAPE_N) + powf(b, SHAPE_N), 1.0f / SHAPE_N);
            if (f <= 1.0f) d = 0.0f;
            else { float e = (f - 1.0f) * (float)ry; if (e > d) d = e; }
        }
        if (topR > 1 && ly < topR && (lx < bx0 + topR || lx >= bx1 - topR))
        {
            int dx = (lx < bx0 + topR) ? (bx0 + topR - lx) : (lx - (bx1 - topR));
            int dy = topR - ly;
            float a = (float)dx / (float)topR, b = (float)dy / (float)topR;
            float f = powf(powf(a, SHAPE_N) + powf(b, SHAPE_N), 1.0f / SHAPE_N);
            if (f <= 1.0f) d = 0.0f;
            else { float e = (f - 1.0f) * (float)topR; if (e > d) d = e; }
        }
        // 羽化别开太大：2.5px 时圆角边缘会被"多段直线"近似出来，看着像八边形。
        // 1.0px 足够抗锯齿，又不会把弧线切碎。
        // 1.0 只覆盖一个像素、且那个像素直接被算成 0 → 等于硬边；
        // 2.5 又会把圆弧切成多段直线（八边形感）。1.8 是这两者之间的平衡点。
        // 2026-11-11 我要 5px 描边。之前一直不敢加宽是因为误以为"八边形"是羽化造成的，
        // 后来发现那是迷你岛被 rx=16 强制小圆角（已删）。羽化本身没问题，直接给 5。
        const float FEATHER = 2.5f;   // 2026-11-14 用户嫌 5px 羽化肉眼可见，收到 2.5
        if (outDist)
        {
            if (d > 0.0f) *outDist = d;                  // 岛外
            else
            {
                int e1 = lx, e2 = w - 1 - lx, e3 = ly, e4 = h - 1 - ly;
                int mn = e1 < e2 ? e1 : e2;
                int mn2 = e3 < e4 ? e3 : e4;
                if (mn2 < mn) mn = mn2;
                *outDist = -(float)mn;                    // 岛内：离最近边几像素（负）
            }
        }
        best = (d <= 0.0f) ? 1.0f : (d >= FEATHER ? 0.0f : 1.0f - d/FEATHER);
    }
    if (best >= 1.0f) return 1.0f;
    return best;
}

// 圆角覆盖率，边界 1.5px 羽化
// 2026-11-14：形状覆盖率缓存。
//   同一个岛形一帧里要被问好几遍（底板 / 描边 / 补 alpha / 星星雨点），每次都要开方。
//   按 (w,h,rx,ry,sf) 缓存成 0..255 的表：定格时形状不变，后面几次全是查表。
//   变身过程中 w/h 每帧都变、缓存会一直重建 —— 那也不过是"把本来就要算的那一遍挪了位置"。
static BYTE* g_covTab = NULL;
static int   g_covW = 0, g_covH = 0, g_covRx = 0, g_covRy = 0;
static float g_covSf = -1.0f;

static void CovTableBuild(int w, int h, int rx, int ry, float sfUse)
{
    if (g_covTab && g_covW == w && g_covH == h && g_covRx == rx && g_covRy == ry && g_covSf == sfUse)
        return;
    if (g_covTab) { free(g_covTab); g_covTab = NULL; }
    g_covW = 0;
    if (w <= 0 || h <= 0 || w > 1600 || h > 800) return;      // 尺寸离谱就不缓存
    g_covTab = (BYTE*)malloc((size_t)w * (size_t)h);
    if (!g_covTab) return;
    for (int y = 0; y < h; y++)
    {
        BYTE* row = g_covTab + (size_t)y * w;
        for (int x = 0; x < w; x++)
            row[x] = (BYTE)(IslandCoverage(x, y, w, h, rx, ry, sfUse) * 255.0f + 0.5f);
    }
    g_covW = w; g_covH = h; g_covRx = rx; g_covRy = ry; g_covSf = sfUse;
}

static inline float ShapeCoverage(int lx, int ly, int w, int h, int rx, int ry, float* outDist = NULL)
{
    // 迷你岛尺寸（150×48 上下）一律四角全圆：sf 这个全局量在多次变身之后会残留，
    // 光靠"结束时分身"收不干净，这里按尺寸兜底，最稳。
    float sfUse = (w <= NOTCH_WIDTH + 12 && h <= NOTCH_HEIGHT + 12) ? 0.0f : sf;
    // 要"离边距离"的两处（描边、补 alpha）没法查表，照旧现算
    if (!outDist)
    {
        CovTableBuild(w, h, rx, ry, sfUse);
        if (g_covTab && lx >= 0 && ly >= 0 && lx < w && ly < h)
            return g_covTab[(size_t)ly * w + lx] * (1.0f / 255.0f);
    }
    return IslandCoverage(lx, ly, w, h, rx, ry, sfUse, outDist);
}

// 缩放屏下不感知 DPI 会坐标错位
void EnableDpiAwareness()
{
    HMODULE hUser = GetModuleHandleW(L"user32.dll");
    if (!hUser) return;
    typedef BOOL (WINAPI* pfnSPDAC)(HANDLE);
    pfnSPDAC pAC = (pfnSPDAC)GetProcAddress(hUser, "SetProcessDpiAwarenessContext");
    if (pAC)
    {
        SetLastError(0);
        if (pAC((HANDLE)-4)) { Q = true; return; }
        // 清单已声明时再调用会失败 → 当已启用
        if (GetLastError() == ERROR_ACCESS_DENIED) { Q = true; return; }
        SetLastError(0);
        if (pAC((HANDLE)-2)) { Q = true; return; }
        if (GetLastError() == ERROR_ACCESS_DENIED) { Q = true; return; }
    }
    typedef BOOL (WINAPI* pfnSPDA)(void);
    pfnSPDA pA = (pfnSPDA)GetProcAddress(hUser, "SetProcessDPIAware");
    if (pA && pA()) Q = true;
    else if (GetLastError() == ERROR_ACCESS_DENIED) Q = true;
}

DWORD GetOsBuild()
{
    typedef LONG (WINAPI* pfnRtlGetVersion)(OSVERSIONINFOEXW*);
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (hNtdll)
    {
        pfnRtlGetVersion p = (pfnRtlGetVersion)GetProcAddress(hNtdll, "RtlGetVersion");
        if (p)
        {
            OSVERSIONINFOEXW os = {0};
            os.dwOSVersionInfoSize = sizeof(os);
            if (p(&os) == 0) return os.dwBuildNumber;
        }
    }
    return 0;
}

bool EnsureBuffers()
{
    int W = cw, H = ch;
    // 画布尺寸会随岛宽变化（大岛宽度自适应），尺寸一变就必须重建 DIB ——
    // 否则 UpdateLayeredWindow 会读到缓冲区外面，屏幕上就是一块"随岛变大"的黑块
    if ((U && Y) && cc == W && cch == H) return true;
    if (V) { DeleteObject(V); V = NULL; X = NULL; }
    if (Z) { DeleteObject(Z); Z = NULL; aa = NULL; }
    if (U) { DeleteDC(U); U = NULL; }
    if (Y) { DeleteDC(Y); Y = NULL; }
    if (W < 2 || H < 2) return false;
#ifdef PERF_LOG
    { char d[64]; sprintf_s(d, "rebuild %dx%d", W, H); PerfLogW("buf", 0, d); }
#endif
    HDC hdcScreen = GetDC(NULL);
    BITMAPINFO bmi = {0};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W; bmi.bmiHeader.biHeight = -H;
    bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
    V  = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, (void**)&X, NULL, 0);
    Z = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, (void**)&aa, NULL, 0);
    U  = CreateCompatibleDC(hdcScreen);
    Y = CreateCompatibleDC(hdcScreen);
    ReleaseDC(NULL, hdcScreen);
    if (!V || !Z) return false;
    if (!U || !Y) return false;
    SelectObject(U, V);
    SelectObject(Y, Z);
    SetBkMode(Y, TRANSPARENT);
    SetTextColor(Y, RGB(255,255,255));
    cc = W; cch = H;
    return true;
}

void CleanupCachedResources()
{
    if (U)  { DeleteDC(U);   U = NULL; }
    if (V)  { DeleteObject(V); V = NULL; }
    if (Y) { DeleteDC(Y);  Y = NULL; }
    if (Z) { DeleteObject(Z); Z = NULL; }

    X = aa = NULL;
    for (int i = 0; i < 2; i++)
    {
        for (auto& kv : ee[i]) DeleteObject(kv.second);
        ee[i].clear();
    }
}

static HFONT GetCachedFont(int size, bool bold)
{
    std::map<int, HFONT>& m = ee[bold ? 1 : 0];
    auto it = m.find(size);
    if (it != m.end()) return it->second;
    HFONT f = CreateFont(size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    m[size] = f;
    return f;
}

// 蒙版按亮度当 alpha 合成（BGRA 预乘）
void CompositeGlyph(BYTE* p, const BYTE* mask, int stride, int x0, int y0, int x1, int y1, COLORREF color, int alpha)
{
    int sr=GetRValue(color), sg=GetGValue(color), sb=GetBValue(color);
    for (int y=y0; y<y1; y++)
    {
        BYTE* dp = p + ((size_t)y*stride + x0)*4;
        const BYTE* mp = mask + ((size_t)y*stride + x0)*4;
        for (int x=x0; x<x1; x++, dp+=4, mp+=4)
        {
            int sa=mp[2];
            if (sa<=0) continue;
            sa = sa*alpha/255;              // 整体透明度（渐变用）
            if (sa<=0) continue;
            int inv=255-sa, dA=dp[3];
            dp[2]=(BYTE)((sr*sa + dp[2]*inv)/255);
            dp[1]=(BYTE)((sg*sa + dp[1]*inv)/255);
            dp[0]=(BYTE)((sb*sa + dp[0]*inv)/255);
            dp[3]=(BYTE)(sa + dA*inv/255);
        }
    }
}

// ===== 播放器按钮用的形状填充（同样按预乘 BGRA 混合）=====
// 岛上原来只有文字，没有画过"面"。播放键要一个圆底 + 三角/双竖条，所以补三个填充原语。
static inline void BlendPx(BYTE* p, int stride, int W, int H, int x, int y, COLORREF c, int a)
{
    if (a <= 0 || x < 0 || y < 0 || x >= W || y >= H) return;
    BYTE* dp = p + ((size_t)y*stride + x)*4;
    int sr=GetRValue(c), sg=GetGValue(c), sb=GetBValue(c);
    int inv = 255 - a, dA = dp[3];
    dp[0]=(BYTE)((sb*a + dp[0]*inv)/255);
    dp[1]=(BYTE)((sg*a + dp[1]*inv)/255);
    dp[2]=(BYTE)((sr*a + dp[2]*inv)/255);
    dp[3]=(BYTE)(a + dA*inv/255);
}

static void FillDisc(BYTE* p, int stride, int W, int H, int cx, int cy, int r, COLORREF c, int a)
{
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx*dx + dy*dy <= r*r)
                BlendPx(p, stride, W, H, cx+dx, cy+dy, c, a);
}

// 抗锯齿的**实心椭圆**（整圆也用它）。半椭圆由 halfOnly 控制（只画 y ≤ cy 的上半）。
// 抗锯齿圆的逐像素 alpha 掩码缓存（2026-11-21）：
// 原来 FillEllipseAA 每像素一次 sqrt + double 运算，两个球每帧 ~4400 次，8G 老机上掉到 5~6 帧。
// 半径是整数、范围有限（6~64），把每种半径的掩码算一次缓存，之后每帧只查表混合。
struct EllipseMask { int rx, ry; std::vector<BYTE> a; };  // a[(dy+ry)*(2rx+1)+(dx+rx)]
static void FillEllipseAA(BYTE* p, int stride, int W, int H, int cx, int cy,
                          int rx, int ry, COLORREF c, int a, bool halfOnly)
{
    if (rx < 2 || ry < 2 || a <= 0) return;
    int w = 2 * rx + 1;
    // 缓存用 deque 存，push 不移动已有元素 → 指针稳定（vector 扩容会失效，踩过）
    static std::deque<EllipseMask> masks;
    const EllipseMask* found = NULL;
    for (const auto& m : masks) if (m.rx == rx && m.ry == ry) { found = &m; break; }
    if (!found)
    {
        EllipseMask m; m.rx = rx; m.ry = ry; m.a.assign((size_t)w * (2 * ry + 1), 0);
        int rr = (rx > ry) ? rx : ry;
        for (int dy = -ry; dy <= ry; dy++)
            for (int dx = -rx; dx <= rx; dx++)
            {
                double nx = (double)dx / (double)rx;
                double ny = (double)dy / (double)ry;
                double d = sqrt(nx * nx + ny * ny);
                double px = (d - 1.0) * (double)rr;
                double edge = 1.0 - px / 1.2;
                if (edge <= 0.0) continue;
                if (edge > 1.0) edge = 1.0;
                m.a[(size_t)(dy + ry) * w + (dx + rx)] = (BYTE)(edge * 255.0 + 0.5);
            }
        masks.push_back(std::move(m));
        found = &masks.back();
    }
    const BYTE* mask = found->a.data();
    int dy0 = halfOnly ? 0 : -ry;
    for (int dy = dy0; dy <= ry; dy++)
    {
        const BYTE* row = mask + (size_t)(dy + ry) * w;
        for (int dx = -rx; dx <= rx; dx++)
        {
            BYTE e = row[dx + rx];
            if (!e) continue;
            BlendPx(p, stride, W, H, cx + dx, cy - dy, c, (int)((long long)a * e / 255));
        }
    }
}

// 右向三角（播放）。size = 高；宽约 0.82 倍，视觉重心稍微往右挪一点才看着居中
static void FillPlayTri(BYTE* p, int stride, int W, int H, int cx, int cy, int size, COLORREF c, int a)
{
    int half = size / 2;
    if (half < 1) half = 1;
    int left = cx - size * 36 / 100;
    for (int i = -half; i <= half; i++)
    {
        int wv = (int)((double)size * 0.82 * (1.0 - (double)(i < 0 ? -i : i) / (double)(half + 1)));
        for (int x = 0; x < wv; x++)
            BlendPx(p, stride, W, H, left + x, cy + i, c, a);
    }
}

// 两条竖条（暂停）
static void FillPauseBars(BYTE* p, int stride, int W, int H, int cx, int cy, int size, COLORREF c, int a)
{
    int bw = size / 4;
    if (bw < 2) bw = 2;
    int gap = size / 4;
    int x0 = cx - (bw + gap / 2);
    for (int k = 0; k < 2; k++)
        for (int y = -size/2; y <= size/2; y++)
            for (int x = 0; x < bw; x++)
                BlendPx(p, stride, W, H, x0 + k*(bw+gap) + x, cy + y, c, a);
}

// ===== 专辑封面（Home.jpg）=====
// 用 OLE 的图片解码（不引 GDI+）：解码一次缩成 COVER_S×COVER_S 的预乘 BGRA 缓存起来，
// 之后每帧只是复制一段内存 —— 动画期间反复解码 JPEG 会明显掉帧。
// 封面主色（给小球用）：加载封面时算一次。
// 默认暖金 —— 没封面、或者封面太暗/太灰时用它。
COLORREF covMainColor = RGB(232, 196, 120);
COLORREF covAltColor  = RGB(240, 160, 110);

void CoverFree() { if (covPx) { free(covPx); covPx = NULL; } }

bool CoverLoad(const wchar_t* forcePath = NULL)   // NULL=找 exe 同目录的 Home.jpg
{
    CoverFree();
    wchar_t exe[MAX_PATH] = {0};
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return false;
    wchar_t* sl = wcsrchr(exe, L'\\');
    if (!sl) return false;
    sl[1] = 0;                                   // 只找 exe 同目录（和 Home.mp3 一个规矩）
    const wchar_t* cand[] = { L"Home.jpg", L"Home.jpeg", L"Home.png", L"home.jpg", L"封面.jpg" };
    Gdiplus::Bitmap* bm = NULL;
    wchar_t p[MAX_PATH] = {0};
    if (forcePath && GetFileAttributesW(forcePath) != INVALID_FILE_ATTRIBUTES)
    {
        Gdiplus::Bitmap* t = Gdiplus::Bitmap::FromFile(forcePath, FALSE);
        if (t && t->GetLastStatus() == Gdiplus::Ok) bm = t;
        else if (t) delete t;
    }
    for (int i = 0; i < 5 && !bm; i++)
    {
        swprintf_s(p, L"%ls%ls", exe, cand[i]);
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
        Gdiplus::Bitmap* t = Gdiplus::Bitmap::FromFile(p, FALSE);
        if (t && t->GetLastStatus() == Gdiplus::Ok) bm = t;
        else if (t) delete t;
    }
    if (!bm) return false;

    bool ok = false;
    UINT sw = bm->GetWidth(), sh = bm->GetHeight();
    if (sw && sh)
    {
        // 居中裁成正方形再缩放：封面多半不是正方形，直接拉伸会变形
        UINT side = (sw < sh) ? sw : sh;
        UINT sx = (sw - side) / 2;
        UINT sy = (sh - side) / 2;
        Gdiplus::Bitmap out(COVER_S, COVER_S, PixelFormat32bppPARGB);   // 预乘 ARGB，正好是我们要的 BGRA
        if (out.GetLastStatus() == Gdiplus::Ok)
        {
            Gdiplus::Graphics bigW(&out);
            bigW.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            if (bigW.DrawImage(bm, Gdiplus::Rect(0, 0, COVER_S, COVER_S),
                            (INT)sx, (INT)sy, (INT)side, (INT)side, Gdiplus::UnitPixel) == Gdiplus::Ok)
            {
                Gdiplus::Rect rc(0, 0, COVER_S, COVER_S);
                Gdiplus::BitmapData bd;
                if (out.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &bd) == Gdiplus::Ok)
                {
                    covPx = (BYTE*)malloc((size_t)COVER_S * COVER_S * 4);
                    if (covPx)
                    {
                        for (int y = 0; y < COVER_S; y++)
                            memcpy(covPx + (size_t)y * COVER_S * 4,
                                   (BYTE*)bd.Scan0 + (size_t)y * bd.Stride, (size_t)COVER_S * 4);

                        // ---- 顺便算封面主色（小球用）----
                        // 只统计"不透明、不太黑、不太白"的像素，免得黑边/白底把颜色拉灰
                        //（注意：这段**在 for 外面**，等整张图拷完再统计；之前的缩进看起来像在循环里，纯误导）
                        long sr = 0, sg = 0, sb = 0, cnt = 0;
                            for (int yy = 0; yy < COVER_S; yy++)
                                for (int xx = 0; xx < COVER_S; xx++)
                                {
                                    const BYTE* q = covPx + ((size_t)yy * COVER_S + xx) * 4;
                                    if (q[3] < 128) continue;
                                    int lum = (q[2] * 299 + q[1] * 587 + q[0] * 114) / 1000;
                                    if (lum < 28 || lum > 232) continue;
                                    sr += q[2]; sg += q[1]; sb += q[0]; cnt++;
                                }
                            if (cnt > 200)
                            {
                                int r = (int)(sr / cnt), bigW = (int)(sg / cnt), b = (int)(sb / cnt);
                                int mx = r > bigW ? (r > b ? r : b) : (bigW > b ? bigW : b);
                                if (mx >= 36)
                                {
                                    double kk = 205.0 / mx;          // 按比例提亮，色相不变
                                    r = (int)(r * kk); bigW = (int)(bigW * kk); b = (int)(b * kk);
                                    if (r > 255) r = 255;
                                    if (bigW > 255) bigW = 255;
                                    if (b > 255) b = 255;
                                    covMainColor = RGB(r, bigW, b);
                                    // 副色：主色反相再提亮 —— 暖棕会变成干净的蓝，对比够但不像"脏灰"
                                    int rr = 255 - r, gg = 255 - bigW, bb = 255 - b;
                                    int mn2 = rr < gg ? (rr < bb ? rr : bb) : (gg < bb ? gg : bb);
                                    if (mn2 < 120)                  // 太暗就整体抬起来
                                    {
                                        int up = 120 - mn2;
                                        rr += up; gg += up; bb += up;
                                        if (rr > 255) rr = 255;
                                        if (gg > 255) gg = 255;
                                        if (bb > 255) bb = 255;
                                    }
                                    covAltColor = RGB(rr, gg, bb);
                                }
                            }
                            ok = true;
                    }
                    out.UnlockBits(&bd);
                }
            }
        }
    }
    delete bm;
    if (!ok) CoverFree();
    return ok;
}

// 把封面画到岛上（缩放到 s×s，四角圆角，和岛的风格一致）
bool CoverBlit(BYTE* p, int stride, int W, int H, int x0, int y0, int s, int mul = 255)
{
    if (!covPx || s < 4 || mul <= 0) return false;
    int r = COVER_RAD * s / COVER_S;
    if (r > s / 2) r = s / 2;
    for (int y = 0; y < s; y++)
    {
        int py = y0 + y;
        if (py < 0 || py >= H) continue;
        int sy = y * COVER_S / s; if (sy >= COVER_S) sy = COVER_S - 1;
        for (int x = 0; x < s; x++)
        {
            int px = x0 + x;
            if (px < 0 || px >= W) continue;
            int cov = 255;
            if (r > 0)
            {
                int dx = 0, dy = 0;
                if      (x < r     && y < r    ) { dx = r - x;      dy = r - y; }
                else if (x >= s - r && y < r    ) { dx = x - (s-r) + 1; dy = r - y; }
                else if (x < r     && y >= s - r) { dx = r - x;      dy = y - (s-r) + 1; }
                else if (x >= s - r && y >= s - r) { dx = x - (s-r) + 1; dy = y - (s-r) + 1; }
                if (dx || dy)
                {
                    double d = sqrt((double)dx*dx + (double)dy*dy);
                    cov = (int)(255.0 * (r - d) / r);
                    if (cov < 0) cov = 0;
                    if (cov > 255) cov = 255;
                    if (cov == 0) continue;
                }
            }
            int sx = x * COVER_S / s; if (sx >= COVER_S) sx = COVER_S - 1;
            const BYTE* sp = covPx + ((size_t)sy * COVER_S + sx) * 4;
            BYTE* dp = p + ((size_t)py * stride + px) * 4;
            if (mul < 255) cov = cov * mul / 255;      // 过渡时整体淡入
            int inv = 255 - cov;
            dp[0] = (BYTE)((sp[0]*cov + dp[0]*inv) / 255);
            dp[1] = (BYTE)((sp[1]*cov + dp[1]*inv) / 255);
            dp[2] = (BYTE)((sp[2]*cov + dp[2]*inv) / 255);
            dp[3] = (BYTE)((255*cov   + dp[3]*inv) / 255);
        }
    }
    return true;
}

// ===== 隐私提示用的小图标（全自绘，和岛一样逐像素混合）=====
// 全部按"设计尺寸 34×34"来写，实际乘 s/34 —— 这样弹出动画里图标会跟着岛一起长大。
static void FillBoxPx(BYTE* p, int stride, int W, int H, int x0, int y0, int x1, int y1, COLORREF c, int a)
{
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            BlendPx(p, stride, W, H, x, y, c, a);
}

// 圆角矩形的"有符号距离"：<0 在里面、=0 在边上、>0 在外面。
// 有了它，"实心圆角矩形"和"圆角描边"就能共用一套代码。
static double RoundRectSD(double px, double py, double x0, double y0, double x1, double y1, double r)
{
    double dx = std::max(std::max(x0 + r - px, px - (x1 - r)), 0.0);
    double dy = std::max(std::max(y0 + r - py, py - (y1 - r)), 0.0);
    return sqrt(dx*dx + dy*dy) - r;
}
// th < 0 → 实心；th >= 0 → 只画厚度 th 的描边
static void FillRoundBoxPx(BYTE* p, int stride, int W, int H,
                           double x0, double y0, double x1, double y1, double r, double th,
                           COLORREF c, int a)
{
    for (int y = (int)floor(y0) - 1; y <= (int)ceil(y1) + 1; y++)
        for (int x = (int)floor(x0) - 1; x <= (int)ceil(x1) + 1; x++)
        {
            double d = RoundRectSD(x + 0.5, y + 0.5, x0, y0, x1, y1, r);
            if (d > 0.0) continue;
            if (th >= 0.0 && d < -th) continue;
            BlendPx(p, stride, W, H, x, y, c, a);
        }
}
// 圆环（rIn=0 就是实心圆）；halfBottom=1 只画下半圈 —— 话筒那个托架就是它
static void FillArcPx(BYTE* p, int stride, int W, int H,
                      double cx, double cy, double rOut, double rIn, int halfBottom,
                      COLORREF c, int a)
{
    for (int y = (int)(cy - rOut) - 1; y <= (int)(cy + rOut) + 1; y++)
        for (int x = (int)(cx - rOut) - 1; x <= (int)(cx + rOut) + 1; x++)
        {
            double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
            double d2 = dx*dx + dy*dy;
            if (d2 > rOut*rOut || d2 < rIn*rIn) continue;
            if (halfBottom && dy < 0) continue;
            BlendPx(p, stride, W, H, x, y, c, a);
        }
}

// ===== 统一控件圆角（G1，2026-11-24 用户：全部圆角 + 导航列连续曲率 + 三级菜单统一标准）=====
// 之前控件全是 GDI RoundRect：硬边锯齿，而且导航列干脆是矩形 FillRect。
// 现在统一走这个画笔：超椭圆角（|x|^n+|y|^n=1）——
//   n=2 = 普通圆角；n=4 = 连续曲率（曲率过渡平滑，iOS 图标那种"更顺"的弧）。
// 3×3 超采样抗锯齿，底色烘进出图，BitBlt 到控件 DC。r=h/2 且 n=2 就是标准胶囊。
// 复用一块缓存 DIB（只增不减），不在每次绘制时重建 GDI 对象。
static bool SqInside(double px, double py, double cx, double cy, double hw, double hh, double r, double n)
{
    double dx = fabs(px - cx) - hw, dy = fabs(py - cy) - hh;
    if (dx <= 0 && dy <= 0) return true;    // 核心区
    if (dx <= 0) return dy <= r;            // 竖直直边
    if (dy <= 0) return dx <= r;            // 水平直边
    if (dx >= r || dy >= r) return false;
    double ux = dx / r, uy = dy / r;
    if (n <= 4.01 && n >= 3.99) { double a = ux*ux, b = uy*uy; return a*a + b*b <= 1.0; }   // n=4：纯乘法，快
    return pow(ux, n) + pow(uy, n) <= 1.0;
}
static void DrawSquircleDC(HDC dc, RECT rc, double r, double n,
                           COLORREF bg, COLORREF fill, COLORREF bd, double bw)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w < 4 || h < 4) return;
    if (r > h * 0.5) r = h * 0.5;
    if (r > w * 0.5) r = w * 0.5;
    // 2026-11-25 性能修（A）：逐像素画太慢（课表页 55 个控件 × 3×3 采样 = 一次整页重绘好几百毫秒，
    // 学校那台更慢）。现在按"尺寸+曲率+三种颜色"缓存成品位图：同规格的控件只在第一次渲染，
    // 之后全是 BitBlt。缓存上限 128 条，超了整体清空重来（控件样式本来就十来种）。
    struct SqEnt { short w, h; unsigned short rq, nq; COLORREF bg, fill, bd; short bwq; HBITMAP bm; };
    static std::vector<SqEnt> sCache;
    static HDC sMem = NULL;
    if (!sMem) sMem = CreateCompatibleDC(dc);
    short rq = (short)(r * 4.0 + 0.5), nq = (short)(n * 4.0 + 0.5), bwq = (short)(bw * 4.0 + 0.5);
    HBITMAP bm = NULL;
    for (size_t ci = 0; ci < sCache.size(); ci++)
    {
        const SqEnt& e = sCache[ci];
        if (e.w == w && e.h == h && e.rq == rq && e.nq == nq && e.bg == bg && e.fill == fill && e.bd == bd && e.bwq == bwq)
        { bm = e.bm; break; }
    }
    if (!bm)
    {
        BITMAPINFO bi = {0};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = NULL;
        bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (!bm || !bits) { if (bm) DeleteObject(bm); return; }
        BYTE* p = (BYTE*)bits;
        double cx = w * 0.5, cy = h * 0.5, hw = w * 0.5 - r, hh = h * 0.5 - r;
        double rr_ = r, nn_ = n;
        double br = GetRValue(bg), bgc = GetGValue(bg), bb2 = GetBValue(bg);
        double fr = GetRValue(fill), fg = GetGValue(fill), fb = GetBValue(fill);
        double dr = GetRValue(bd), dg = GetGValue(bd), db = GetBValue(bd);
        double rin = rr_ - bw; if (rin < 0.6) rin = 0.6;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                int nf = 0, nb = 0;
                for (int sy = 0; sy < 3; sy++)
                    for (int sx = 0; sx < 3; sx++)
                    {
                        double px = x + (sx + 0.5) / 3.0, py = y + (sy + 0.5) / 3.0;
                        if (SqInside(px, py, cx, cy, hw, hh, rr_, nn_))
                        {
                            nf++;
                            if (SqInside(px, py, cx, cy, hw, hh, rin, nn_)) nb++;
                        }
                    }
                double fa = nf / 9.0, ba = nb / 9.0;
                double cr = br, cg = bgc, cb = bb2;
                if (fa > 0.0)
                {
                    double da = fa - ba;
                    cr = br * (1 - fa) + dr * da + fr * ba;
                    cg = bgc * (1 - fa) + dg * da + fg * ba;
                    cb = bb2 * (1 - fa) + db * da + fb * ba;
                }
                BYTE* q = p + ((size_t)y * w + x) * 4;
                q[0] = (BYTE)(cb + 0.5); q[1] = (BYTE)(cg + 0.5); q[2] = (BYTE)(cr + 0.5); q[3] = 255;
            }
        if (sCache.size() >= 128) { for (size_t ci = 0; ci < sCache.size(); ci++) DeleteObject(sCache[ci].bm); sCache.clear(); }
        SqEnt e; e.w = (short)w; e.h = (short)h; e.rq = rq; e.nq = nq;
        e.bg = bg; e.fill = fill; e.bd = bd; e.bwq = bwq; e.bm = bm;
        sCache.push_back(e);
    }
    HGDIOBJ old = SelectObject(sMem, bm);
    BitBlt(dc, rc.left, rc.top, w, h, sMem, 0, 0, SRCCOPY);
    SelectObject(sMem, old);
}

// 2026-11-28（bug2）：只画"圆角环 + 形状外的底色"，中间完全透明 —— 给输入框用。
// 原来这个框是实心填充，把 EDIT 的文字整个盖死了（点击时只能看到选区闪一下）。
// 32bpp 预乘 alpha + AlphaBlend。
static void DrawSquircleRingDC(HDC dc, RECT rc, double r, double n, COLORREF bg, COLORREF border, double bw)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w < 4 || h < 4) return;
    if (r > h * 0.5) r = h * 0.5;
    if (r > w * 0.5) r = w * 0.5;
    struct RingEnt { short w, h; unsigned short rq, nq, bwq; COLORREF bg, bd; HBITMAP bm; };
    static std::vector<RingEnt> sCache;
    static HDC sMem = NULL;
    if (!sMem) sMem = CreateCompatibleDC(dc);
    unsigned short rq = (unsigned short)(r * 4 + 0.5), nq = (unsigned short)(n * 4 + 0.5), bwq = (unsigned short)(bw * 4 + 0.5);
    HBITMAP bm = NULL;
    for (size_t i = 0; i < sCache.size(); i++)
    {
        const RingEnt& e = sCache[i];
        if (e.w == w && e.h == h && e.rq == rq && e.nq == nq && e.bwq == bwq && e.bg == bg && e.bd == border)
        { bm = e.bm; break; }
    }
    if (!bm)
    {
        BITMAPINFO bi = {0};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = NULL;
        bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (!bm || !bits) { if (bm) DeleteObject(bm); return; }
        BYTE* p = (BYTE*)bits;
        double cx = w * 0.5, cy = h * 0.5, hw = w * 0.5 - r, hh = h * 0.5 - r;
        double rin = r - bw; if (rin < 0.6) rin = 0.6;
        double br = GetRValue(bg), bgc = GetGValue(bg), bb2 = GetBValue(bg);
        double dr = GetRValue(border), dg = GetGValue(border), db = GetBValue(border);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                int nf = 0, nb = 0;
                for (int sy = 0; sy < 3; sy++)
                    for (int sx = 0; sx < 3; sx++)
                    {
                        double px = x + (sx + 0.5) / 3.0, py = y + (sy + 0.5) / 3.0;
                        if (SqInside(px, py, cx, cy, hw, hh, r, n))
                        {
                            nf++;
                            if (SqInside(px, py, cx, cy, hw, hh, rin, n)) nb++;
                        }
                    }
                double fa = nf / 9.0, ba = nb / 9.0;
                double da = fa - ba;                        // 环覆盖
                double aa = 1.0 - ba;                       // 最终 alpha（环+外圈不透明，内部透明）
                double cr = br * (1.0 - fa) + dr * da;      // 预乘色
                double cg = bgc * (1.0 - fa) + dg * da;
                double cb = bb2 * (1.0 - fa) + db * da;
                BYTE* q = p + ((size_t)y * w + x) * 4;
                q[0] = (BYTE)(cb + 0.5); q[1] = (BYTE)(cg + 0.5); q[2] = (BYTE)(cr + 0.5);
                q[3] = (BYTE)(aa * 255.0 + 0.5);
            }
        if (sCache.size() >= 128)
        {
            for (size_t i = 0; i < sCache.size(); i++) DeleteObject(sCache[i].bm);
            sCache.clear();
        }
        RingEnt e; e.w = (short)w; e.h = (short)h; e.rq = rq; e.nq = nq; e.bwq = bwq;
        e.bg = bg; e.bd = border; e.bm = bm;
        sCache.push_back(e);
    }
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HGDIOBJ old = SelectObject(sMem, bm);
    AlphaBlend(dc, rc.left, rc.top, w, h, sMem, 0, 0, w, h, bf);
    SelectObject(sMem, old);
}

// 麦克风：竖着的话筒头 + 下半圈托架 + 立柱 + 底座
static void DrawMicIcon(BYTE* p, int stride, int W, int H, int x0, int y0, int s, COLORREF c, int a)
{
    double u = (double)s / 34.0;
    if (u <= 0.0) return;
    auto MX = [&](double v) { return x0 + v * u; };
    auto MY = [&](double v) { return y0 + v * u; };
    FillRoundBoxPx(p, stride, W, H, MX(12.5), MY(3),   MX(21.5), MY(21),  4.5*u, -1.0, c, a);   // 话筒头
    FillArcPx(p, stride, W, H, MX(17), MY(20.5), 10.4*u, 8.1*u, 1, c, a);                       // 托架
    FillBoxPx(p, stride, W, H, (int)MX(15.9), (int)MY(30.0), (int)MX(18.1), (int)MY(31.8), c, a);  // 立柱
    FillBoxPx(p, stride, W, H, (int)MX(11.5), (int)MY(31.6), (int)MX(22.5), (int)MY(33.6), c, a);  // 底座
}

// 摄像头：顶部取景凸起 + 机身描边 + 镜头环
static void DrawCamIcon(BYTE* p, int stride, int W, int H, int x0, int y0, int s, COLORREF c, int a)
{
    double u = (double)s / 34.0;
    if (u <= 0.0) return;
    auto CX = [&](double v) { return x0 + v * u; };
    auto CY = [&](double v) { return y0 + v * u; };
    FillRoundBoxPx(p, stride, W, H, CX(9.5), CY(4),  CX(22.5), CY(12),  2.2*u, -1.0, c, a);     // 取景凸起
    FillRoundBoxPx(p, stride, W, H, CX(2),   CY(10), CX(32),   CY(29),  4.2*u, 2.2*u, c, a);    // 机身描边
    FillArcPx(p, stride, W, H, CX(17), CY(19.5), 6.6*u, 4.3*u, 0, c, a);                        // 镜头环
}

// 弹出（大岛/小岛共用）：从最小尺寸长到目标尺寸，果冻过冲
void PopTick(int tw, int th, int maxStep, int* step)
{
    float t = (float)(*step) / maxStep;
    if (t > 1.0f) t = 1.0f;
    I = t;
    islandW = (int)(ISLAND_MIN_WIDTH  + (tw - ISLAND_MIN_WIDTH ) * springW(t));
    islandH = (int)(ISLAND_MIN_HEIGHT + (th - ISLAND_MIN_HEIGHT) * springH(t));
    islandY = (int)(ISLAND_FINAL_Y * springY(t));
    islandX = (B - islandW) / 2;
    (*step)++;
}

// 让常驻小岛出现（大岛正在显示时不动 —— 大岛优先，等它走完自动变身）
void ShowMiniIsland()
{
    { FILE* f=fopen("D:/aab/cdlog.txt","a"); if(f){fprintf(f,"SHOWMINI mode=%d cd=%d\n",islandMode,(int)g_cdManual);fclose(f);} }
#ifdef B3_LOG
    { FILE* f = fopen("D:/aab/b3.log", "a"); if (f) { fprintf(f, "ShowMini in mode=%d cd=%d\n", islandMode, g_cdManual?1:0); fclose(f); } }
#endif
    if (g_examOn) return;           // 考试模式：课间小岛/倒计时一律不许弹
    SideMergeCancel();
    // ★ 小岛只有"课间倒计时"这一种用途。
    //   我 2026-10-27：以前那种"用小岛样式只显示时间"早就该删了 —— 那个形态已经全交给迷你岛。
    //   不在课间就不进这个形态，直接落回迷你岛，免得走出一条"仅时间的小岛"。
    LONGLONG t0 = 0;
    bool inBreak = BreakInfoActive(&t0);
    // 手动倒计时不看课间，结束时刻 rr 由调用方设好
    if (!inBreak && !g_cdManual) { ShowNotch(); return; }
    if (inBreak && !g_cdManual) rr = t0;      // 手动倒计时的 rr 由调用方设好，别覆盖
    pp = true;
    bb = true;
    hh = false;          // 常驻岛不显示消息，否则 tBig=!hh 会把它画成空壳
    // ⚠️ 2026-11-20：这里原来无条件 `skyT0 = NowMs()`，而且写在下面所有 return **之前**。
    //    结果每秒的倒计时兜底都会重新调用本函数 → 天空动画每秒从头重演 →
    //    小岛整段停留在"日出第一秒"的白天配色，星星一颗都看不到（实测截图：22:39 还是蓝天）。
    //    现在只在"真的从空屏弹出小岛"那一条路上才设起点。
    if (islandMode == MODE_TO_MINI || islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD)
    {
        SideShowTimeIfNeeded();      // 2026-11-29：已经在倒计时 → 副岛也得在（首弹/被清掉后补上）
        return;
    }
    if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_BIG_OUT || islandMode == MODE_TO_BIG || islandMode == MODE_HOLIDAY) return;   // 大岛优先：等它走完/收完/变身完再接小岛
    if (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD)              // 迷你岛正挂着 → 直接变身成小岛，别先收再弹
    {
        nt = false; ae = islandW; an = islandH; ao = islandY;
        gw = MINI_WIDTH; gh = MINI_HEIGHT; gy = ISLAND_FINAL_Y; gJ = 7;
        oo = 0; vv0 = 1.0f; vt = 1.0f; sf0 = 1.0f; sf1 = 0.0f;
        skyClear = false;                  // 接着迷你岛的天色，不从日出重演
        islandMode = MODE_TO_BIG;
        PrepareBackdropBeforeShow();
        SideShowTimeIfNeeded();            // 2026-11-29：倒计时旁边必须有实时时间副岛
        R = NowMs();
        return;
    }
    animStep = 0; vv = 1.0f;
    sf = 0.0f; sf0 = 0.0f; sf1 = 0.0f;    // 小岛也是普通圆角，别把迷你岛的形状因子漏进来
    skyT0 = NowMs();                      // 只有"从空屏弹出小岛"才从头演一遍
    skyClear = false;
    islandMode = MODE_MINI_IN;
    PrepareBackdropBeforeShow();
    SideShowTimeIfNeeded();                // 2026-11-29：倒计时旁边必须有实时时间副岛
    R = NowMs();
}

// ===== 副岛并回迷你岛（2026-11-30）=====
// 倒计时结束时，实时时间副岛不要原地淡掉；让它非线性地滑进迷你岛位置，末段淡出后交给真迷你岛。
static bool g_mgOn = false;

static int SideTimeSlot()
{
    for (int k = 0; k < 2; k++) if (SideAnim_Kind(k) == SA_TIME) return k;
    return -1;
}

static bool SideMergeToNotch(int ms)
{
    if (!ns || g_examOn) return false;
    int t = SideTimeSlot();
    if (t < 0) return false;
    for (int k = 0; k < 2; k++)
    {
        if (k == t) continue;
        int kk = SideAnim_Kind(k);
        if (kk == SA_NONE) continue;
        // 播放器副岛收走会把暂停键一起带走 —— 音乐别在后台裸响
        if (kk == SA_PLAYER && bgmPlay) BgmStop();
        SideAnim_HideSlot(k);
    }
    int x = (B - NOTCH_WIDTH) / 2;
    if (!SideAnim_MergeTo(t, x, NOTCH_Y, NOTCH_WIDTH, NOTCH_HEIGHT,
                          NOTCH_HEIGHT / 2, NOTCH_HEIGHT / 2, ms, RGB(34, 34, 38)))
        return false;
    if (islandMode == MODE_IDLE) SideAnim_MergeGo();
    g_mgOn = true;
    return true;
}

static void SideMergeCancel()
{
    if (!g_mgOn) return;
    g_mgOn = false;
    SideAnim_MergeAbort();
}

// 收掉常驻小岛（带收回动画）
void HideMiniIsland()
{
    bb = false;
    // 2026-11-30：有实时时间副岛就让它自己变成迷你岛，别先原地消失
    if (SideMergeToNotch(600))
    {
        if (islandMode == MODE_TO_MINI || islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD)
        {
            hintVisible = false; ww = 0; xx = false;
            islandMode = MODE_MINI_OUT; P = 0; R = NowMs();
        }
        return;
    }
    // 2026-11-24 修"倒计时结束后副岛没收回"：倒计时收起时副岛跟着一起收。
    // 倒计时一收，主岛要么缩回空屏、要么变身迷你岛（ns），两者都自带实时时间，
    // 副岛再挂着就是两个钟并排。长按停靠（G4）走 GestureTick 自己的路径，不经过这里。
    SideHide(-1);
    if (islandMode == MODE_TO_MINI || islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD)
    {
        hintVisible = false; ww = 0; xx = false;      // 提示立刻收掉，别在收回动画里残留
        if (ns)                              // 迷你岛开着 → 直接缩成迷你岛，别先收掉再弹出来
        {
            nt = false; ae = islandW; an = islandH; ao = islandY;
            gw = NOTCH_WIDTH; gh = NOTCH_HEIGHT; gy = NOTCH_Y; gJ = 12;
            // ⚠️ pp 必须清掉：不清的话"距上课倒计时"会一路带到迷你岛上
            //（我报的"带着 距上课还剩 0:0 回到迷你岛，再直接弹回去变成仅时间"）。
            // 清了之后 tMini 立刻为真 → 走"时间层"，迷你岛从变身一开始就显示时间。
            pp = false;
            oo = 0; vv0 = 1.0f; vt = 1.0f; sf0 = sf; sf1 = 0.0f;
            islandMode = MODE_TO_MINI;
        }
        else { islandMode = MODE_MINI_OUT; P = 0; }
        R = NowMs();
    }
}

// 迷你岛（刘海）的字号。
// 共用公式是 fs = refH*0.62，迷你岛 refH=48 只出 29px 的字 —— 摆在 150×48 的刘海里太秀气。
// 所以这里给它一个"等效高度"：先按高度取饱满，再量一次实际宽度往回缩，
// 保证"22:02"加上节日记号也绝不会顶出刘海（这就是适配）。
int NotchFontRef()
{
    int fs = (int)(NOTCH_HEIGHT * 0.95f);        // 高度上取饱满（原来共用 0.62 太保守）
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t t[32];
    swprintf_s(t, L"%02d:%02d", st.wHour, st.wMinute);
    const wchar_t* mk = HolidayMark();           // 中秋 ● / 国庆 ★ 也算进宽度里
    if (mk[0]) wcscat_s(t, mk);
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, GetCachedFont(fs, true));
    SIZE s = {0,0};
    GetTextExtentPoint32W(dc, t, (int)wcslen(t), &s);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    int lim = NOTCH_WIDTH - 24;                  // 左右各留 12 的呼吸空间
    if (s.cx > lim && s.cx > 0) fs = fs * lim / s.cx;
    if (fs < 16) fs = 16;
    int r = (int)(fs / 0.62f + 0.5f);            // 反推等效高度，喂给共用公式
    return r;
}

// 画一帧
// ===== 播放器音量能量（2026-10-18 加）=====
// MCI 播放拿不到 PCM 样本，所以用 WASAPI Loopback 抓"系统默认输出的回环"算 RMS。
// 局限：会混进别的应用的声音 —— 波纹只在放《回家》时显示，且用较重的平滑掩盖，可接受。
volatile LONG gAmpRaw = 0;        // 0..1000（RMS ×1000），原子写
volatile LONG gBpm    = 0;        // 估出来的 BPM（0=还没数清楚）
volatile LONG gBeat   = 0;        // 节拍脉冲：检测到一次起音就置 1000，主线程读完清零
volatile LONG gAmpRun = 0;        // 1=线程该干活了

// 从一段 32 位浮点/16 位整数交织样本里算 RMS（只取前两声道，够用）
static float RmsOf(const BYTE* data, UINT32 frames, const WAVEFORMATEX* wf)
{
    if (!data || !frames) return 0.0f;
    int nch = wf->nChannels > 2 ? 2 : wf->nChannels;
    if (nch < 1) return 0.0f;
    bool isFloat = (wf->wBitsPerSample == 32);
    double sum = 0; UINT32 cnt = 0;
    for (UINT32 i = 0; i < frames; i++)
    {
        // ⚠️ 2026-11-21：原来是 `c < ch` —— ch 是**全局画布高度**（播放器 124）！
        // 于是每个采样帧读 124 个声道（实际只有 2 个）→ 越界读 → 测试媒体时崩溃。
        // 律动球卡成 5 帧也是它：每帧算 62 倍的无用样本。改用局部 nch。
        for (int c = 0; c < nch; c++)
        {
            double v;
            if (isFloat)
            {
                const float* f = (const float*)data;
                v = f[i * wf->nChannels + c];
            }
            else
            {
                const short* q = (const short*)data;
                v = q[i * wf->nChannels + c] / 32768.0;
            }
            sum += v * v; cnt++;
        }
    }
    return cnt ? (float)sqrt(sum / cnt) : 0.0f;
}

DWORD WINAPI AmpThreadProc(LPVOID)
{
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = NULL;
    IMMDevice* dev = NULL;
    IAudioClient* ac = NULL;
    IAudioCaptureClient* cc = NULL;
    WAVEFORMATEX* wf = NULL;
    float smooth = 0.0f;
    while (gAmpRun)
    {
        // 没在放（或暂停）就歇着，省电也让画面能落回去
        if (!bgmPlay || bgmPause)
        {
            InterlockedExchange(&gAmpRaw, 0);
            smooth = 0.0f;
            Sleep(120);
            continue;
        }
        if (!cc)
        {   // 每次重新拿一遍默认设备（我可能切了声卡）
            if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                        __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en)
            { Sleep(2000); continue; }
            if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev)
            { en->Release(); en = NULL; Sleep(2000); continue; }
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&ac)) || !ac)
            { dev->Release(); dev = NULL; en->Release(); en = NULL; Sleep(2000); continue; }
            if (FAILED(ac->GetMixFormat(&wf)) || !wf)
            { ac->Release(); ac = NULL; dev->Release(); dev = NULL; en->Release(); en = NULL; Sleep(2000); continue; }
            // 回环：REFERENCE_TIME 10000000 = 1 秒缓冲
            if (FAILED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                      10000000, 0, wf, NULL)) ||
                FAILED(ac->GetService(__uuidof(IAudioCaptureClient), (void**)&cc)) || !cc)
            { CoTaskMemFree(wf); wf = NULL; ac->Release(); ac = NULL;
              dev->Release(); dev = NULL; en->Release(); en = NULL; Sleep(2000); continue; }
            ac->Start();
        }
        Sleep(16);
        UINT32 pkt = 0;
        if (FAILED(cc->GetNextPacketSize(&pkt))) { cc->Release(); cc = NULL; ac->Stop();
            ac->Release(); ac = NULL; dev->Release(); dev = NULL; en->Release(); en = NULL; continue; }
        float rms = 0.0f;
        while (pkt > 0)
        {
            BYTE* data = NULL; UINT32 frames = 0; DWORD flags = 0;
            if (FAILED(cc->GetBuffer(&data, &frames, &flags, NULL, NULL))) break;
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) rms = RmsOf(data, frames, wf);
            cc->ReleaseBuffer(frames);
            if (FAILED(cc->GetNextPacketSize(&pkt))) break;
        }
        // RMS 一般 0.01~0.25，放大到 0..1 够用；削顶交给绘制端
        float v = rms * 5.5f;
        if (v > 1.0f) v = 1.0f;
        smooth = smooth * 0.7f + v * 0.3f;     // 线程内先粗平滑一次，绘制端再细平滑
        InterlockedExchange(&gAmpRaw, (LONG)(smooth * 1000.0f));

        // ---- 起音检测 → BPM ----
        // 没上 FFT：用"能量包络突然抬起"当一次击打。鼓点够用，柔歌大概率数不出来，
        // 那就一直 gBpm=0，绘制端自然退回纯 RMS 呼吸。
        static float envFast = 0.0f, envSlow = 0.0f;
        static LONGLONG lastOnset = 0;
        static double gaps[8] = {0};
        static int gapN = 0, gapI = 0;
        envFast = envFast * 0.55f + smooth * 0.45f;
        envSlow = envSlow * 0.985f + smooth * 0.015f;
        LONGLONG nowm = NowMs();
        if (envFast > envSlow * 1.55f && envFast > 0.05f && (lastOnset == 0 || nowm - lastOnset > 200))
        {
            if (lastOnset)                       // 跳过第一次（没有前一个间隔）
            {
                gaps[gapI] = (double)(nowm - lastOnset);
                gapI = (gapI + 1) % 8;
                if (gapN < 8) gapN++;
            }
            lastOnset = nowm;
            InterlockedExchange(&gBeat, 1000);   // 给绘制端的节拍脉冲
            if (gapN >= 4)
            {
                double tmp[8];
                for (int i2 = 0; i2 < gapN; i2++) tmp[i2] = gaps[i2];
                for (int a2 = 1; a2 < gapN; a2++)    // 小数组插入排序，求中位数
                {
                    double key = tmp[a2]; int b2 = a2 - 1;
                    while (b2 >= 0 && tmp[b2] > key) { tmp[b2 + 1] = tmp[b2]; b2--; }
                    tmp[b2 + 1] = key;
                }
                double med = tmp[gapN / 2];
                if (med > 200.0)
                {
                    int bpm = (int)(60000.0 / med + 0.5);
                    if (bpm >= 50 && bpm <= 200) InterlockedExchange(&gBpm, bpm);
                }
            }
        }
    }
    if (cc) cc->Release();
    if (ac) { ac->Stop(); ac->Release(); }
    if (wf) CoTaskMemFree(wf);
    if (dev) dev->Release();
    if (en) en->Release();
    CoUninitialize();
    return 0;
}
void StartAmp()
{
    if (InterlockedCompareExchange(&gAmpRun, 1, 0) != 0) return;   // 已在跑
    CreateThread(NULL, 0, AmpThreadProc, NULL, 0, NULL);
}

// ===== 天气（2026-10-16 加）=====
// 用 Open-Meteo 的免费接口取当前天气（不要 key），坐标就是学校那一组。
// 联规则（重要）：**后台线程 + 3~4 秒超时 + 失败静默**。拿不到就按"晴"画，
// 绝不阻塞、绝不影响弹岛 —— 学校网络连不出去也不能让程序变得不可用。
// 结果缓存进注册表（WxKind/WxTime），半小时才刷新一次；失败 5 分钟后再试。
// `WxForce` 是调试/手选用的一次性覆盖值（0=自动 1=晴 2=多云 3=阴 4=雾 5=雨 6=雪）。
int      wxKind = 0;                     // 0=晴 1=多云 2=阴 3=雾 4=雨 5=雪
int      wxForce = 0;                    // 调试覆盖：非 0 就固定用这一种，不联网
// 2026-11-23 测试中心：运行时强制"白天进度"（否则只能等真实时间）。-999=不覆盖。
// 0=日出 0.25=上午 0.5=正午 0.75=下午 1=日落 1.2=夜幕 -0.2=黎明前
double   g_tauForce = -999.0;
const int WX_REFRESH_MS = 30 * 60 * 1000;
LONGLONG wxNextTry = 0;
bool     wxStarted = false;

// WMO 天气代码收敛成画得出来的几种
static int WmoToKind(int code)
{
    if (code <= 1) return 0;                                        // 晴 / 大致晴
    if (code == 2) return 1;                                        // 多云
    if (code == 3) return 2;                                        // 阴
    if (code == 45 || code == 48) return 3;                         // 雾
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) return 4;  // 毛毛雨~大雨 / 阵雨
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return 5;    // 雪
    if (code >= 95) return 4;                                       // 雷阵雨
    return 0;
}

// 从 JSON 里抠 "sunrise":"...T06:17" 这种值（实现在后面，先声明）
static bool ParseHM(const std::string& body, const char* key, int* out);

// 取一次天气。成功返回 true。整个函数最多耗几秒，且只在后台线程里跑。
static bool WxFetch(int* outKind)
{
    HINTERNET hS = WinHttpOpen(L"mobile-classbell/1.3", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hS) return false;
    WinHttpSetTimeouts(hS, 4000, 4000, 4000, 4000);
    bool ok = false;
    HINTERNET hC = WinHttpConnect(hS, L"api.open-meteo.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (hC)
    {
        HINTERNET hR = WinHttpOpenRequest(hC, L"GET",
            // 顺手把当天的日出日落一起取回来（必须带 timezone，否则给的是 UTC）
            L"/v1/forecast?latitude=36.81&longitude=118.06&current=weather_code"
            L"&daily=sunrise,sunset&timezone=Asia%2FShanghai&forecast_days=1",
            NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (hR)
        {
            if (WinHttpSendRequest(hR, WINHTTP_NO_ADDITIONAL_HEADERS, 0, NULL, 0, 0, 0)
                && WinHttpReceiveResponse(hR, NULL))
            {
                DWORD sc = 0, sz = sizeof(sc);
                WinHttpQueryHeaders(hR, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &sc, &sz, WINHTTP_NO_HEADER_INDEX);
                if (sc == 200)
                {
                    std::string body;
                    DWORD got = 0; char buf[1024];
                    while (WinHttpReadData(hR, buf, sizeof(buf), &got) && got > 0)
                    {
                        body.append(buf, got);
                        if (body.size() > 8192) break;
                    }
                    // ⚠️ 不能直接 find 第一个 "weather_code": ——
                    // API 的 "current_units" 里也有一个 "weather_code":"wmo code"（字符串），
                    // 先命中它就解析不出数字，整个函数判失败（天气/日出日落全拿不到，踩过）。
                    // 这里逐个往后找，取**后面跟数字**的那个。
                    size_t sp = 0, p = std::string::npos;
                    while ((sp = body.find("\"weather_code\":", sp)) != std::string::npos)
                    {
                        size_t q = sp + 15;
                        while (q < body.size() && (body[q] == ' ' || body[q] == '\t')) q++;
                        if (q < body.size() && body[q] >= '0' && body[q] <= '9') { p = q; break; }
                        sp += 15;
                    }
                    if (p != std::string::npos)
                    {
                        int v = 0, cnv = 0;
                        while (p < body.size() && body[p] >= '0' && body[p] <= '9')
                        { v = v * 10 + (body[p] - '0'); p++; cnv++; }
                        if (cnv > 0) { *outKind = WmoToKind(v); ok = true; }
                    }
                    // 日出日落能拿到就顺手更新缓存（拿不全也不影响天气本身）
                    {
                        int r0 = 0, s0 = 0;
                        // 用 "sunrise":[ 定位（daily 数组里是方括号，daily_units 里是字符串 iso8601，不会撞）
                        if (ParseHM(body, "\"sunrise\":[", &r0) && ParseHM(body, "\"sunset\":[", &s0)
                            && s0 > r0 && s0 - r0 > 240)
                        {
                            sunRiseMin = r0; sunSetMin = s0;
                            SYSTEMTIME st2; GetLocalTime(&st2);
                            sunDay = st2.wYear * 10000 + st2.wMonth * 100 + st2.wDay;
                        }
                    }
                }
            }
            WinHttpCloseHandle(hR);
        }
        WinHttpCloseHandle(hC);
    }
    WinHttpCloseHandle(hS);
    return ok;
}

// 从 JSON 里抠出 "sunrise":["2026-10-18T06:17"] 这种值，返回当天分钟数
static bool ParseHM(const std::string& body, const char* key, int* out)
{
    // 逐个往后找：daily_units 里那个 "sunrise":"iso8601" 不是时间，
    // 只有后面跟着 "2026-10-18T06:17" 的才算（看 'T' 之后是否是两位数字）。
    size_t p = 0, tp = std::string::npos;
    while ((p = body.find(key, p)) != std::string::npos)
    {
        size_t t2 = body.find('T', p);
        if (t2 != std::string::npos && t2 + 6 <= body.size()
            && body[t2+1] >= '0' && body[t2+1] <= '9' && body[t2+2] >= '0' && body[t2+2] <= '9'
            && body[t2+4] >= '0' && body[t2+4] <= '9' && body[t2+5] >= '0' && body[t2+5] <= '9')
        { tp = t2; break; }
        p += strlen(key);
    }
    if (tp == std::string::npos) return false;
    char a = body[tp + 1], b = body[tp + 2], c = body[tp + 4], d = body[tp + 5];
    if (a < '0' || a > '9' || b < '0' || b > '9' || c < '0' || c > '9' || d < '0' || d > '9')
        return false;
    int hh = (a - '0') * 10 + (b - '0'), mm = (c - '0') * 10 + (d - '0');
    if (hh > 23 || mm > 59) return false;
    *out = hh * 60 + mm;
    return true;
}

void SaveWxCfg()
{
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD v = (DWORD)wxKind;
        RegSetValueEx(hKey, L"WxKind", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        DWORD t = (DWORD)(NowMs() / 1000);
        RegSetValueEx(hKey, L"WxTime", 0, REG_DWORD, (LPBYTE)&t, sizeof(t));
        // 日出日落一起缓存（按天），SkyToday() 优先用这个
        if (sunDay && sunRiseMin >= 0 && sunSetMin > sunRiseMin)
        {
            DWORD r2 = (DWORD)sunRiseMin, s2 = (DWORD)sunSetMin, d2 = (DWORD)sunDay;
            RegSetValueEx(hKey, L"SunRise", 0, REG_DWORD, (LPBYTE)&r2, sizeof(r2));
            RegSetValueEx(hKey, L"SunSet",  0, REG_DWORD, (LPBYTE)&s2, sizeof(s2));
            RegSetValueEx(hKey, L"SunDay",  0, REG_DWORD, (LPBYTE)&d2, sizeof(d2));
        }
        RegCloseKey(hKey);
    }
}

void LoadWxCfg()
{
    HKEY hKey;
    DWORD v = 0, sz = sizeof(v), t = 0;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        if (RegQueryValueEx(hKey, L"WxKind", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) wxKind = (int)v;
        sz = sizeof(t);
        if (RegQueryValueEx(hKey, L"WxForce", NULL, NULL, (LPBYTE)&t, &sz) == ERROR_SUCCESS) wxForce = (int)t;
        sz = sizeof(t);
        if (RegQueryValueEx(hKey, L"WxTime", NULL, NULL, (LPBYTE)&t, &sz) == ERROR_SUCCESS)
            wxNextTry = (LONGLONG)t * 1000 + WX_REFRESH_MS;
        RegCloseKey(hKey);
    }
    if (wxKind < 0 || wxKind > 5) wxKind = 0;
    if (wxForce < 0 || wxForce > 6) wxForce = 0;
    if (wxForce > 0) wxKind = wxForce - 1;   // 启动就按强制值画，不用等后台线程那一轮
}

// 后台刷新线程：半小时一次；失败 5 分钟后再来。WxForce 非 0 时完全不联网。
void SaveSkyCfg();   // 实现在后面：取到日出日落后顺手存一下

DWORD WINAPI WxThreadProc(LPVOID)
{
    while (true)
    {
        if (g_examOn) { Sleep(3000); continue; }   // 考试模式：不联网、不取天气
        // ⚠️ **不管有没有 WxForce 都要联网**：WxForce 只是手动指定天气种类，
        // 日出日落照样得从网络拿（实测本地简化公式差 7~8 分钟）。
        // 之前写成 force 就直接 continue，结果 force 一开就再也不联网了（踩过）。
        int k = 0;
        if (WxFetch(&k))
        {
            // 2026-11-14 修：以前这里只写了"force 时不覆盖"，却没有任何地方把 force 应用给 wxKind，
            // 于是 WxForce 从头到尾是个死开关（设了也还是真实天气）。现在真的按强制值画。
            wxKind = wxForce ? (wxForce - 1) : k;
            SaveWxCfg();                 // 天气缓存
            SaveSkyCfg();                // 日出日落缓存在 SkyCfg 里（这条链路实测能写，别只依赖 Wx）
            wxNextTry = NowMs() + WX_REFRESH_MS;
        }
        else wxNextTry = NowMs() + 5 * 60 * 1000;
        while (NowMs() < wxNextTry) Sleep(3000);
    }
    return 0;
}
void StartWxThread()
{
    if (wxStarted) return;
    wxStarted = true;
    CreateThread(NULL, 0, WxThreadProc, NULL, 0, NULL);   // 不 Join：失败也不影响主线程
}

// ===== 天空背景（2026-10-16 加）=====
// 弹出大岛时底板不再是纯色，而是一块"天空"：颜色由**太阳高度角**决定（不是按钟点硬切），
// 弹出时再用一段连续动画把"日出 → 现在"演一遍，太阳从左慢慢走到当前所在的位置。
//
// 太阳位置全部本地算：日期 + 经纬度 → 今天的日出/日落/正午高度、任意时刻的太阳高度。
// **故意不联网**：经纬度本来就是我们自己写死的，联网拿同一个坐标去问，结果只会一样准，
// 却要给一个"自安装 + 写开机启动项"的程序再加一条联网特征 —— 那正是安全软件最爱的组合，
// 之前已经为 Defender 误报专门删过一次全局钩子了，不想再往回加。
const double SKY_LAT   = 36.81;      // 纬度：淄博经济开发区实验学校（铁山学校）
const double SKY_LON   = 118.06;     // 经度
// 「日出 → 现在」演一遍固定 2.5 秒 —— 不管太阳要跨多远（清晨一小段、傍晚一整天），
// 到终点都是这个时长，速度是**前快后慢**。
// （先做过 1 秒，我反馈"太快了，一闪就过去，看着像没有动画"，2026-10-16 改成 2.5 秒）
const int    SKY_ANIM_MS = 2500;
const double SKY_PI    = 3.14159265358979323846;


// 一年里的第几天
static int DoyOf(int y, int mo, int d)
{
    static const int acc[12] = {0,31,59,90,120,151,181,212,243,273,304,334};
    if (mo < 1) mo = 1; if (mo > 12) mo = 12;
    int doy = acc[mo-1] + d;
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (leap && mo > 2) doy++;
    return doy;
}
// 太阳赤纬（度）：一年在 ±23.44 之间来回
static double SunDecl(int doy) { return 23.44 * sin(2.0 * SKY_PI * (doy - 81) / 365.0); }
// 时差（分钟）：真太阳时和平太阳时的差，不修正的话日出能差一刻钟
static double EqTime(int doy)
{
    double b = 2.0 * SKY_PI * (doy - 81) / 364.0;
    return 9.87 * sin(2*b) - 7.53 * cos(b) - 1.5 * sin(b);
}
// 今天的日出/日落（本地钟点，单位分钟）
struct SkyDay { double rise, set, altm; bool ok; };
static SkyDay SkyToday()
{
    SkyDay d = { 0, 0, 0, false };
    SYSTEMTIME st; GetLocalTime(&st);
    int doy = DoyOf(st.wYear, st.wMonth, st.wDay);
    double decDeg = SunDecl(doy);
    d.altm = 90.0 - fabs(SKY_LAT - decDeg);                 // 正午太阳高度角
    double dec = decDeg * SKY_PI / 180.0;
    // **优先用联网取到的真实时间**（当天有效）；没有就退回本地算法。
    // 实测本地简化公式 2026-10-18 算 06:25/17:20，实际 06:17/17:27 —— 差 7~8 分钟，不能一直靠它。
    int ymd = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    if (sunDay == ymd && sunRiseMin >= 0 && sunSetMin > sunRiseMin + 240)
    {
        d.rise = sunRiseMin; d.set = sunSetMin; d.ok = true;
        return d;
    }
    double cosW = -tan(SKY_LAT * SKY_PI / 180.0) * tan(dec);
    if (cosW >= 1.0 || cosW <= -1.0) return d;              // 极昼/极夜：按"没有日出日落"处理
    double wDeg = acos(cosW) * 180.0 / SKY_PI;              // 时角
    TIME_ZONE_INFORMATION tz; DWORD r = GetTimeZoneInformation(&tz);
    int bias = (int)tz.Bias + (int)(r == TIME_ZONE_ID_DAYLIGHT ? tz.DaylightBias : tz.StandardBias);
    double tzHours = -(double)bias / 60.0;                  // 东八区 = +8
    // ⚠️ 时差是**减**不是加：EoT>0 表示"日晷比钟快"，那真太阳正午就比 12:00 更早。
    // 写成加号的话日出日落会整体晚 2×EoT（十月下旬能差近半小时 —— 踩过）。
    double noon = 720.0 - 4.0 * (SKY_LON - 15.0 * tzHours) - EqTime(doy);
    d.rise = noon - wDeg * 4.0;
    d.set  = noon + wDeg * 4.0;
    d.ok   = true;
    return d;
}

// 色标表：按太阳高度角（度）插值出 天顶色 / 地平线色 / 霞光色。
// 档位故意给密一点 —— 晨昏那一段（+4° ~ -18°）颜色变得最快，给少了就是"咔哧一下换色"。
struct SkyKey { double alt; int zr,zg,zb, hr,hg,hb, gr,gg,gb; };
static const SkyKey SKY_KEYS[] = {
    {  45.0,   52,108,196,   138,186,232,   255,236,196 },   // 正午
    {  25.0,   68,128,206,   168,206,238,   255,232,190 },
    {  12.0,   92,146,208,   212,206,196,   255,214,164 },
    {   4.0,   96,124,180,   244,192,140,   255,190,120 },   // 金色时刻
    {  -1.0,   80, 92,148,   246,156, 98,   255,150, 80 },   // 日落
    {  -6.0,   58, 64,116,   206,112, 88,   255,104, 62 },   // 民用蒙影
    { -12.0,   34, 38, 78,   112, 78, 98,   180, 70, 74 },   // 航海蒙影
    { -18.0,   16, 20, 44,    50, 50, 80,    70, 50, 74 },   // 天文蒙影
    { -30.0,    8, 10, 26,    22, 26, 46,    30, 30, 50 },   // 深夜
};
static const int SKY_NKEY = (int)(sizeof(SKY_KEYS)/sizeof(SKY_KEYS[0]));

// ⚠️ 三个出参（天顶/地平线/霞光）**每一次都要写满**。之前"超出首尾档"那条分支只抄了天顶色，
// 地平线色留成栈上的垃圾值 —— 正午（alt≥45°）和深夜（alt≤-30°）两头的天空就花了（踩过）。
static void SkyPalette(double alt, int* zc, int* hc, int* gc)
{
    auto put = [](int* dst, int cr, int cg2, int cb) { dst[0] = cr; dst[1] = cg2; dst[2] = cb; };

    if (alt >= SKY_KEYS[0].alt)
    {
        const SkyKey& k = SKY_KEYS[0];
        put(zc, k.zr, k.zg, k.zb); put(hc, k.hr, k.hg, k.hb); put(gc, k.gr, k.gg, k.gb);
        return;
    }
    if (alt <= SKY_KEYS[SKY_NKEY-1].alt)
    {
        const SkyKey& k = SKY_KEYS[SKY_NKEY-1];
        put(zc, k.zr, k.zg, k.zb); put(hc, k.hr, k.hg, k.hb); put(gc, k.gr, k.gg, k.gb);
        return;
    }
    for (int i = 0; i + 1 < SKY_NKEY; i++)
    {
        const SkyKey& a = SKY_KEYS[i];
        const SkyKey& b = SKY_KEYS[i+1];
        if (alt <= a.alt && alt >= b.alt)
        {
            double t = (a.alt - alt) / (a.alt - b.alt);
            auto lerp = [t](int x, int y) { return (int)(x + (y - x) * t + 0.5); };
            put(zc, lerp(a.zr,b.zr), lerp(a.zg,b.zg), lerp(a.zb,b.zb));
            put(hc, lerp(a.hr,b.hr), lerp(a.hg,b.hg), lerp(a.hb,b.hb));
            put(gc, lerp(a.gr,b.gr), lerp(a.gg,b.gg), lerp(a.gb,b.gb));
            return;
        }
    }
    const SkyKey& k = SKY_KEYS[SKY_NKEY/2];
    put(zc, k.zr, k.zg, k.zb); put(hc, k.hr, k.hg, k.hb); put(gc, k.gr, k.gg, k.gb);
}

// 天空这一帧的状态：全部在 SkyBegin 里一次算好，后面逐像素只做查表和几次加法
struct SkyState
{
    bool  on;
    int   w, h;
    int   rowR[260], rowG[260], rowB[260];   // 每一行（按 0..h-1 采样成 SKY_ROWS 行）的渐变底色
    double sx, sy, sr, sglow;                // 太阳中心 / 半径 / 光晕半径
    int   sunR, sunG, sunB, glowR, glowG, glowB;
    int   moonX, moonY, moonR, moonPhase;    // 月亮（<3 = 不画）
    int   moonA;                             // 月亮亮度 0..255 —— 要渐渐亮起来，不能硬蹦出来
    int   starA;                             // 星星透明度 0..255
    int   nStar;                             // 这一帧画几颗星（按岛面积定：迷你岛别铺满）
    short starX[40], starY[40];              // 星星位置（一帧算一次，逐像素只查表）
    int   cx;                                // 天空带子的中心（= 岛的中心，屏幕 x）
    // 天空是**固定**的一块带子：纵向按屏幕 y 铺 80 像素高（大岛那一档），
    // 横向以岛中心为基准铺 640 宽。岛只是这扇窗，形状变、背景不动。
    double veil;                             // 夜幕"从顶上落下来"的进度：0=还没有 1.4=整片都黑了
    int    wx;                               // 天气：0=晴 1=多云 2=阴 3=雾 4=雨 5=雪
    double grayK;                            // 灰化程度（阴天/雾）
    double fogK;                             // 雾的浓度
    double sunVis;                           // 太阳/月亮的可见度（阴雨雾会被挡住）
    bool   rainy;                            // 这一帧有没有"会动的东西"（雨雪/星星）→ 决定要不要持续重绘
    int    nDrop;                            // 雨/雪粒子数
    short  dropX[48], dropY[48], dropL[48];
    double cloudAmp;                         // 云的浓度（夜里几乎没有云）
    double cloudPhase;
    // ---- 收回段（小岛→大岛、且选了重播时才有）----
    // 夜色从下往上被收走：v>wipe 的地方露出"日出色"，v<wipe 保持夜色。
    int    row2R[260], row2G[260], row2B[260];   // 第二套：日出、无天气
    double blendP;                               // 0=夜色 1=日出色（整块渐变，不逐行）
    double decoA;                                // 日/月/星/雨雪的可见度 1=正常 0=全收走
    bool   noSun;                                // 收回段不画太阳（避免"右边沉一下又从左边升起"）
    double sunA;                                 // 太阳亮度 0~1（正常段开头淡入，避免"啪"地出现）
    double glowA;                                // 光晕的"太阳在地平线以上"系数（落山后归零）
    short  starDly[40], starPer[40];             // 每颗星各自的亮起延迟 / 闪烁周期（随手绘制的"凌乱感"）
};
static SkyState sky;

// ===== 夜空星表（2026-11-20 重做）=====
// 以前是"每次弹出用 skyT0 当种子重掷"——所以每次看到的位置都不一样，用户说像纯随机；
// 而且是纯随机撒点，没有间距约束，2×2 芯 + 光晕必然叠成一块。现在改成：
//   ① 按**天**生成一张 10×4 的抖动网格星座（同一天反复弹出，位置一模一样）；
//   ② 一格最多一颗、格内只留 25%~75% 的偏移 → 天生不重叠、也不聚堆；
//   ③ 40 个格子先洗牌，前 N 颗（N≈7~30）散落全岛，不会挤在左上角。
static unsigned starDayKey = 0;          // 当前星座是哪天生成的（yyyymmdd）
static float    starNX[40], starNY[40];  // 归一化的星座坐标 0..1
static short    starDlyN[40], starPerN[40];
// 2026-11-21：星星改为"每次闪烁换位置"的伪随机状态机
// 每颗星：nowX/nowY = 当前归一化位置；phase = 亮起/停留/淡出；t0 = 本阶段起点；seed = 自己的随机种子
struct StarMotion { float x, y; int phase; LONGLONG t0; unsigned seed; };
static StarMotion starM[40];
static bool starMotionInit = false;
static unsigned starRng = 0;             // 全局 LCG（换位置时推进）
static unsigned NextRand()
{
    starRng = starRng * 1664525u + 1013904223u;
    return starRng;
}

static inline unsigned HashU(unsigned x)  // splitmix 风格散列：同一输入永远同一颗星
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

#define SKY_ROWS 240

// 把"太阳高度角"换算成画面里的观感强度：越高越亮，落到地平线以下就只剩霞光
// 天气强度（1=全在 0=收干净）—— SkyBuild 里要用，实现在后面，先声明
static double SkyWxMul();

static void SkyBuild(SkyState& s, int ox, int oy, int w, int h, double alt, double tau)
{
    s.w = w; s.h = h;
    s.cx = ox + w / 2;                       // 天空带子跟着岛的中心走（岛是居中的，所以带子不动）
    int zc[3], hc[3], gc[3];
    SkyPalette(alt, zc, hc, gc);

    // 冷暖偏置：太阳越低，整块越往霞光色靠
    double warm = 1.0 - std::min(1.0, std::max(0.0, (alt - (-8.0)) / 45.0));   // 0=正午 1=入夜
    (void)warm;

    // ---- 天气对配色的影响 ----
    s.wx    = wxKind;
    double wxk = SkyWxMul();          // 1=天气全在，0=收干净（收回段里会从 1 掉到 0）
    s.grayK = ((wxKind == 0) ? 0.00 : (wxKind == 1) ? 0.05 : (wxKind == 2) ? 0.55
            : (wxKind == 3) ? 0.75 : (wxKind == 4) ? 0.60 : (wxKind == 5) ? 0.45 : 0.0) * wxk;
    s.fogK  = ((wxKind == 3) ? 0.90 : (wxKind == 4) ? 0.20 : (wxKind == 5) ? 0.24 : 0.0) * wxk;
    s.sunVis = 1.0 - ((wxKind == 2) ? 0.75 : (wxKind == 3) ? 0.95 :
                      (wxKind == 4) ? 0.80 : (wxKind == 5) ? 0.70 : (wxKind == 1) ? 0.25 : 0.0) * wxk;

    // 行渐变色算一套：天顶→地平线插值 + 霞光带 + 天气灰化/起雾
    auto rows = [](const int* z, const int* hz, const int* bigW, double gray, double fog,
                   int* oR, int* oG, int* oB)
    {
        for (int i = 0; i < SKY_ROWS; i++)
        {
            double v = (double)i / (SKY_ROWS - 1);    // 0=天顶 1=地平线
            double k = pow(v, 0.72);                  // 地平线那一侧色变快一点，更像真天空
            int R = (int)(z[0] + (hz[0] - z[0]) * k);
            int chanG = (int)(z[1] + (hz[1] - z[1]) * k);
            int B = (int)(z[2] + (hz[2] - z[2]) * k);
            // 地平线附近压一条霞光带
            double gl = exp(-(v - 0.97) * (v - 0.97) * 340.0);
            R = (int)(R + (bigW[0] - R) * gl * 0.55);
            chanG = (int)(chanG + (bigW[1] - chanG) * gl * 0.55);
            B = (int)(B + (bigW[2] - B) * gl * 0.55);
            // 阴/雾：往"同亮度的灰"靠；雾再额外往雾灰提亮（雾其实是发白的，越靠地面越厚）
            if (gray > 0.001)
            {
                double lum = 0.299*R + 0.587*chanG + 0.114*B;
                R = (int)(R + (lum - R) * gray);
                chanG = (int)(chanG + (lum - chanG) * gray);
                B = (int)(B + (lum - B) * gray);
            }
            if (fog > 0.001)
            {
                double f = fog * (0.35 + 0.65 * k);
                R = (int)(R + (168 - R) * f);
                chanG = (int)(chanG + (172 - chanG) * f);
                B = (int)(B + (180 - B) * f);
            }
            oR[i] = R; oG[i] = chanG; oB[i] = B;
        }
    };
    rows(zc, hc, gc, s.grayK, s.fogK, s.rowR, s.rowG, s.rowB);
    (void)warm;

    // ---- 收回段：准备一套"日出、无天气"的行色，然后**整块**渐变过去 ----
    s.blendP = 0.0;
    s.decoA  = 1.0;
    s.sunA   = 1.0;
    s.noSun  = false;
    // 迷你岛（islandMode= MODE_NOTCH_IN/12/13）只显示"现在"这一帧，不参与收回。
    bool canFade = skyClear && !(islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT);
    if (canFade)
    {
        LONGLONG elc = NowMs() - skyT0;
        if (elc < 0) elc = 0;
        if (elc < SKY_CLEAR_MS)
        {
            double pp = (double)elc / (double)SKY_CLEAR_MS;
            double e = pp * pp * (3.0 - 2.0 * pp);   // 两头慢、中间快，看着自然
            s.blendP = e;
            // 星/月/天气淡得比底色快：前 1/3 基本就没了，剩下的时间只做颜色过渡，
            // 这样不会出现"星星被一片片擦掉"那种被接走的感觉。
            s.decoA = pow(1.0 - e, 2.2);
            s.noSun = true;                          // 收回段不画太阳
            int z2[3], h2[3], g2[3];
            SkyPalette(0.0, z2, h2, g2);             // alt=0 就是日出那一刻
            rows(z2, h2, g2, 0.0, 0.0, s.row2R, s.row2G, s.row2B);
            // **整块**按 blendP 混合：不是一行一行揭，是整体渐变（上一版逐行推进被我判成渲染 bug）
            for (int i = 0; i < SKY_ROWS; i++)
            {
                s.rowR[i] = (int)(s.rowR[i] + (s.row2R[i] - s.rowR[i]) * s.blendP);
                s.rowG[i] = (int)(s.rowG[i] + (s.row2G[i] - s.rowG[i]) * s.blendP);
                s.rowB[i] = (int)(s.rowB[i] + (s.row2B[i] - s.rowB[i]) * s.blendP);
            }
        }
        else
        {
            // 收回段刚过、正常段开头这 260ms：星月/太阳从"收干净"平滑淡回来。
            // 不做这个的话，decoA 会从 0 直接跳到 1 —— 日出那会儿月亮条件还成立，
            // 于是月亮会"啪"地冒出来（我报的"抽一下"，也是日月挤在一起的原因之一）。
            double fi = (double)(elc - SKY_CLEAR_MS) / 260.0;
            if (fi < 0) fi = 0; if (fi > 1) fi = 1;
            fi = fi * fi * (3.0 - 2.0 * fi);
            s.decoA = fi;
            s.sunA  = fi;
        }
    }

    // 太阳：横向按"白天进度"从左走到右，纵向按高度角
    double phase = std::min(1.0, std::max(0.0, tau));      // 0=日出 0.5=正午 1=日落
    int padX = (int)(w * 0.10);
    s.sx = ox + padX + phase * (w - 2.0 * padX);           // 绝对坐标（岛内横向顺延）
    double hy = oy + h * 0.99;                             // 地平线在岛的底部
    // ⚠️ 这里**不能把下限夹到 0**：夹住的话太阳会一直贴在底边不走，
    // 我要的是"太阳完全落山之后天才黑"，所以得让它真的沉到地平线以下去（会被岛形裁掉）。
    double up = std::min(1.0, alt / 60.0);                  // 60° 以上就算"正当顶"
    s.sy = hy - up * (h * 0.91);
    // 太阳月亮**尺寸固定**（按大岛那一档算，绝不跟岛缩放 —— 一缩就看不见了）
    s.sr = ISLAND_HEIGHT * 0.095;
    s.sglow = ISLAND_HEIGHT * 0.95;
    double warm2 = std::min(1.0, std::max(0.0, 1.0 - alt / 30.0));
    s.sunR = (int)(255 - 8 * warm2);
    s.sunG = (int)(246 - 96 * warm2);
    s.sunB = (int)(206 - 150 * warm2);
    s.glowR = s.sunR; s.glowG = s.sunG; s.glowB = s.sunB;

    // 夜幕：**太阳没完全落山之前一点黑都不加**，落山之后黑才从最上面往下爬。
    // 这是我明确指出的毛病 —— 原来天还有太阳挂着就整片变黑了。
    // veil 是"黑到第几行"（0=天顶 1=地平线），地平线附近最后才黑，正好是黄昏该有的样子。
    s.veil = std::min(1.4, std::max(0.0, -alt / 14.0));

    // 2026-11-14 修"晚上十点岛里还有一层太阳光辉"：
    //   光晕半径是 76px，太阳沉到地平线以下时它的中心虽然出了岛，光晕还能从岛底透进来一层。
    //   所以光晕单独乘一个"高度角系数"：太阳落到 -3° 以下就彻底没有，+5° 以上才全开。
    //   注意**只压光晕**，太阳本体不压 —— 日出那一刻（alt≈0）本体还得能看见半张脸。
    s.glowA = std::min(1.0, std::max(0.0, (alt + 3.0) / 8.0));

    // 月亮：太阳**完全**落山之后才出场（alt<-2），而且要**渐渐亮起来**不能硬蹦
    //（我原话："月亮毫无征兆的就出来了"）；月相按真实朔望周期算（中秋自然就是满月）
    s.moonR = -1;
    s.moonA = 0;
    // ⚠️ 月亮和太阳要**并行**：从 alt +6° 就开始淡入，太阳还在往地平线下沉的时候
    //    月亮已经在另一边亮起来了（真实天空就是这样；我要求"某个时间段之后并行"）。
    //    原来从 -2° 才起步，于是"太阳先落完、月亮再出场"，是两段动画。
    if (alt < 6.0)
    {
        double ma = (6.0 - alt) / 14.0;                 // +6° → -8° 之间逐渐亮起来
        // 再压一段"弹出来之后才慢慢浮出"：比星星晚一些，别跟星星齐刷刷同步（我要求）
        double me = (double)(NowMs() - skyT0 - 320) / 900.0;
        if (me < 0) me = 0; if (me > 1) me = 1;
        ma *= me * me * (3.0 - 2.0 * me);
        s.moonA = (int)(std::min(1.0, std::max(0.0, ma)) * 255.0);
        SYSTEMTIME st; GetLocalTime(&st);
        int d20 = (int)((st.wYear - 2000) * 365.25) + DoyOf(st.wYear, st.wMonth, st.wDay);
        double syn = fmod((double)d20 - 5.0, 29.530588);
        if (syn < 0) syn += 29.530588;
        s.moonPhase = (int)(syn + 0.5);                    // 0..29，14 左右=满月
        s.moonR = (int)(ISLAND_HEIGHT * 0.115);            // 固定尺寸，不跟岛缩
        // 月亮摆在**左侧**（太阳是"早晨左→傍晚右"，日落时它在右半边；
        // 月亮从东边升起来，摆左边才像"太阳这边沉下去、月亮那边升起来"，两者并不同框打架）。
        // 位置按"当前这个岛"算 —— 所以缩成迷你岛之后它会跟着回到可见范围里。
        // 横向位置取太阳的**镜像**：早上太阳从左升 → 月亮在右边落；
        // 傍晚太阳落到右边 → 月亮在左边升。两个永远错开，不会挤在一处（我要求）。
        s.moonX = 2 * ox + w - s.sx;
        // 迷你岛/小岛太窄：太阳升起时俩挤在一处，观感很怪（我明确要求区分对待）。
        // 大岛保留"日月并行"的观感，小尺寸的就不画月亮了。
        // 小尺寸（小岛/迷你岛）只在**太阳已经落山后**才画月亮：
        // 日出/黄昏时太阳也在，两个挤在一处很怪；夜里只有月亮就正常了。
        if ((islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT) && alt > -1.0) s.moonR = -1;
        s.moonY = oy + (int)(h * 0.24);
    }

    // 星星：太阳一沉下去就开始冒（-4° 起步、-11° 全亮），亮度给足 ——
    // 原来从 -7° 起步、最亮才 210，我反馈"星星不见了"（实测那会儿只有 47/255，基本看不见）
    double sa = (-4.0 - alt) / 7.0;
    double dark = std::min(1.0, std::max(0.0, sa));
    // 天气不好就看不见星星（云一挡就没了）
    double wxClear = (wxKind == 0) ? 1.00 : (wxKind == 1) ? 0.70 : (wxKind == 2) ? 0.25
                   : (wxKind == 3) ? 0.10 : (wxKind == 4) ? 0.20 : (wxKind == 5) ? 0.35 : 1.0;
    wxClear = 1.0 - (1.0 - wxClear) * wxk;      // 天气在散，星星就跟着一点点露出来
    s.starA = (int)(dark * 255.0 * wxClear);
    if (wxKind == 3 || wxKind == 4) s.starA = 0;      // 雾和雨看不见星星，一颗都不留
    // 星星**颗数**按岛面积定，但迷你岛也要有个下限 —— 150×48 算出来只有 5 颗，
    // 再被迷你岛那 45% 的整体透明度一压，基本等于没画。
    int base = (w * h) / 1100;
    if (base < 9) base = 9;
    if (base > 32) base = 32;
    s.nStar = (int)(base * (0.55 + 0.45 * dark) + 0.5);
    if (s.nStar > 32) s.nStar = 32;

    // 星座按天生成一次（不是每次弹出重掷）
    SYSTEMTIME dnow; GetLocalTime(&dnow);
    unsigned dayKey = (unsigned)dnow.wYear * 10000u + (unsigned)dnow.wMonth * 100u + (unsigned)dnow.wDay;
    if (starDayKey != dayKey)
    {
        starDayKey = dayKey;
        unsigned char cell[40];
        for (int i = 0; i < 40; i++) cell[i] = (unsigned char)i;
        unsigned sd = dayKey | 1u;
        for (int i = 39; i > 0; i--)                 // Fisher-Yates：决定先取哪些格子
        {
            sd = sd * 1664525u + 1013904223u;
            int j = (int)((sd >> 9) % (unsigned)(i + 1));
            unsigned char t = cell[i]; cell[i] = cell[j]; cell[j] = t;
        }
        for (int i = 0; i < 40; i++)
        {
            int ci = cell[i], gx = ci % 10, gy = ci / 10;
            unsigned h1 = HashU(dayKey ^ (unsigned)(i * 2654435761u));
            unsigned h2 = HashU(h1 ^ 0x9E3779B9u);
            float u = 0.25f + 0.5f * (float)(h1 & 0xFFFF) / 65535.0f;
            float v = 0.25f + 0.5f * (float)(h2 & 0xFFFF) / 65535.0f;
            starNX[i]   = (gx + u) / 10.0f;          // 10 列
            starNY[i]   = (gy + v) / 4.0f;           // 4 行
            starDlyN[i] = (short)(120 + (h1 >> 16) % 900);    // 各自 0.12~1.02 秒亮起
            starPerN[i] = (short)(620 + (h2 >> 16) % 1080);   // 各自 620~1700ms 闪一次
        }
    }
    // 2026-11-21：初始化每颗星的运动状态（伪随机种子 + 初始位置 = 星座给的格子）
    if (!starMotionInit)
    {
        starMotionInit = true;
        starRng = dayKey * 2654435761u | 1u;
        for (int i = 0; i < 40; i++)
        {
            starM[i].x = starNX[i]; starM[i].y = starNY[i];
            starM[i].seed = HashU(dayKey ^ (unsigned)(i + 1) * 2246822519u) | 1u;
            starM[i].phase = 0;
            starM[i].t0 = NowMs() + starDlyN[i];      // 各自延迟亮起
        }
    }
    // 每颗星推进状态机：亮起(0) → 停留(1) → 淡出(2) → 换位置 → 亮起(0)
    LONGLONG nowMs = NowMs();
    {
        bool occupied[40] = { false };
        for (int i = 0; i < 40; i++) occupied[i] = false;
        for (int i = 0; i < 40; i++)
        {
            StarMotion& m = starM[i];
            LONGLONG el = nowMs - m.t0;
            if (m.phase == 0 && el >= 260) { m.phase = 1; m.t0 = nowMs; }
            else if (m.phase == 1 && el >= 2500 + (m.seed % 1500)) { m.phase = 2; m.t0 = nowMs; }
            else if (m.phase == 2 && el >= 400)
            {
                // 淡出完毕 → 换一个新格子（伪随机 + 不重叠）
                int gx = 0, gy = 0, guard = 0;
                do
                {
                    unsigned r = NextRand();
                    gx = (int)(r % 10u);
                    gy = (int)((r >> 8) % 4u);
                    guard++;
                } while (occupied[gy * 10 + gx] && guard < 40);
                occupied[gy * 10 + gx] = true;
                float u = 0.25f + 0.5f * (float)(NextRand() & 0xFFFF) / 65535.0f;
                float v = 0.25f + 0.5f * (float)((NextRand() >> 8) & 0xFFFF) / 65535.0f;
                m.x = (gx + u) / 10.0f;
                m.y = (gy + v) / 4.0f;
                m.phase = 0; m.t0 = nowMs;
            }
            else if (m.phase == 0 || m.phase == 1)
            {
                // 亮着的时候也标记当前格子被占（避免别人跳进来）
                int cgx = (int)(m.x * 10.0f), cgy = (int)(m.y * 4.0f);
                if (cgx >= 0 && cgx < 10 && cgy >= 0 && cgy < 4) occupied[cgy * 10 + cgx] = true;
            }
        }
    }
    // 每次构建都按"当前岛矩形"重新映射一遍。
    // ⚠️ 这里踩过大坑：原来只在 skyT0 变化时算一次 → 星星坐标被冻在**动画第一帧**的尺寸上
    //    （那时岛还没长开，oy=-48），之后岛变成 150×48，星星仍然停在 y=-36 → 一颗都看不见。
    //    用户报的"迷你岛完全没有星星"就是这么来的。40 次乘加/帧，可以忽略。
    for (int i = 0; i < 40; i++)
    {
        int px = ox + 3 + (int)(starM[i].x * (w - 6));
        int py = oy + 3 + (int)(starM[i].y * (h - 6));
        // 2026-11-21：星星别跟月亮重叠（用户发现"随机到月亮位置"）
        // 月亮圆内（含一点光晕余量）的星星，沿 x 往岛内侧挪开
        if (s.moonR > 2)
        {
            double dx = px - s.moonX, dy = py - s.moonY;
            double md = s.moonR + 4.0;                      // 月面 + 光晕
            if (dx * dx + dy * dy < md * md)
            {
                // 往岛中心方向推到月面之外
                int dir = (s.moonX > ox + w / 2) ? -1 : 1;
                px = (int)(s.moonX + dir * md);
                if (px < ox + 2) px = ox + 2;
                if (px > ox + w - 3) px = ox + w - 3;
            }
        }
        s.starX[i]   = (short)px;
        s.starY[i]   = (short)py;
        s.starDly[i] = starDlyN[i];
        s.starPer[i] = starPerN[i];
    }

    // 云：白天明显一点，太阳一落就淡掉（夜里天空不该有一团团灰）；再按天气加量
    // 2026-11-11 我报"没多云也有多云动画"：晴天原来给了 0.45 的云量，虽然淡但确实在画。
    // 晴天就该一片云都没有。
    // 2026-11-17：晴天改回 V1.2 的 0.45 —— 用户要"多云效果和 V1.2 一样"，
    // 而 V1.2 晴天本来就有很淡的一层；之前设 0 会让人对比时觉得"这边一朵云都没有"。
    double wxCloud = (wxKind == 0) ? 0.45 : (wxKind == 1) ? 1.00 : (wxKind == 2) ? 1.35
                   : (wxKind == 3) ? 0.70 : (wxKind == 4) ? 1.50 : (wxKind == 5) ? 1.10 : 0.55;
    wxCloud = 1.0 + (wxCloud - 1.0) * wxk;      // 云也跟着天气一起散/一起回来
    s.cloudAmp = std::min(1.0, std::max(0.0, (alt + 3.0) / 22.0)) * 0.55 * wxCloud;
    s.cloudPhase = tau * 9.0;                              // 云跟着动画慢慢飘
    s.rainy = false;                                       // 下面按雨雪/星星的情况置位

    // 雨 / 雪粒子：位置由"序号 + 时间"确定（同一帧稳定、跑起来会缓缓下落）。
    // 速度特意给得很慢 —— 岛定格那几秒是一秒才重绘一次，太快会一跳一跳。
    s.nDrop = (int)(((wxKind == 4) ? 34 : (wxKind == 5) ? 26 : 0) * wxk + 0.5);   // 雨雪越收越稀
    if (s.nDrop)
    {
        double spd = (wxKind == 4) ? 0.030 : 0.012;        // 像素 / 毫秒
        double fall = (double)NowMs() * spd;
        for (int i = 0; i < s.nDrop; i++)
        {
            if (i >= 48) break;
            // 同样锚在岛内：以前按 640 宽 / 84 高铺，岛外的雨滴等于白画
            s.dropX[i] = (short)(ox + 2 + (int)((i + 0.5) * (w - 4) / (s.nDrop > 1 ? s.nDrop : 1)) + ((i * 37) % 7) - 3);
            int y0 = (int)(((i * 6151) % 983) / 983.0 * h);
            s.dropY[i] = (short)(oy + (int)fmod((double)y0 + fall, (double)h));
            s.dropL[i] = (short)((wxKind == 4) ? (11 + (i % 5)) : 2);
        }
    }
    // 有没有"会动的东西"：雨雪粒子、或者夜空里的星星（闪烁）。有就要持续重绘。
    // 云、雨雪、星星任一成立就持续重绘（天空动画那一段由调用方的 SkyAnimating() 单独管）
    s.rainy = (s.nDrop > 0) || (s.starA >= 6) || (s.cloudAmp > 0.02);
}

// 一行一行地取渐变底色（v: 0=天顶 1=地平线）
static inline void SkyRowColor(const SkyState& s, double v, int* R, int* chanG, int* B)
{
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    double fi = v * (SKY_ROWS - 1);
    int i0 = (int)fi; if (i0 >= SKY_ROWS - 1) i0 = SKY_ROWS - 2;
    double f = fi - i0;
    *R = (int)(s.rowR[i0] + (s.rowR[i0+1] - s.rowR[i0]) * f);
    *chanG = (int)(s.rowG[i0] + (s.rowG[i0+1] - s.rowG[i0]) * f);
    *B = (int)(s.rowB[i0] + (s.rowB[i0+1] - s.rowB[i0]) * f);
}

// 云带：横向一条条的淡云。按 x 预生成一行，逐像素只查表 —— 不然每像素两次 sin 太费。
// 2026-11-16：这套是 V1.2 的算法，原样搬回来。之前 11-04 我改成"3 朵云 × 4 个椭圆"，
// 结果横向被摊平、纵向被包络框住，看着就是一张纸。V1.2 这种"明暗交替的带子"反而更像云，
// 而且只要一次查表（比 12 次椭圆判定快得多）。
static double skyCloud[4096];
static void SkyBuildClouds(const SkyState& s)
{
    // 云是固定带子：以岛中心为基准的 640 宽，岛变大变小不影响云的形状
    const int NW = 640;
    for (int i = 0; i < NW; i++)
    {
        double t = i * 0.021 + s.cloudPhase;
        skyCloud[i] = sin(t) * 0.62 + sin(t * 0.47 + 1.7) * 0.38;
    }
}

// 逐像素的天空底色（lx,ly 是岛内坐标）
// lx/ly 现在是**画布绝对坐标**（等于屏幕坐标：画布 x 再加窗口偏移 n 才是屏幕 x，
// 但纵向画布的 y 就是屏幕 y）。天空按这个坐标铺，所以岛怎么变，背景都不动。
static inline void SkyPixel(const SkyState& s, int lx, int ly, int* R, int* chanG, int* B)
{
    // 纵向：大岛那一档（ISLAND_FINAL_Y 起 80 像素高）就是整条渐变；岛比它小就只看其中一段
    double v = (double)(ly - ISLAND_FINAL_Y) / (double)ISLAND_HEIGHT;
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    SkyRowColor(s, v, R, chanG, B);            // 收回段的渐变已经在 SkyBuild 里整块混好了

    // 夜幕从顶上往下落：越靠上黑得越透，地平线那一带最后才黑（黄昏就长这样）
    if (s.veil > 0.002)
    {
        double d = (s.veil - v) / 0.24;
        if (d > 1) d = 1; else if (d < 0) d = 0;
        d *= std::min(1.0, s.veil);                     // 刚入夜时只加一点黑，别一步到位
        double k = d * 0.90 * s.decoA;                  // 收回段里夜幕跟着一起退（不留一层黑）

        *R = (int)(*R * (1 - k) + 10 * k);
        *chanG = (int)(*chanG * (1 - k) + 12 * k);
        *B = (int)(*B * (1 - k) + 30 * k);
    }

    // 收回段：太阳整个不画（否则它会先在右边沉一下、又从左边升起，像重播了一遍动画）
    if (s.noSun) return;
    // 太阳光晕 + 本体（只在附近才做开方）
    double dx = lx + 0.5 - s.sx, dy = (ly + 0.5) - s.sy;
    double d2 = dx*dx + dy*dy;
    double gr = s.sglow;
    if (d2 < gr * gr)
    {
        double d = sqrt(d2);
        double f = 1.0 - d / gr;
        f = f * f * f * s.sunVis * s.decoA * s.sunA * s.glowA;   // 阴雨雾压暗 / 收回段淡出 / 开头淡入 / 落山后没有
        *R = (int)(*R + (s.glowR - *R) * f * 0.85);
        *chanG = (int)(*chanG + (s.glowG - *chanG) * f * 0.85);
        *B = (int)(*B + (s.glowB - *B) * f * 0.85);
    }
    if (s.sunVis > 0.15 && d2 < (s.sr + 1.6) * (s.sr + 1.6))
    {
        double d = sqrt(d2);
        double a = (s.sr + 1.0 - d) * s.sunVis * s.decoA * s.sunA;
        if (a > 1.0) a = 1.0;
        if (a > 0)
        {
            *R = (int)(*R + (255 - *R) * a);
            *chanG = (int)(*chanG + (245 - *chanG) * a);
            *B = (int)(*B + (205 - *B) * a);
        }
    }


    // 云：横向一条条的淡云（V1.2 的算法）
    //   ⚠️ c 是有正有负的：正的提亮、负的压暗 —— 明暗交替才有"厚度"，
    //   之前我用"椭圆取 max"只加不减，结果就是一层平涂的白 —— 这就是"像纸"的根。
    if (s.cloudAmp > 0.02)
    {
        double env = 1.0 - fabs(((double)(ly - ISLAND_FINAL_Y) / ISLAND_HEIGHT) - 0.46) * 2.3;
        if (env > 0)
        {
            int ci = (int)(lx - (s.cx - 320));
            if (ci < 0) ci = 0;
            if (ci > 639) ci = 639;
            double c = skyCloud[ci];
            // 2026-11-17：回到 V1.2 的 34。之前抬到 60 是因为"夜里看不见云"，
            // 但夜里 cloudAmp 本来就是 0（alt<0），跟幅度无关 —— 60 只会让白天的云变厚、变平。
            int d = (int)(c * env * s.cloudAmp * 34.0);
            *R += d; *chanG += d; *B += (int)(d * 0.85);
        }
    }
}

// 月亮：画一个真实的月牙/满月
static void SkyDrawMoon(const SkyState& s, int lx, int ly, int* R, int* chanG, int* B)
{
    if (s.moonR < 3) return;
    double dx = lx + 0.5 - s.moonX, dy = ly + 0.5 - s.moonY;
    double d = sqrt(dx*dx + dy*dy);
    if (d > s.moonR + 1.2) return;
    // 月相：把 0..29 映射成"影子圆"的横向偏移
    double ph = s.moonPhase / 29.530588;         // 0=朔 0.5=望
    double lit = cos(2.0 * SKY_PI * ph);         //  1=满月 -1=新月
    // 太接近上/下弦时影子圆几乎和月圆重合，月牙会细成一根丝（我："月牙怎么这么细"）。
    // 给照明比例一个下限，保证任何时候都看得出是月牙。
    if (lit < 0.50 && lit > -0.50) lit = (lit < 0) ? -0.50 : 0.50;   // 太厚发白、太薄成丝，0.5 左右刚好
    // 2026-11-17 用户要求：月牙**永远朝右**，不要随月相翻面。
    // lit 的符号决定影子圆偏向哪边（正=影子在右→亮面在左）。这里统一压成负值。
    lit = -fabs(lit);
    // 影子圆：中心沿 x 偏移，偏移量由月相决定
    double off = lit * (s.moonR * 2.05);
    double sx2 = s.moonX + off, sy2 = s.moonY;
    double d2 = sqrt((lx + 0.5 - sx2)*(lx + 0.5 - sx2) + (ly + 0.5 - sy2)*(ly + 0.5 - sy2));
    bool inMain = (d <= s.moonR);
    bool inShadow = (d2 <= s.moonR * 1.02);
    bool lit2 = inMain && !inShadow;
    if (!lit2) return;
    double a = 1.0;
    if (d > s.moonR - 1.2) a = (s.moonR + 1.0 - d) / 2.2;
    if (a > 1) a = 1; if (a < 0) a = 0;
    a *= s.moonA / 255.0;                      // 渐渐亮起来（刚过地平线那会儿几乎看不见）
    // 雾几乎完全挡住、阴雨挡掉大半
    a *= (wxKind == 3) ? 0.08 : (0.20 + 0.80 * s.sunVis);
    a *= s.decoA;                              // 收回段里月亮也跟着收走
    *R = (int)(*R + (246 - *R) * a * 0.92);
    *chanG = (int)(*chanG + (244 - *chanG) * a * 0.92);
    *B = (int)(*B + (226 - *B) * a * 0.92);
}

// 小东西（星星 / 雨雪）的叠加层：岛底色填完之后，**按点**画上去。
// 原来是"每个像素都遍历一遍星星和雨雪列表"——26+34 次判断 × 8 万像素，
// 一帧白白多花六七毫秒，把弹出动画都拖慢了（冒烟里"8 秒还没收完"就是这么来的）。
// 换成按点画之后开销是几百次运算，可以忽略。
static void SkyOverlay(BYTE* p, int stride, int width, int height,
                       int ox, int oy, int w, int h, int rx, int ry)
{
    auto put = [&](int lx, int ly, int cr, int cg, int cb, int a)
    {
        if (lx < 0 || ly < 0 || lx >= w || ly >= h || a <= 0) return;
        int sx = ox + lx, sy2 = oy + ly;
        if (sx < 0 || sy2 < 0 || sx >= width || sy2 >= height) return;
        float c = ShapeCoverage(lx, ly, w, h, rx, ry);
        if (c <= 0.0f) return;
        int aa = a * (int)(c * 255.0f + 0.5f) / 255;
        if (aa <= 0) return;
        BYTE* q = p + ((size_t)sy2 * stride + sx) * 4;
        q[0] = (BYTE)((cb * aa + q[0] * (255 - aa)) / 255);
        q[1] = (BYTE)((cg * aa + q[1] * (255 - aa)) / 255);
        q[2] = (BYTE)((cr * aa + q[2] * (255 - aa)) / 255);
        q[3] = (BYTE)(aa + q[3] * (255 - aa) / 255);
    };

        // 2026-11-21：每颗星按自己的状态机亮灭（不再是固定频率的 sin）
        LONGLONG sel = NowMs() - skyT0;
        if (sel < 0) sel = 0;
        for (int i = 0; i < sky.nStar && i < 40; i++)
        {
            const StarMotion& m = starM[i];
            LONGLONG el = NowMs() - m.t0;
            double a01 = 0.0;
            if (m.phase == 0) { a01 = el <= 0 ? 0 : (el >= 260 ? 1 : (double)el / 260.0); }
            else if (m.phase == 1) a01 = 1.0;
            else if (m.phase == 2) { a01 = el >= 400 ? 0 : 1.0 - (double)el / 400.0; }
            if (a01 <= 0.01) continue;
            // 每颗星自己的微闪（非同步）：用 seed 打乱相位，幅度很小，避免"青春痘"式跳动
            double micro = 0.88 + 0.12 * sin((double)(NowMs() + (m.seed & 0x3FF)) / 380.0);
            int a = (int)(sky.starA * a01 * micro);
            if (w < 220) a = a * 3 / 2;      // 迷你岛整块要乘 45% 透明度，星星得亮一点才看得见
            if (a > 255) a = 255;
            if (a <= 2) continue;
            // 2026-11-21：柔和小光点 —— 1px 亮芯 + 一圈低亮微光（高斯式衰减）。
            // 用户反馈"凑近才看得见，教室后排看不清" → 整体提亮：微光从 a/5、a/12 提到 a/3、a/7，
            // 亮芯保持 1px 不变成方块痘痘，靠光晕变大变亮，远远也看得见。
            int sx0 = sky.starX[i], sy0 = sky.starY[i];
            put(sx0,     sy0,     255, 252, 238, a);                 // 亮芯 1px
            put(sx0 - 1, sy0,     255, 252, 238, a / 3);
            put(sx0 + 1, sy0,     255, 252, 238, a / 3);
            put(sx0,     sy0 - 1, 255, 252, 238, a / 3);
            put(sx0,     sy0 + 1, 255, 252, 238, a / 3);
            put(sx0 - 1, sy0 - 1, 255, 252, 238, a / 7);
            put(sx0 + 1, sy0 - 1, 255, 252, 238, a / 7);
            put(sx0 - 1, sy0 + 1, 255, 252, 238, a / 7);
            put(sx0 + 1, sy0 + 1, 255, 252, 238, a / 7);
        }
    // 雨丝 / 雪花
    for (int i = 0; i < sky.nDrop && i < 48; i++)
    {
        if (sky.wx == 4)
        {
            // 2026-11-14：原来是 1px 宽、5~8px 长的线，大岛上几乎看不见。
            // 现在 3px 宽（中间亮两侧淡）+ 11~15px 长，看上去是"雨丝"而不是长方形色块。
            for (int dy = 0; dy <= sky.dropL[i]; dy++)
            {
                int aa = 150 - dy * 4;              // 尾巴渐隐，不成方块
                if (aa < 40) aa = 40;
                put(sky.dropX[i], sky.dropY[i] + dy, 210, 224, 244, aa);
                put(sky.dropX[i] - 1, sky.dropY[i] + dy, 210, 224, 244, aa / 3);
                put(sky.dropX[i] + 1, sky.dropY[i] + dy, 210, 224, 244, aa / 3);
            }
        }
        else
        {
            put(sky.dropX[i], sky.dropY[i], 245, 248, 255, 190);
            put(sky.dropX[i], sky.dropY[i] + 1, 245, 248, 255, 120);
        }
    }
}
// 天空现在**铺到所有地方**（我 2026-10-16 改的要求：天气、时间、日出日落全都用上）。
// 原来只允许 上课了/下课了/倒计时 三处，后来加了迷你岛，再后来干脆全要 —— 所以这里直接恒真。
bool SkyActive()
{
    if (g_examOn) return false;     // 考试模式：强制纯色钢板，不画天空也不画天气
    if (!skyEn) return false;       // 总开关：关掉 → 所有岛回到原来的纯色底板
    return true;
}
// 此刻的"白天进度"：0=日出 0.5=正午 1=日落；负数=天没亮，>1=已经黑了
static double SkyTauNow()
{
    // 测试中心强制时段：点"日出/正午/日落/深夜"时直接钉死 tau，不重启不等真实时间
    if (g_tauForce > -900.0) return g_tauForce;
    SkyDay d = SkyToday();
    SYSTEMTIME st; GetLocalTime(&st);
    // 2026-11-14：整体再往前挪 5 分钟（2026-10-27 已经单独把日落挪早了 5 分钟）。
    // 也就是"岛上的天色"比真实时间早 5 分钟：日出、日落都跟着提前，
    // 加上下面那句 setEarly，日落的实际偏移是 10 分钟。
    double now = st.wHour * 60 + st.wMinute + st.wSecond / 60.0 - 5.0;
    if (!d.ok || d.set - d.rise < 30.0) return (now < 720.0) ? -0.20 : 1.20;   // 极昼极夜：给个固定档
#ifdef TAU_TEST
    return TAU_TEST;                      // 只用于性能取证：把"白天进度"钉死在某个值
#endif
    // 我 2026-10-27：日落要比实际早 5 分钟 ——
    // 肉眼已经天黑了，岛上还挂着一点小太阳，看着就是没对上。
    double setEarly = d.set - 5.0;
    if (setEarly <= d.rise + 10.0) setEarly = d.set;    // 极短白天的兜底
    return (now - d.rise) / (setEarly - d.rise);
}
// 这一帧该用的进度：弹出后 2.5 秒内从"日出前一点"连续推到"现在"，之后停在现在
// 演一遍要多久 —— **跟着"要跨多远"走**，不是固定值。
// 清晨那一小段（跨 0.15）2.2 秒就够；入夜那一下要跨一整天（跨 1.25），
// 给到 6 秒多，看起来的"变化速度"才差不多。
// （我反馈："到夜间的时候动画太快了，中午之前就差不多"）
static int SkyAnimDur()
{
    double tNow = SkyTauNow();
    double tStart = std::max(0.0, tNow - 1.35);   // 从日出起演（收回段的结尾正好是日出）
    int dur = (int)((tNow - tStart) / 0.20 * 1000.0);
    if (dur < 2200) dur = 2200;
    if (dur > 6500) dur = 6500;
    return dur;
}
// 这次动画总共要跑多久（收回段 + 正常段），SkyAnimating 用它判断"还没演完"
static int SkyAnimTotal()
{
    return (skyClear ? SKY_CLEAR_MS : 0) + SkyAnimDur();
}
// 天气强度 0~1：收回段 1 → 0（雨雾云散掉），正常段随进度 0 → 1 长回来。
// 只在"要重播"的那两次里起作用，平时恒 1。
static double SkyWxMul()
{
    // 2026-11-04：天气必须**常驻**。
    // 原来这里在"收回段"把天气强度从 1 拉到 0、再在展开段拉回 1，
    // 表现就是我报的"迷你岛变大岛时天空突然放晴一下、雨停了"。
    // 天气（雨雪/云/雾）和日出日落是两回事：日照可以重播，天气不该跟着重置。
    // 所以这里恒定返回 1.0 —— 雨一直下，云一直在，跟岛怎么收怎么展无关。
    return 1.0;
}
static double SkyTauAnim()
{
    double tNow = SkyTauNow();
    LONGLONG el = NowMs() - skyT0;
    if (el < 0) el = 0;
    // 收回段里 tau **保持"现在"**：夜色本身不动，由 SkyBuild 的 wipe 从下往上把它揭走
    //（倒放整天会在中途穿过正午，先爆亮再变暗，完全不是"收回"的观感，已否决）
    if (skyClear && el < SKY_CLEAR_MS) return tNow;
    if (skyClear) el -= SKY_CLEAR_MS;          // 收回段之后才算正常段的进度
    double t = (double)el / (double)SkyAnimDur();
    if (t >= 1.0) return tNow;
    // ⚠️ 缓动从"前快后慢"改成两头慢、中间快（smoothstep）。
    // 原因：收回段刚结束时画面正好是日出，前快后慢的起步太猛 —— 450ms 就从日出橙
    // 跳到白天蓝，看着像硬切（我报的"闪一下"，这是第二处来源）。
    double e = t * t * (3.0 - 2.0 * t);
    // ⚠️ 起点必须和 SkyAnimDur() 里算的**完全一致**（0=日出）。
    // 这里原来还是 -0.10（日出前一点，很黑）：收回段刚结束、画面已经到日出，
    // 下一帧正常段却从 -0.10 开场 → 屏幕闪一下黑（我报的"已经变成日出又突然闪一下"）。
    double tStart = std::max(0.0, tNow - 1.35);
    return tStart + (tNow - tStart) * e;
}
bool SkyAnimating() { return skyEn && (NowMs() - skyT0) < SkyAnimTotal(); }   // 关了就别再 40ms 空刷

static int gClipRight = 0;   // >0 时把文字合成裁到这个 x（长歌名滚动用）


// ===== 全局 <-> IslandState 的搬运 =====
// DrawIsland 内部有大量和全局同名的局部变量（R/islandH/B 颜色、bb 颜色），
// 机械替换会误伤。所以用"进出口搬运"：进入时把 IS 灌进全局，
// 退出时（RAII 析构，含所有提前 return）把改动收回 IS、再把全局还原。
// 效果等价于参数化：每个岛只在自己那次绘制期间占用全局，互不覆盖。
static void StateToGlobals(const IslandState& st)
{
    islandX = st.islandX; islandY = st.islandY; islandW = st.islandW; islandH = st.islandH;
    islandMode = st.islandMode; P = st.P; animStep = st.animStep; I = st.I;
    R = st.R; hideAtMs = st.hideAtMs;
    vv = st.vv; vv0 = st.vv0; vt = st.vt;
    ta = st.ta; ww = st.ww;
    sf = st.sf; sf0 = st.sf0; sf1 = st.sf1;
    gw = st.gw; gh = st.gh; gy = st.gy; gJ = st.gJ;
    ae = st.ae; an = st.an; ao = st.ao;
    bigH = st.bigH;
    bb = st.bb; pp = st.pp; hh = st.hh; nt = st.nt;
    oo = st.oo;
    ply = st.ply; plyMix = st.plyMix; plyA = st.plyA;
    wcscpy_s(gg, st.gg);
    skyAlarm = st.skyAlarm; skyClear = st.skyClear; skyReplay = st.skyReplay;
    skyBr = st.skyBr; skyT0 = st.skyT0;
    na = st.na; nv = st.nv;
}
static void GlobalsToState(IslandState& st)
{
    st.islandX = islandX; st.islandY = islandY; st.islandW = islandW; st.islandH = islandH;
    st.islandMode = islandMode; st.P = P; st.animStep = animStep; st.I = I;
    st.R = R; st.hideAtMs = hideAtMs;
    st.vv = vv; st.vv0 = vv0; st.vt = vt;
    st.ta = ta; st.ww = ww;
    st.sf = sf; st.sf0 = sf0; st.sf1 = sf1;
    st.gw = gw; st.gh = gh; st.gy = gy; st.gJ = gJ;
    st.ae = ae; st.an = an; st.ao = ao;
    st.bigH = bigH;
    st.bb = bb; st.pp = pp; st.hh = hh; st.nt = nt;
    st.oo = oo;
    st.ply = ply; st.plyMix = plyMix; st.plyA = plyA;
    wcscpy_s(st.gg, gg);
    st.skyAlarm = skyAlarm; st.skyClear = skyClear; st.skyReplay = skyReplay;
    st.skyBr = skyBr; st.skyT0 = skyT0;
    st.na = na; st.nv = nv;
}

// 只载入 + 收回，不还原 —— 给 AnimTick 用。
// AnimTick 这一帧就在改全局，如果析构时再还原成"进入前"，这一帧的改动就丢了，
// 表现是动画卡住 / 岛画成一个点。
struct ScopedLoadOnly
{
    IslandState* mine;
    explicit ScopedLoadOnly(IslandState& is) : mine(&is) { StateToGlobals(is); }
    ~ScopedLoadOnly() { GlobalsToState(*mine); }
};

// 作用域内"这个岛的全局上下文"：构造时载入，析构时收回并还原
struct ScopedIslandState
{
    IslandState  bak;
    IslandState* mine;
    explicit ScopedIslandState(IslandState& is) : mine(&is)
    {
        GlobalsToState(bak);
        StateToGlobals(is);
    }
    ~ScopedIslandState()
    {
        GlobalsToState(*mine);
        StateToGlobals(bak);
    }
};


void DrawIsland(BYTE* p, int stride, int width, int height, IslandState& IS, bool clearCanvas)
{
    ScopedIslandState scoped(IS);
    g_fpsCnt++;                                  // 临时：数帧   // 载入本岛状态；函数结束（含提前 return）自动收回+还原
        // width/height = 画布尺寸；岛形只是画布里会动的一块
    // clearCanvas=false 时不清空 —— 同一个画布要画第二个岛时用（例如 AI 岛 + 消息岛）
    if (clearCanvas)
        for (int y=0; y<height; y++)
            memset(p + (size_t)y*stride*4, 0, (size_t)width*4);
    // 空屏但还有副岛挂着时，窗口是可见的 —— 别把收回后那点残留（120×28 + 时间字）画出来
    if (islandMode == MODE_IDLE) return;

    int ox = islandX - cnv;   // 岛在画布内的位置（画布 = 窗口，固定在 n,0）
    int oy = islandY;
    int w = islandW, h = islandH;
    if (w < 2 || h < 2) return;
    // 2026-11-11 我要"iPhone 灵动岛那种两端半圆"：
    // 半径取高的一半（h/2）就是正圆端；上限再夹到 w/2 防止矮胖时溢出。
    // 原来是 min(28, h/2)/2 → 半径最多 14px，看着只是个普通圆角，不是胶囊。
    // 2026-11-13 修：这里原来叫 rr，把全局的"倒计时目标时刻 rr"遮蔽了。
    // 结果倒计时算成 半径(14) - 系统运行毫秒(81万) = 巨大负数 → 钳到 0 → 每节课都 00:00，而且数字不刷新。
    int rad = std::min(h / 2, w / 2);
    if (rad < 2) rad = 2;
    int rx = rad, ry = rad;
    // 迷你岛一律 16×16 圆角。
    // 之前用尺寸判断（w<=162 && h<=60）—— 但"变身回来"那条路上尺寸是逐帧插值的，
    // 中间可能落在边界外；而且退出变身那一帧的 w/h 未必正好是 150/48。
    // 改成用**状态**判断：只要现在是迷你岛（11/12/13）或者正变向迷你岛（islandMode= MODE_TO_MINI 且 gJ=12），就强制圆角。
    bool notchState = (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT) || (islandMode == MODE_TO_MINI && gJ == 12);

    // ===== 课堂进度（2026-11-17）=====
    // 纯色底板画"横向电池"（从右往左退），天气模式画"沿边光圈"（顶部中点顺时针走一圈）。
    // 只在迷你岛、且真在上课的时候才有；课间/空闲 progNow = -1。
    double progNow = -1.0;
    if (notchState)
    {
        LONGLONG ps = 0, pe = 0;
        if (ClassInProgress(&ps, &pe) && pe > ps)
        {
            progNow = (double)(NowMs() - ps) / (double)(pe - ps);
            if (progNow < 0) progNow = 0;
            if (progNow > 1) progNow = 1;
        }
    }
#ifdef PROG_TEST
    progNow = 0.55;          // 测试用：假装上了 55%
#endif
    // 配色跟着"还剩多少"走：>=45% 亮绿 → 33% 橙 → 0 红（交通灯三段，互不撞色）
    // 2026-11-21：原来起始色是淡蓝(92,150,225)，晴天蓝天背景上进度环几乎看不见
    //（用户报"进度条几乎看不见"）。改成亮金：和岛上金字统一、蓝天上互补对比强烈、夜空也醒目。
    // 2026-11-23 用户：起步金黄和中后期的黄橙撞车 → 起步换亮绿。
    // 绿色不在任何天空配色里（蓝天/晚霞/雾灰/雪白/夜黑都没有绿），和金字、末段红也不撞，
    // 白天蓝底、雾雪白底、夜黑底上全都醒目 —— 蓝(撞晴空)白(撞雾雪)都试过不行，绿是最优解。
    int pgR = 90, pgG = 220, pgB = 150;
    if (progNow >= 0)
    {
        double left = 1.0 - progNow;
        if (left >= 0.45)      { pgR = 90; pgG = 220; pgB = 150; }
        else if (left >= 0.33)
        {
            double t = (0.45 - left) / 0.12;
            pgR = (int)(90 + (250 - 90) * t);
            pgG = (int)(220 + (160 - 220) * t);
            pgB = (int)(150 + (70 - 150) * t);
        }
        else
        {
            double t = (0.33 - left) / 0.33;
            pgR = (int)(250 + (230 - 250) * t);
            pgG = (int)(160 + (70  - 160) * t);
            pgB = (int)(70  + (60  - 70)  * t);
        }
    }
    // 2026-11-11：这里原来强制 rx=ry=16，把迷你岛压成小圆角（八边形感）。
    // 现在统一走上面的胶囊半径（h/2），两端就是标准半圆。
    (void)0;

    // 1. 底板：平时是纯色（节日换节日色）；**大岛弹出时改成"天空"** —— 颜色由太阳高度角决定，
    //    弹出头 3 秒把"日出 → 现在"连续演一遍（2026-10-16 我要求）。
    bool skyOn = SkyActive();
    if (skyOn)
    {
        SkyDay day = SkyToday();
        // 迷你岛只是"要一块背景"，**不演动画**（我只允许 上课了/下课了/倒计时 三处演动画）：
        // 直接取"现在"那一帧，不参与"日出 → 现在"的扫过。
        double tau = (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT) ? SkyTauNow() : SkyTauAnim();
        double alt = day.ok ? (day.altm * sin(SKY_PI * tau)) : 12.0;   // tau<0 / >1 时自然是负的
        SkyBuild(sky, ox, oy, w, h, alt, tau);
        SkyBuildClouds(sky);
        sky.on = true;
    }
    else sky.on = false;

    int br, bg, bb;
    int hol = HolidayToday();
    if (hol == 1)      { if (z) { br = 66; bg = 47; bb = 12; } else { br = 251; bg = 232; bb = 186; } }  // 中秋·浓暖金
    else if (hol == 2) { if (z) { br = 92; bg = 16; bb = 14; } else { br = 255; bg = 226; bb = 220; } }  // 国庆·浓中国红
    else if (z)        { br = 34;  bg = 34;  bb = 38;  }   // 黑灰
    else               { br = 246; bg = 246; bb = 248; }   // 浅白
    // ⚠️ 只扫"岛矩形"这一块（外扩 1px 给抗锯齿留余量）。
    // 以前这里是 for y in 0..height / x in 0..width —— 整块画布逐像素算圆角覆盖率，
    // 640×600 就是 38 万次 ShapeCoverage；而岛本身只占 424×80（3.4 万）。
    // 岛外面的像素算完还是 c<=0 直接 continue，纯属白烧 CPU。
    // 实测：3 条消息岛同时挂着时这个循环吃掉 18ms/帧，改完掉到 2~3ms。
    int gy0 = oy - 1; if (gy0 < 0) gy0 = 0;
    int gy1 = oy + h + 1; if (gy1 > height) gy1 = height;
    int gx0 = ox - 1; if (gx0 < 0) gx0 = 0;
    int gx1 = ox + w + 1; if (gx1 > width) gx1 = width;
    for (int y = gy0; y < gy1; y++)
    {
        int ly = y - oy;
        BYTE* row = p + (size_t)y*stride*4;
        for (int x = gx0; x < gx1; x++)
        {
            float dOut = 0.0f;
            float c = ShapeCoverage(x - ox, ly, w, h, rx, ry, &dOut);
            if (c <= 0.0f) continue;
            int pa = (int)(c * 255.0f + 0.5f);
            // 2026-11-11 修"四边一圈黑线"：
            // 边缘 1.5px 羽化会产生 pa 只有 1~20 的像素，而预乘写成 (B*pa)/255
            // 是整型截断 —— B=44、pa=2 时 88/255 = 0，颜色直接变成纯黑，
            // 一圈几十个这样的像素连起来就是我看到的黑边。
            // 两招：① pa 太小就整个跳过（这种像素肉眼本来也看不见）
            //      ② 剩下的用四舍五入而不是截断
            if (pa < 24) continue;
            int idx = x*4;
            int R, chanG, B;
            // 迷你岛静止后"背景变淡"的标记（只作用在背景上，时间那行字另画、不受影响）
            bool notchFade = (sky.on && nt && nv < 255);
            if (spMix >= 0.999f)
            {
                // 超级岛：水平渐变（左浅蓝 → 右深蓝），跟天空无关
                double tt = (w > 1) ? (double)(x - ox) / (double)w : 0.0;
                if (tt < 0) tt = 0; if (tt > 1) tt = 1;
                R     = (int)(58.0 + (10.0 - 58.0) * tt);
                chanG = (int)(140.0 + (44.0 - 140.0) * tt);
                B     = (int)(255.0 + (110.0 - 255.0) * tt);
                if (nt && nv < 255)
                {
                    R = R * nv / 255; chanG = chanG * nv / 255; B = B * nv / 255;
                }
            }
            else if (sky.on)
            {
                SkyPixel(sky, x, y, &R, &chanG, &B);        // 传画布绝对坐标 → 背景不跟岛缩放
                // 整体压暗 + 下半部分再暗一档：我要的是"有背景感、别抢视野、以黑为底"，
                // 同时保证金字和阴影始终读得清。
                // 2026-11-23 用户：上下两侧那层"黑色渐变"不要了 ——
                // 原来顶部压 26%、底部压 34%（"给时间那行字让路"），现在整对删掉，
                // 天空只保留整体亮度（SkyBright 可调），上下不再额外压暗。
                double dim = (0.25 + 0.70 * skyBr / 100.0);
                // 迷你岛静止后：背景的**颜色和不透明度**一起乘 nv（预乘 alpha 必须同乘），
                // 这才是"透出去"；只乘颜色就是"变暗"（踩过）。
                if (notchFade) dim *= (double)nv / 255.0;
                // 2026-11-12 修：这里原本应该是 G（绿色通道），被批量改名错改成了 islandH（岛高）。
// 后果有两个：① 绿色没被压暗 → 整个岛发绿；② 全局岛高被反复乘 dim → 越变越矮。
R = (int)(R * dim); chanG = (int)(chanG * dim); B = (int)(B * dim);
                // 月亮和星星放在压暗之后 —— 它们本来就该是亮的
                SkyDrawMoon(sky, x, y, &R, &chanG, &B);
                // 2026-11-23 用户拍板：雨雪天岛四周那圈光晕（雾带/霜白）整个删掉，
                // 从 2026-11-05 加的近似版到 SDF 重做版都不要了 —— "一开始就没想留这个东西"。
                if (R > 255) R = 255; if (chanG > 255) chanG = 255; if (B > 255) B = 255;
            }
            else
            {
                R = br; chanG = bg; B = bb;      // 2026-11-13 修：又是 islandH 当绿色通道（第三处）
                // 横向电池：满格在左、从右往左退（像手机电量），半透明叠在底板上
                if (progNow >= 0 && h >= 28)
                {
                    int lx2 = x - ox;
                    int fillW = (int)((1.0 - progNow) * (double)w + 0.5);
                    if (lx2 < fillW)
                    {
                        const double A = 0.50;
                        int nr = (int)(R     * (1 - A) + pgR * A);
                        int ng = (int)(chanG * (1 - A) + pgG * A);
                        int nb = (int)(B     * (1 - A) + pgB * A);
                        R = nr; chanG = ng; B = nb;
                    }
                }
            }

            // 2026-11-13 提亮挪到"预乘之后"了（见 UpdateIslandDisplay）：
            // 在这里提亮没用 —— 紧接着的预乘会再乘一次 alpha，把提亮打回去。
            if (spMix > 0.001f && spMix < 0.999f)
            {
                double tt2 = (w > 1) ? (double)(x - ox) / (double)w : 0.0;
                if (tt2 < 0) tt2 = 0; if (tt2 > 1) tt2 = 1;
                int gr = (int)(58.0 + (10.0 - 58.0) * tt2);
                int gg = (int)(140.0 + (44.0 - 140.0) * tt2);
                int gb = (int)(255.0 + (110.0 - 255.0) * tt2);
                R = (int)(R + (gr - R) * spMix);
                chanG = (int)(chanG + (gg - chanG) * spMix);
                B = (int)(B + (gb - B) * spMix);
            }
            if (sky.on && notchFade) pa = pa * nv / 255;   // ★ 背景这一层真的变透（字另画，不受影响）
            // 2026-11-11 浅色描边（第 2 版）：只算一份"输出色"，
            // 绝对不动 R/islandH/B 本身 —— 上一次直接改它们，把后面的月亮/混色逻辑一起带崩了。
            int oR = R, oG = chanG, oB = B;
            // 描边高光（2026-11-11 加，2026-11-23 先改对角弧、当晚用户终审"也不怎么样"）——
            // 整块删除，岛轮廓不再有任何提亮。别再加回来。
            row[idx]  =(BYTE)((oB * pa + 127) / 255);
            row[idx+1]=(BYTE)((oG * pa + 127) / 255);
            row[idx+2]=(BYTE)((oR * pa + 127) / 255);
            row[idx+3]=(BYTE)pa;
        }
    }

    // 2026-12-05：手动倒计时跑着时，小岛右侧挂一个停止键（×）
    if (g_cdManual && (islandMode == MODE_MINI_HOLD || islandMode == MODE_MINI_IN))
    {
        int bx = ox + w - 38, by = oy + h / 2 - 13;
        FillRoundBoxPx(p, stride, width, height, bx, by, bx + 26, by + 26, 8.0f, -1.0f, RGB(190, 66, 60), 235);
        RECT xr = { bx, by, bx + 26, by + 26 };
        for (int i2 = 0; i2 < 12; i2++)
        {
            FillBoxPx(p, stride, width, height, bx + 7 + i2, by + 7 + i2, bx + 9 + i2, by + 9 + i2, RGB(255, 240, 236), 250);
            FillBoxPx(p, stride, width, height, bx + 17 - i2, by + 7 + i2, bx + 19 - i2, by + 9 + i2, RGB(255, 240, 236), 250);
        }
    }

    // 小东西（星星 / 雨雪 / 月亮）画完底色再按点补上去
    // AI 岛时把星星/月亮/雨雪也关掉（它们是在底板之后单独叠的，不关就跟深色底打架）
    // 星星月亮画在蒙版之后，所以它们不会被打底的压暗吃掉。
    if (sky.on && spMix < 0.5f) SkyOverlay(p, stride, width, height, ox, oy, w, h, rx, ry);

    // 天气模式：沿胶囊轮廓的一圈"进度光弧"。起点在顶部中点、顺时针，
    // 弧长 = 进度 × 周长；画在雨雪雾带之后，否则雨天会被那圈雾盖掉。
    if (sky.on && notchState && progNow >= 0)
        DrawProgressRing(p, stride, width, height, ox, oy, w, h, progNow, pgR, pgG, pgB);

    // 2. 顶部高光 / 底部压暗 —— 2026-11-23 用户整块删掉：上下那层"黑渐变"不要了，
    //    描边高光改成只出现在右上/左下两段弧（见上面底板循环里的 hiCorner）。

    // 3. 文字：大岛文字 ↔ 小岛文字 交叉渐变（vv：0=大岛，1=小岛）
    int refH = ISLAND_HEIGHT;
    if (sp) refH = (islandH > 2 ? islandH : SUPER_HEIGHT);   // 超级岛：字号跟着当前高度走，切形态不跳字
    if (islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD || islandMode == MODE_MINI_OUT)            refH = MINI_HEIGHT;
    else if (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT)    refH = NotchFontRef();   // 迷你岛：用"等效高度"喂字号
    else if (islandMode == MODE_TO_MINI || islandMode == MODE_TO_BIG)
    {
        // 变身：按**目标那一档**插值字号（目标是迷你岛就插到等效高度，别插到小岛的 56 再跳一下）。
        // ⚠️ 原来这里靠 `sf1 > 0.5f` 判断目标是不是迷你岛 —— 2026-10-16 迷你岛改成悬浮之后
        //     `sf` 恒为 0，这个判据永远不成立 → 字号先按小岛缩到 56，到迷你岛再硬跳回等效高度
        //     （我报的"缩过头再毫无征兆地弹回来"）。改成看变身目标 `gJ`，跟形状因子彻底解耦。
        int toH = ISLAND_HEIGHT;
        if (gJ == 12)      toH = NotchFontRef();
        else if (gJ == 7)  toH = MINI_HEIGHT;
        refH = (int)(ISLAND_HEIGHT + (toH - ISLAND_HEIGHT) * vv);
    }
    float fontScale;
    if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_OUT || islandMode == MODE_MINI_IN || islandMode == MODE_MINI_OUT) fontScale = easeOutCubic(I);
    else                                      fontScale = 1.0f;
    int fsLarge=(int)(12 + ((int)(refH*0.62) - 12) * fontScale);
    int fsSmall=(int)(8  + ((int)(refH*0.20) - 8 ) * fontScale);
    if (fsLarge < 12) fsLarge = 12;
    if (fsSmall < 8)  fsSmall = 8;
    HFONT hFontLarge=GetCachedFont(fsLarge,true);
    HFONT hFontSmall=GetCachedFont(fsSmall,false);
    HFONT hFontHint =GetCachedFont(14,false);

    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t timeStr[32];
    if (sp) swprintf_s(timeStr, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    else    swprintf_s(timeStr, L"%02d:%02d", st.wHour, st.wMinute);
    {   // 节日彩蛋：时间后面缀个小记号（中秋 ● ／ 国庆 ★），文字本身仍然是时间
        const wchar_t* mk = HolidayMark();
        if (mk[0]) wcscat_s(timeStr, mk);
    }
    // 变身中（islandMode= MODE_TO_MINI/islandMode= MODE_TO_BIG）也要用"大岛排版"：两端才能和相邻状态完全对齐，接缝处不跳
    // （大岛字与小岛字的可见区间互不重叠：vv<0.5 只有大岛字，vv>0.5 只有小岛字）
    bool showInfo=(islandMode==MODE_BIG_IN||islandMode==MODE_BIG_HOLD||islandMode==MODE_BIG_OUT||islandMode==MODE_TO_MINI||islandMode==MODE_TO_BIG||islandMode==MODE_HOLIDAY);
        // 2026-11-13 用户要求 A 方案：所有岛文字统一金色，不再按状态改色。
        // 深色主题用亮金，浅色主题用深金（浅底上亮金看不清）。
        COLORREF textColor = z ? RGB(255, 225, 140) : RGB(170, 120, 30);
    COLORREF shadowColor=z?RGB(0,0,0):RGB(255,255,255);
    if (hol == 1)      textColor = z ? RGB(255,206, 88) : RGB(150,82,  6);   // 中秋·浓金（原来太淡）
    else if (hol == 2) textColor = z ? RGB(255,204, 64) : RGB(186,24, 22);   // 国庆·浓金 / 深中国红

    // 2026-11-13 删掉"按状态换色"（课间冷蓝 / 放学灰）：
    // 就是它让画面从来没金过 —— 只要不在上课中，文字就变蓝或灰。
    // 用户明确要 A 方案：所有岛统一金色，状态靠内容区分，不靠颜色。

    // 自定义文字颜色（4d）：我设了就用他的，盖过主题和节日色
    //   0 = 迷你岛时间 / 1 = 大岛时间 / 2 = 大岛上方小字 / 3 = 课间倒计时
    //   总开关 Col().on 默认关 → 一律用主题金色
    // 2026-11-04 查清了：之前"没设过颜色却是红的"不是代码 bug ——
    //   测试时点过色块写进了注册表，而测试脚本的 regsafe 又把注册表还原了，
    //   加上冒烟留下的 islands.exe 僵尸进程挡住新进程（我一直在看老进程），
    //   三条叠在一起才造成"改了没用"的假象。功能本身一直是好的。
    {
        bool isMini = (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT);
        int ci = isMini ? 0 : 1;
        if (Col().on && Col().set[ci]) textColor = Col().c[ci];
    }

    // 滚动歌名时把合成范围裁到歌名区（0=不裁）
    auto stamp=[&](RECT r,const wchar_t* str,HFONT f,COLORREF col,int fmt,int alpha){
        if (alpha <= 0) return;
        SelectObject(Y,f);
        SIZE ts={0,0};
        GetTextExtentPoint32W(Y,str,(int)wcslen(str),&ts);
        int x0=r.left, y0=r.top;
        if (fmt & DT_CENTER)  x0 = r.left + ((r.right-r.left) - ts.cx)/2;
        if (fmt & DT_VCENTER) y0 = r.top  + ((r.bottom-r.top) - ts.cy)/2;
        int x1=x0+ts.cx, y1=y0+ts.cy;
        x0-=4; y0-=4; x1+=4; y1+=4;
        if(x0<0)x0=0; if(y0<0)y0=0;
        if(x1>width)x1=width; if(y1>height)y1=height;
        if(gClipRight > 0 && x1 > gClipRight) x1 = gClipRight;
        if(x1<=x0||y1<=y0) return;
        for(int yy=y0;yy<y1;yy++)
            memset(aa+(size_t)yy*stride*4,0,(size_t)width*4);
        DrawText(Y,str,-1,&r,fmt);
        GdiFlush();
        CompositeGlyph(p,(BYTE*)aa,stride,x0,y0,x1,y1,col,alpha);
    };

    // ===== 电表式翻页（2026-11-23 用户）=====
    // 单趟：在 rc（可带位移）里画 str，合成区与翻页窗口 [wx0..wx1]×[wy0..wy1] 相交 = 裁剪，
    // 窗口外的字不合成 → "旧数字滚出窗口就消失、新数字滚进来才出现"。
    auto stampFlipPass=[&](RECT rc,const wchar_t* str,HFONT f,COLORREF col,int fmt,int alpha,
                           int wx0,int wy0,int wx1,int wy1){
        if (alpha <= 0) return;
        SelectObject(Y,f);
        SIZE ts={0,0};
        GetTextExtentPoint32W(Y,str,(int)wcslen(str),&ts);
        int x0=rc.left, y0=rc.top;
        if (fmt & DT_CENTER)  x0 = rc.left + ((rc.right-rc.left) - ts.cx)/2;
        if (fmt & DT_VCENTER) y0 = rc.top  + ((rc.bottom-rc.top) - ts.cy)/2;
        int x1=x0+ts.cx, y1=y0+ts.cy;
        x0-=4; y0-=4; x1+=4; y1+=4;
        if(x0<wx0)x0=wx0; if(y0<wy0)y0=wy0;     // ∩ 窗口 = 裁剪
        if(x1>wx1)x1=wx1; if(y1>wy1)y1=wy1;
        if(x0<0)x0=0; if(y0<0)y0=0;
        if(x1>width)x1=width; if(y1>height)y1=height;
        if(gClipRight > 0 && x1 > gClipRight) x1 = gClipRight;
        if(x1<=x0||y1<=y0) return;
        for(int yy=y0;yy<y1;yy++)
            memset(aa+(size_t)yy*stride*4,0,(size_t)width*4);
        DrawText(Y,str,-1,&rc,fmt);
        GdiFlush();
        CompositeGlyph(p,(BYTE*)aa,stride,x0,y0,x1,y1,col,alpha);
    };
    // 单组翻页整趟：旧串向上滚出（影+字），新串从下向上滚入（影+字）。
    // t: 0=旧字在位 1=新字到位；r = 该组最终显示矩形（窗 = 字面 ±4）。
    auto stampFlip=[&](RECT r,const wchar_t* oldS,const wchar_t* newS,HFONT f,
                       COLORREF shCol,COLORREF col,int fmt,int alpha,float t){
        if (alpha <= 0) return;
        SelectObject(Y,f);
        SIZE ts={0,0};
        GetTextExtentPoint32W(Y,newS,(int)wcslen(newS),&ts);
        int x0=r.left, y0=r.top;
        if (fmt & DT_CENTER)  x0 = r.left + ((r.right-r.left) - ts.cx)/2;
        if (fmt & DT_VCENTER) y0 = r.top  + ((r.bottom-r.top) - ts.cy)/2;
        int x1=x0+ts.cx, y1=y0+ts.cy;
        x0-=4; y0-=4; x1+=4; y1+=4;
        if(x0<0)x0=0; if(y0<0)y0=0;
        if(x1>width)x1=width; if(y1>height)y1=height;
        if(x1<=x0||y1<=y0) return;
        float e = t; if (e < 0) e = 0; if (e > 1) e = 1;
        e = 1.0f - (1.0f - e) * (1.0f - e);          // easeOutQuad：起步快、到位稳
        int hh = y1 - y0;
        int off = (int)(hh * e + 0.5f);
        RECT ro = { r.left, r.top - off, r.right, r.bottom - off };
        RECT rn = { r.left, r.top + (hh - off), r.right, r.bottom + (hh - off) };
        RECT ros = ro; ros.left += 2; ros.top += 2; ros.right += 2; ros.bottom += 2;
        RECT rns = rn; rns.left += 2; rns.top += 2; rns.right += 2; rns.bottom += 2;
        if (oldS && oldS[0])
        {
            stampFlipPass(ros, oldS, f, shCol, fmt, alpha, x0, y0, x1, y1);
            stampFlipPass(ro,  oldS, f, col,   fmt, alpha, x0, y0, x1, y1);
        }
        stampFlipPass(rns, newS, f, shCol, fmt, alpha, x0, y0, x1, y1);
        stampFlipPass(rn,  newS, f, col,   fmt, alpha, x0, y0, x1, y1);
    };

    // 时间逐位电表翻页（2026-11-23 用户提出，11-24 定稿）：字符串拆成单个字符位，
    // 每位独立翻页状态——哪位的字符变了哪位滚，没变的位钉死不动
    // （33→32 只滚个位秒；30→29 十位个位齐滚；04:00→03:59 借位，分个位/秒两位齐滚、分十位不动）。
    // 冒号/空格等非数字位不滚，照常画。stCur/stOld/stT0/stN = 每位状态（调用方持有，同格式岛共用）。
    // *anyFlip =1 表示本帧有位在翻（主循环据此 60fps，滚完回各档节拍）。
    auto drawTimeFlip=[&](RECT r,const wchar_t* str,wchar_t stCur[],wchar_t stOld[],LONGLONG stT0[],
                          int* stN,int maxN,int dur,HFONT f,COLORREF shCol,COLORREF col,
                          int fmt,int alpha,int* anyFlip){
        *anyFlip = 0;
        if (alpha <= 0) return;
        if (secJump) dur = 1;   // 2026-12-05 用户：跳秒开关全局生效（大岛/迷你岛/倒计时/超级岛一起跳）
        int n = (int)wcslen(str);
        if (n > maxN) n = maxN;
        if (n != *stN)
        {   // 位数变了（换岛/换格式）→ 状态重置，本帧不翻
            for (int i = 0; i < maxN; i++) { stCur[i] = 0; stOld[i] = 0; stT0[i] = 0; }
            *stN = n;
        }
        bool ch[16] = { false };
        for (int i = 0; i < n; i++)
        {
            if (str[i] != stCur[i])
            {
                if (stCur[i] && !stT0[i]) { stOld[i] = stCur[i]; stT0[i] = NowMs(); }
                stCur[i] = str[i];
                ch[i] = true;
            }
        }
        // 2026-12-05：级联翻页 —— 右边的位先走，左边等它走到 1/4 再起步
        for (int i = n - 1; i >= 0; i--)
        {
            if (!ch[i] || !stOld[i]) continue;
            if (i + 1 < n && ch[i + 1]) stT0[i] = stT0[i + 1] + dur / 4;
        }
        // 布局：逐位量宽（Segoe UI 数字近似等宽），总宽居中
        SelectObject(Y, f);
        int cw[16] = {0};
        int cn = n; if (cn > 16) cn = 16;
        int tot = 0;
        for (int i = 0; i < cn; i++)
        {
            wchar_t one[2] = { str[i], 0 };
            SIZE t1 = {0,0};
            GetTextExtentPoint32W(Y, one, 1, &t1);
            cw[i] = t1.cx; tot += t1.cx;
        }
        int xs = r.left;
        if (fmt & DT_CENTER) xs = r.left + ((r.right - r.left) - tot) / 2;
        int fL = (fmt & ~DT_CENTER) | DT_LEFT;    // 位用预定位矩形，水平不再居中
        for (int i = 0; i < cn; i++)
        {
            RECT cr = { xs, r.top, xs + cw[i], r.bottom };
            xs += cw[i];
            wchar_t one[2] = { str[i], 0 };
            float tt = 1.0f;
            bool flipping = (stT0[i] != 0);
            if (flipping)
            {
                tt = (float)(NowMs() - stT0[i]) / dur;
                if (tt >= 1.0f) { tt = 1.0f; stT0[i] = 0; flipping = false; }
                else *anyFlip = 1;
            }
            if (flipping)
            {
                wchar_t oldOne[2] = { stOld[i], 0 };
                wchar_t newOne[2] = { str[i], 0 };
                stampFlip(cr, oldOne, newOne, f, shCol, col, fL, alpha, tt);
            }
            else
            {
                RECT sc = cr; sc.left += 2; sc.top += 2; sc.right += 2; sc.bottom += 2;
                stamp(sc, one, f, shCol, fL, alpha);
                stamp(cr, one, f, col,   fL, alpha);
            }
        }
    };

    // 岛下方那行提示（白字黑描边，浮在桌面上也看得清）—— 常驻小岛与播放器共用同一套
    // heavy=true 时用 8 方向 2px 描边 —— HUD 用，浅色桌面上也读得清
    auto hint=[&](const wchar_t* s, bool heavy = false){
        // heavy（HUD）不跟 ww 走 —— ww 是"长按提示"的透明度，静止时是 0，HUD 会被它挡掉
        int al = heavy ? 255 : ww;
        if (al <= 0 || islandH <= 2) return;
        // 2026-11-13：岛下方那块画布明明有空间，但 UpdateLayeredWindow 之后就是看不见（试过改 l、改坐标都不行）。
        // 实测画进岛内立刻可见 → 说明下方那块被系统裁掉了。HUD 改画在岛内底部，不挡主要内容。
        RECT hr = heavy ? RECT{ox + 12, oy + h - 25, ox + w - 10, oy + h - 5}
                        : RECT{ox, oy + h + 6, ox + w, oy + h + 6 + HINT_GAP - 8};
        if (!heavy)
        {
            int off[4][2] = {{-1,0},{1,0},{0,-1},{0,1}};
            for (int k = 0; k < 4; k++)
            {
                RECT r2 = hr;
                r2.left += off[k][0]; r2.right += off[k][0];
                r2.top  += off[k][1]; r2.bottom+= off[k][1];
                stamp(r2, s, hFontHint, RGB(0,0,0), DT_CENTER|DT_TOP|DT_SINGLELINE, al*3/4);
            }
        }
        else
        {
            // 2026-11-14：HUD 原来是 8 方向 2px 黑描边 + 10px 字，全糊成一坨看不清。
            // 改成：一条**只包住文字**的深色底条 + 1px 影 + 13px 白字。
            // 底条宽度按文字实测宽度算 —— 铺满整条会把右边的大时间压掉一截。
            // 迷你岛只有 150 宽，13px 一行 HUD 必然压到时间上 → 干脆不画（要看 HUD 就弹个大岛）。
            if (w < 300 || h < 60) return;
            HFONT hf = GetCachedFont(13, false);
            SIZE ts = { 0, 0 };
            SelectObject(Y, hf);
            GetTextExtentPoint32W(Y, s, (int)wcslen(s), &ts);
            int bw = ts.cx + 18;
            FillBoxPx(p, stride, width, height, ox + 6, oy + h - 27, ox + 6 + bw, oy + h - 5,
                      RGB(0, 0, 0), 130);
            RECT r2 = hr;
            r2.left += 1; r2.right += 1; r2.top += 1; r2.bottom += 1;
            stamp(r2, s, hf, RGB(0,0,0), DT_LEFT|DT_TOP|DT_SINGLELINE, 255);
        }
        stamp(hr, s, heavy ? GetCachedFont(13, false) : hFontHint,
              RGB(255,255,255), (heavy ? DT_LEFT : DT_CENTER)|DT_TOP|DT_SINGLELINE, al);
    };

    RECT shapeRect = {ox, oy, ox+w, oy+h};

    // ===== 播放器样式 =====
    // 放学《回家》在放（或在设置里试听）时，大岛不显示"下课了+时间"，而是变成播放器：
    // 顶上一行状态小字 + 歌名大字 + 右边一个圆形的播放/暂停键。
    // 我明确：只要一个最主要的播放/暂停键，不要歌词、不要进度条。
    // 判据里必须带 `bigH == PLAYER_H`：放学那一下大岛是按**普通高度**弹出来的，
    // 那一刻要正常显示「下课了」+几点，不能抢着画播放器（否则封面会撑出岛外）。
    if (ply && bigH == PLAYER_H && (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_BIG_OUT || islandMode == MODE_TO_BIG) && plyA > 0)
    {
        int pa = (int)plyA;                             // 过渡中 0→255，配合 ta 做交叉淡入淡出
        // 整体按"当前高度 / 播放器应有高度"缩放：弹出(islandMode= MODE_BIG_IN)是 0→1、变大(islandMode= MODE_TO_BIG)是 0.65→1、
        // 收回(islandMode= MODE_BIG_OUT)再缩回去 —— 这样封面和按钮不会在小岛上撑破。
        float k = (float)islandH / (float)bigH;
        if (k > 1.12f) k = 1.12f;
        if (k < 0.05f) k = 0.05f;

        int btnD  = (int)(PLAYER_BTN_D * k);  if (btnD  < 4) btnD  = 4;
        int cs    = (int)(COVER_S      * k);  if (cs    < 4) cs    = 4;
        int padL  = (int)(PLAYER_PAD_L * k);
        int padR  = (int)(PLAYER_PAD_R * k);
        int gap   = (int)(18 * k);
        // 播放键左边留给"两个小球"的宽度（约 2.7 个半径：两球 + 一点留白）
        // 球要占住中间那块空：半径到岛高的 30%（直径约 0.6 岛高），
        // 歌名区再收掉对应宽度，文字不会被压住。
        int ballR0 = (int)(h * 0.19);   // 0.30 太大了，会盖住播放键；0.19 直径约岛高 38%
        if (ballR0 < 6) ballR0 = 6;
        int ballW  = (int)(ballR0 * 3.2f) + (int)(12 * k);
        int ballGap2 = (int)(gap * 2.2f);   // 球和播放键之间留更宽的间隔

        int bx = ox + w - padR - btnD;                  // 按钮左边界（画布坐标）
        int by = oy + (h - btnD) / 2;
        plyBtn.left   = cnv + bx;                         // 命中用屏幕坐标：屏幕 x = 画布 x + n
        plyBtn.top    = by;                             // （y 不用加，窗口顶边就在屏幕顶边）
        plyBtn.right  = cnv + bx + btnD;
        plyBtn.bottom = by + btnD;

        // ① 左：专辑封面（没有 Home.jpg 就不画，右边内容自动往左补）
        if (!covPx) CoverLoad();
        int cx0 = ox + padL, cy0 = oy + (h - cs) / 2;
        if (CoverBlit(p, stride, width, height, cx0, cy0, cs, pa))
            cx0 += cs + gap;
        else
            cx0 = ox + 26;

        // ② 中：歌名 + 状态小字
        RECT tr = { cx0, oy, bx - ballGap2 - ballW, oy + h };
        if (tr.right < tr.left + 20) tr.right = tr.left + 20;
        HFONT fT = GetCachedFont(std::max(10, (int)(44 * k)), true);
        HFONT fS = GetCachedFont(std::max(7,  (int)(19 * k)), false);
        // 优先级：自己的《回家》 > 别的程序在放的音乐 > 空状态
        const wchar_t* song = L"《回家》";
        const wchar_t* sts  = !bgmPlay ? L"未在播放" : (bgmPause ? L"已暂停" : L"正在播放");
        RECT sr = { tr.left, oy + (int)(h * 0.14f), tr.right, oy + (int)(h * 0.46f) };
        RECT gr = { tr.left, oy + (int)(h * 0.46f), tr.right, oy + (int)(h * 0.92f) };
        RECT srh = sr, grh = gr;
        srh.left += 1; srh.top += 1; grh.left += 2; grh.top += 2;
        stamp(srh, sts,  fS, shadowColor, DT_LEFT|DT_VCENTER|DT_SINGLELINE, pa);
        stamp(sr,  sts,  fS, textColor,   DT_LEFT|DT_VCENTER|DT_SINGLELINE, pa);
        // 歌名太长就滚动（先停 1.5 秒，再匀速往左滚，滚完留个空隙循环）
        {
            SelectObject(Y, fT);
            SIZE ts = { 0, 0 };
            GetTextExtentPoint32W(Y, song, (int)wcslen(song), &ts);
            int availW = gr.right - gr.left;
            int off = 0;
            if (ts.cx > availW)
            {
                static const wchar_t* lastSong = NULL;
                static LONGLONG songT0 = 0;
                if (lastSong != song) { lastSong = song; songT0 = NowMs(); }
                LONGLONG el = NowMs() - songT0;
                const int HOLD = 1500, SPEED = 34;        // 停 1.5s，每秒 34px
                if (el > HOLD)
                {
                    int span = ts.cx + (int)(40 * k);      // 滚完留 40px 空隙
                    off = (int)(((el - HOLD) * SPEED / 1000) % span);
                }
                gClipRight = gr.right;                     // 超出歌名区的不画
            }
            RECT g2 = gr, g2h = grh;
            g2.left -= off; g2.right -= off;
            g2h.left -= off; g2h.right -= off;
            stamp(g2h, song, fT, shadowColor, DT_LEFT|DT_VCENTER|DT_SINGLELINE, pa);
            stamp(g2,  song, fT, textColor,   DT_LEFT|DT_VCENTER|DT_SINGLELINE, pa);
            gClipRight = 0;
        }

        // ③ 右：播放 / 暂停圆钮
        int ccx = bx + btnD/2, ccy = oy + h/2;
        FillDisc(p, stride, width, height, ccx, ccy, btnD/2, textColor, 46 * pa / 255);
        int gs = btnD * 42 / 100;
        if (bgmPause) FillPlayTri  (p, stride, width, height, ccx, ccy, gs, textColor, pa);
        else          FillPauseBars(p, stride, width, height, ccx, ccy, gs, textColor, pa);

        // ④ 播放键左边两个"贴在一起的小球"，跟着音乐呼吸（2026-10-18 按我要求从底部挪过来）
        // 能量来自 WASAPI 回环（MCI 拿不到 PCM），见 AmpThreadProc。
        if (pa > 40)
        {
            // 双包络：fast 跟节奏（约 80ms）、slow 记整体音压（1.2s）。
            // 差值 punch = 此刻比基准高多少 —— 音乐起伏大，punch 就大，球的变化也更明显。
            static float sFast[2] = { 0.0f, 0.0f }, sSlow[2] = { 0.0f, 0.0f };
            float raw = (float)InterlockedCompareExchange((volatile LONG*)&gAmpRaw, 0, 0) / 1000.0f;
            // 自适应增益：跟踪一个缓慢回落的峰值，用 raw/peak 归一化。
            // 不然柔和的人声段能量太低，固定的放大倍数会把它们全压成 0 —— 只剩鼓点在跳。
            static float peak = 0.08f;
            if (raw > peak) peak = raw;
            else peak *= 0.998f;                 // 约 6 秒回落到一半
            if (peak < 0.02f) peak = 0.02f;
            raw = raw / peak;
            if (raw > 1.0f) raw = 1.0f;
            if (bgmPause || !bgmPlay) raw = 0.0f;   // 暂停/没播：输入归零，但平滑照跑 → 慢慢收回去
            LONGLONG nowm = NowMs();
            static LONGLONG lastm = 0;
            float dt = lastm ? (float)(nowm - lastm) / 1000.0f : 0.016f;
            if (dt > 0.2f) dt = 0.2f;
            lastm = nowm;
            for (int i = 0; i < 2; i++)
            {
                // 两个球的快包络时间常数不同 → 一个跟得紧、一个懒一点，天然错开
                const float tFast = (i == 0) ? 0.050f : 0.080f;   // 再快一点，柔歌的连音也能跟上
                float kf = 1.0f - expf(-dt / tFast);
                float ks = 1.0f - expf(-dt / 1.2f);
                sFast[i] += (raw - sFast[i]) * kf;
                sSlow[i] += (raw - sSlow[i]) * ks;
            }

            // 节拍脉冲：读到就清零，避免一直亮着
            static float beatPulse = 0.0f;
            beatPulse *= 0.86f;                                  // 约 250ms 衰减完
            if (InterlockedExchange(&gBeat, 0) > 500) beatPulse = 1.0f;
            int bpmNow = (int)InterlockedCompareExchange(&gBpm, 0, 0);

            double tt = nowm / 1000.0;
            // 两个球的组中心：贴在播放键左边
            int gc = bx - ballGap2 - ballW / 2;   // 往中间靠：离播放键远一点，放大时不会压到按钮
            int gy = oy + h / 2;
            // 圆心间距 = 1.55r：有一段是重叠贴住的（这是我要的"贴合"）
            int sep = (int)(ballR0 * 1.55f);
            for (int i = 0; i < 2; i++)
            {
                float f = sFast[i];                       // 此刻音量
                float punch = f - sSlow[i];               // 比基准高出多少 = 节奏起伏
                if (punch < 0.0f) punch = 0.0f;
                // 基础 1.0：音量贡献 0~0.30（人声段也有明显变化），起伏再叠最多约 0.15
                double grow = 1.0 + 0.30 * f + 0.9 * punch;
                // 节拍：数得出 BPM 时，每一拍额外顶一下 —— 这才是"跟着节奏"而不是"跟着音量"
                if (bpmNow) grow += 0.14 * beatPulse;
                if (grow > 1.42) grow = 1.42;             // 封顶，别撑破布局
                int r = (int)(ballR0 * grow);
                if (r < 4) r = 4;
                // 极轻的上下浮动，两个球反相 —— 只是让它活，不抢戏
                int dy = (int)((f * 1.4 + punch * 3.0) * sin(tt * 1.1 + i * 3.14));
                int cxx = gc + (i == 0 ? -sep / 2 : sep / 2);
                // 重叠区被 BlendPx 叠两次自然加深，正好是贴住的那块
                // 亮度也跟着律动走：静音 0.23 → 人声约 0.45 → 高潮能到 0.62
                // （我要的"变大时也更亮一点"，但别亮到发光）
                int al = (int)((58 + 78 * f + 120 * punch) * pa / 255.0);
                if (al > 186) al = 186;   // 双色以后可以再明显一点，不然在深色底上偏灰
                // 颜色：主球用封面主色、副球用它的补色（vivo 原子播放器那种双色）。
                // 后期加歌只要换封面，颜色自动跟着变，不用一张张配。
                COLORREF bc = (i == 0) ? covMainColor : covAltColor;
                FillEllipseAA(p, stride, width, height, cxx, gy + dy, r, r, bc, al, false);
            }
        }

        // 只有"播放器彻底接管了"才提前收工；淡入途中要接着往下画，
        // 让「下课了」那套普通内容（用 ta 控制透明度）跟播放器交叉淡入淡出。
        // islandMode==MODE_BIG_HOLD 表示变身已经结束，播放器该独占了。
        // 只看 plyA>=255 不够稳：plyA 是插值出来的，某些帧会卡在 254.x，
        // 结果大岛文字接着画上去把播放器盖住（自检时抓到的，画面里还有个球飘在岛外）。
        if (plyA >= 250.0f || islandMode == MODE_BIG_HOLD)
        {
            hint(L"长按关闭播放器");
            return;
        }
    }

    // ===== 隐私提示：左边一个自绘图标（麦克风/摄像头），右边写字 =====
    // 我要的版式就是"左图标 + 右文字"；图标和文字一起随岛长大、跟着 ta 一起淡入淡出。
    if (hh && privKind && !ply)
    {
        int pa = (int)(255.0f * std::max(0.0f, 1.0f - vv * 2.0f) * (ta / 255.0f));
        if (pa <= 0) return;
        float k = (float)islandH / (float)ISLAND_HEIGHT;      // 弹出/收回时按岛高整体缩放
        if (k > 1.15f) k = 1.15f;
        if (k < 0.05f) k = 0.05f;
        int nIcon = (privKind == 3) ? 2 : 1;
        int isz  = (int)(PRIV_ICON_W * k); if (isz < 5) isz = 5;
        int padL = (int)(PRIV_PAD_L * k);
        int gap  = (int)(PRIV_GAP * k);
        int igap = (int)(10 * k);
        int ix = ox + padL;
        int iy = oy + (h - isz) / 2;
        for (int kk = 0; kk < nIcon; kk++)
        {
            // kind==1 只麦克风、==2 只摄像头、==3 两个并排（先麦克风后摄像头）
            int one = (privKind == 3) ? (kk == 0 ? 1 : 2) : privKind;
            if (one == 1) DrawMicIcon(p, stride, width, height, ix, iy, isz, textColor, pa);
            else          DrawCamIcon(p, stride, width, height, ix, iy, isz, textColor, pa);
            ix += isz + igap;
        }
        ix += gap - igap;
        HFONT fP = GetCachedFont(std::max(12, (int)(46 * k)), true);
        RECT tr = { ix, oy, ox + w - 18, oy + h };
        if (tr.right < tr.left + 20) tr.right = tr.left + 20;
        RECT sh = tr; sh.top += 2; sh.left += 2;
        stamp(sh, gg, fP, shadowColor, DT_LEFT|DT_VCENTER|DT_SINGLELINE, pa);
        stamp(tr, gg, fP, textColor,   DT_LEFT|DT_VCENTER|DT_SINGLELINE, pa);
        return;
    }

    // 两端都是时间时只挪位置换字号，不能淡出淡入（会看着闪）→ 全程不透明、排版随 vv 插值
    bool tBig  = !hh;
    bool tMini = nt ? true : !pp;   // 迷你岛永远显示时间；小岛只在课间显示倒计时

    // 3a) 大岛文字（变身时逐渐淡出）。ta 是"两段式"的总透明度倍率，平时恒 255、不影响任何既有动画
    int aBig = (int)(255.0f * std::max(0.0f, 1.0f - vv*2.0f) * (ta / 255.0f));
    if (tBig && tMini)
    {
        // 时间层：透明度恒定，位置从"大岛排版"(下方 70% 区) 连续挪到"小岛排版"(整块居中)
        RECT tr = { shapeRect.left, oy + (int)((float)h * 0.3f * (1.0f - vv)),
                    shapeRect.right, oy + h };
        RECT ts = tr; ts.left += 2; ts.top += 2; ts.right += 2; ts.bottom += 2;
        // 迷你岛静止后是**整块一起淡**：背景靠逐像素 alpha 淡，这行字也得跟着淡
        // （不然就是"背景透明的、字却死亮"，不合套）。
        int tA = ta;
        if (nt) tA = ta * nv / 255;
        // 2026-11-12 我要求把"检测背景亮度自动换字色"整套删掉：
        // 它每秒重采一次，背景亮度在 148 附近抖的时候，字的颜色和透明度会来回跳，看着一闪一闪。
        // 现在统一跟背景一起淡，不再看背景脸色。
        // 电表式翻页（2026-11-23 用户）：分钟跳变那一拍，变化的组才滚
        // （HH/MM 各自独立，59→00 两段一起翻；260ms）。大岛/迷你岛共用分支和状态 —— 都是 HH:MM。
        int anyFlipB = 0;
        drawTimeFlip(tr, timeStr, g_fBCur, g_fBOld, g_fBT0, &g_fBN, 8, sp ? (secJump ? 1 : 180) : 260,
                     hFontLarge, shadowColor, textColor,
                     DT_CENTER|DT_VCENTER|DT_SINGLELINE, tA, &anyFlipB);
        g_flipAnyBig = anyFlipB;

        if (showInfo && aBig > 0)     // 顶部那行小标签（上课了/下课了/时间到！）仍按 aBig 淡出
        {
            // 顶行永远显示"事件"本身（上课了/下课了/时间到！）——
            // 节日祝福不在这里插队：那样会把"下课了"顶掉，跟"先显示下课、再出祝福"的两段式打架
            wchar_t infoStr[32];
            if (infoCustom[0]) wcscpy_s(infoStr, infoCustom);
            else AlarmLabel(M, infoStr);
            // 课表模式：靠左 + 左内边距（半圆半径 + 18），别贴着圆弧
            int   padL = schedMode ? (h / 2 + 18) : 0;
            DWORD al   = schedMode ? DT_LEFT : DT_CENTER;
            RECT infoRect={shapeRect.left + padL, oy, shapeRect.right - (padL ? 8 : 0), oy+(int)(h*0.28)};
            RECT infoSh=infoRect; infoSh.left+=1;infoSh.top+=1;infoSh.right+=1;infoSh.bottom+=1;
            stamp(infoSh,infoStr,hFontSmall,shadowColor,al|DT_TOP|DT_SINGLELINE,aBig);
            stamp(infoRect,infoStr,hFontSmall,(Col().on && Col().set[2])?Col().c[2]:textColor,al|DT_TOP|DT_SINGLELINE,aBig);
        }
    }
    else if (aBig > 0)
    {
        // 另一端是消息或倒计时 → 两条不同的文字共用同一行，只能照旧交叉渐变
        RECT textRect;
        int   padL2 = schedMode ? (h / 2 + 18) : 0;
        DWORD al2   = schedMode ? DT_LEFT : DT_CENTER;
        if(showInfo) textRect={shapeRect.left + padL2, oy+(int)(h*0.3), shapeRect.right - (padL2 ? 8 : 0), oy+h};
        else         textRect=shapeRect;
        RECT shRect=textRect; shRect.left+=2;shRect.top+=2;shRect.right+=2;shRect.bottom+=2;
        const wchar_t* bigStr = hh ? gg : timeStr;
        bool rolled = false;
        if (!hh)
        {
            // 时间数字"滚上去"（2026-11-05）：旧数字上移淡出、新数字从下方上来。
            // 之前以为 stamp 会互相擦 —— 其实它清的是临时缓冲 aa，CompositeGlyph 是累加到 p 的，
            // 多次调用只会叠加。所以这里可以放心画两遍。
        // 电表式翻页（2026-11-23）：变化的组才滚；状态与大岛/迷你岛共用（都是 HH:MM）。
        // 旧版 30px 短滚 + 死定时器 SetTimer(79) 一并清掉 —— 79 挂在 hMain 上
        // 但岛窗口过程没有 case 79，强制重绘从来没生效过（一直靠天空重绘兜底）。
        int anyFlipB2 = 0;
        drawTimeFlip(textRect, timeStr, g_fBCur, g_fBOld, g_fBT0, &g_fBN, 8, 280,
                     hFontLarge, shadowColor, textColor,
                     DT_CENTER|DT_VCENTER|DT_SINGLELINE, aBig, &anyFlipB2);
        g_flipAnyBig = anyFlipB2;
        rolled = true;   // 时间文字（含静止组）已全部由 drawTimeFlip 画过，下面的通用绘制跳过
        }
        // P2：原地换字的交叉渐变（旧字 → 新字，260ms）
        if (!rolled && g_swapT0 && g_prevBig[0])
        {
            double pt2 = (double)(NowMs() - g_swapT0) / 260.0;
            if (pt2 >= 1.0) { g_swapT0 = 0; g_prevBig[0] = 0; }
            else
            {
                rolled = true;
                int aOld = (int)(aBig * (1.0 - pt2));
                int aNew = (int)(aBig * pt2);
                // 旧字按它原来的位置画（大岛的大字一直是居中的）
                RECT oc = shapeRect, os = shapeRect;
                os.left += 2; os.top += 2; os.right += 2; os.bottom += 2;
                stamp(os, g_prevBig, hFontLarge, shadowColor, DT_CENTER|DT_VCENTER|DT_SINGLELINE, aOld);
                stamp(oc, g_prevBig, hFontLarge, textColor,   DT_CENTER|DT_VCENTER|DT_SINGLELINE, aOld);
                stamp(shRect, bigStr, hFontLarge, shadowColor, al2|DT_VCENTER|DT_SINGLELINE, aNew);
                stamp(textRect, bigStr, hFontLarge, textColor, al2|DT_VCENTER|DT_SINGLELINE, aNew);
            }
        }
        if (!rolled)
        {
            stamp(shRect,bigStr,hFontLarge,shadowColor,al2|DT_VCENTER|DT_SINGLELINE,aBig);
            stamp(textRect,bigStr,hFontLarge,textColor,al2|DT_VCENTER|DT_SINGLELINE,aBig);
        }

        // 2026-11-13：课表岛漏了顶行。
        // 原来判据是 `showInfo && !hh` —— 消息岛 hh=true，整个顶行直接跳过；
        // 而且进来也只查 AlarmLabel(M)，消息岛的 M 是 0，查出来是空串。
        // ShowMessageIsland 明明把 small 存进了 infoCustom（"下节课是"），白存了。
        // 所以：课表模式单独放行，并且优先用 infoCustom。
        if(showInfo && (!hh || schedMode)){
            // 顶行永远显示"事件"本身（上课了/下课了/时间到！）——
            // 节日祝福不在这里插队：那样会把"下课了"顶掉，跟"先显示下课、再出祝福"的两段式打架
            wchar_t infoStr[32];
            if (infoCustom[0]) wcscpy_s(infoStr, infoCustom);
            else AlarmLabel(M, infoStr);
            // 课表模式：靠左 + 左内边距（半圆半径 + 18），别贴着圆弧
            int   padL = schedMode ? (h / 2 + 18) : 0;
            DWORD al   = schedMode ? DT_LEFT : DT_CENTER;
            RECT infoRect={shapeRect.left + padL, oy, shapeRect.right - (padL ? 8 : 0), oy+(int)(h*0.28)};
            RECT infoSh=infoRect; infoSh.left+=1;infoSh.top+=1;infoSh.right+=1;infoSh.bottom+=1;
            stamp(infoSh,infoStr,hFontSmall,shadowColor,al|DT_TOP|DT_SINGLELINE,aBig);
            stamp(infoRect,infoStr,hFontSmall,(Col().on && Col().set[2])?Col().c[2]:textColor,al|DT_TOP|DT_SINGLELINE,aBig);
        }
    }

    // 3b) 小岛文字（倒计时 / 当前时间），变身时逐渐淡入
    //     两端都是时间时上面已经画过了（不透明），这里就别重画，否则会叠出重影
    int aMini = (int)(255.0f * std::max(0.0f, vv*2.0f - 1.0f) * (ta / 255.0f));
    if (!(tBig && tMini) && aMini > 0)
    {
        wchar_t miniStr[48];
        wchar_t cdTime[16] = {0};
        if (pp && !nt)
        {
            LONGLONG left = rr - NowMs();
            int sec = (int)(left / 1000);
            if (sec < 0) sec = 0;
            swprintf_s(cdTime, L"%02d:%02d", sec/60, sec%60);
            swprintf_s(miniStr, L"%s %s", g_cdLabel, cdTime);
        }
        else miniStr[0] = 0;   // 没有课间倒计时就不画字（"仅时间小岛"这个老样式已废弃）
        if (miniStr[0])
        {
        // 最后 60 秒进"红区"：时间变红，提醒该收尾了（我明确不要跳动）
        COLORREF cdCol = (Col().on && Col().set[3]) ? Col().c[3] : textColor;
        if (pp && !nt)
        {
            LONGLONG leftMs = rr - NowMs();
            if (leftMs > 0 && leftMs <= 60000) cdCol = RGB(255, 76, 76);
        }
        // 电表式翻页（2026-11-23 用户确认：真·翻页钟，每秒一翻）——
        // 标签不动；时间 "MM:SS" 按组翻：只有秒变只翻秒，分秒都变分组齐翻（180ms）。
        // 布局：label + 空格 + 时间，整体居中（和原来整串居中一致）。
        SelectObject(Y, hFontLarge);
        SIZE wl={}, wsp={}, wt2={};
        GetTextExtentPoint32W(Y, g_cdLabel, (int)wcslen(g_cdLabel), &wl);
        GetTextExtentPoint32W(Y, L" ", 1, &wsp);
        GetTextExtentPoint32W(Y, cdTime, (int)wcslen(cdTime), &wt2);
        int tot = wl.cx + wsp.cx + wt2.cx;
        int mx0 = shapeRect.left + ((shapeRect.right - shapeRect.left) - tot) / 2;
        RECT rl  = { mx0, shapeRect.top, mx0 + wl.cx, shapeRect.bottom };
        RECT rt2 = { mx0 + wl.cx + wsp.cx, shapeRect.top, mx0 + tot, shapeRect.bottom };
        RECT msl = rl; msl.left += 2; msl.top += 2; msl.right += 2; msl.bottom += 2;
        stamp(msl, g_cdLabel, hFontLarge, shadowColor, DT_LEFT|DT_VCENTER|DT_SINGLELINE, aMini);
        stamp(rl,  g_cdLabel, hFontLarge, cdCol,       DT_LEFT|DT_VCENTER|DT_SINGLELINE, aMini);
        int anyFlipC = 0;
        drawTimeFlip(rt2, cdTime, g_fCCur, g_fCOld, g_fCT0, &g_fCN, 8, 180,
                     hFontLarge, shadowColor, cdCol,
                     DT_CENTER|DT_VCENTER|DT_SINGLELINE, aMini, &anyFlipC);
        g_flipAnyCd = anyFlipC;
        }
    }

    // 3c) 岛下方那行提示：HUD 开着的时候，这行拿来做调试信息
    extern bool  g_hud;
    extern float g_speedDbg;
    if (g_hud)
    {
        wchar_t hb[128];
        // 岛只有 150-424 宽，长文案会被裁；用短标签
        swprintf_s(hb, L"M%d  %d×%d  %.1fx", islandMode, w, h, g_speedDbg);
        hint(hb, true);           // HUD 用粗描边，浅桌面上也看得清
    }
    else hint((ply && bigH == PLAYER_H) ? L"长按关闭播放器" : L"长按关闭常驻岛");

    // 临时：每秒结算一次帧率
    {
        LONGLONG n2 = NowMs();
        if (g_fpsT0 == 0) g_fpsT0 = n2;
        if (n2 - g_fpsT0 >= 1000)
        {
            g_fpsVal = g_fpsCnt * 1000.0 / (double)(n2 - g_fpsT0);
            g_fpsCnt = 0;
            g_fpsT0  = n2;
        }
    }
}

// ===== 副岛动画推进 + API（2026-11-21）=====
// 副岛滑到迷你岛位后，原地切成真迷你岛（不弹跳、不从屏幕上方重演）
static void EnterNotchInPlace()
{
    nt = true; nv = 255; na = NowMs(); ai = -1;
    pp = false; hh = false; hintVisible = false; ww = 0;
    islandW = NOTCH_WIDTH; islandH = NOTCH_HEIGHT;
    islandY = NOTCH_Y; islandX = (B - islandW) / 2;
    vv = 1.0f; sf = 0.0f; sf0 = 0.0f; sf1 = 0.0f;
    bigH = ISLAND_HEIGHT; bigW = NOTCH_WIDTH;
    islandMode = MODE_NOTCH_HOLD;
    ComputeCanvasSize();
    PrepareBackdropBeforeShow();
    UpdateIslandDisplay(hMain, 1.0f, 255);
}

static void SideTick()
{
    // V1.3：动画逻辑搬进 sideanim.dll，这里只转发 + 主动重绘
    LONGLONG nowm = NowMs();
    int moving = SideAnim_Tick(nowm, islandX, islandY, islandW, islandH);
    if (SideAnim_OccupyingMoving()) moving = 1;
    if (moving && hMain) UpdateIslandDisplay(hMain, 1.0f, 255);
    // 副岛并回迷你岛：滑到位、主岛也收干净了，就切成真迷你岛（副岛末段自己淡出）
    if (g_mgOn)
    {
        if (islandMode == MODE_IDLE) SideAnim_MergeGo();
        int mp = SideAnim_MergeP();
        if (mp >= 970 && islandMode == MODE_IDLE)
        {
            SideAnim_MergeAbort();   // 真刘海上来前先把副岛撤干净，别留约 20ms 的半透明叠影
            EnterNotchInPlace();
            g_mgOn = false;
        }
        else if (mp < 0)
        {
            if (islandMode == MODE_IDLE) EnterNotchInPlace();
            g_mgOn = false;
        }
    }
    // G4 停靠态（倒计时收回、副岛占主岛位成小迷你岛）：每分钟重绘一次让 HH:MM 走字
    static int s_dockMin = -1;
    if (SideAnim_Occupying())
    {
        SYSTEMTIME st; GetLocalTime(&st);
        if (st.wMinute != s_dockMin) { s_dockMin = st.wMinute; if (hMain) UpdateIslandDisplay(hMain, 1.0f, 255); }
    }
    else s_dockMin = -1;
    // 2026-11-29：只要还有副岛（尤其停靠中的），窗口就必须可见 —— 补一道保险
    if ((SideAnim_Occupying() || SideAnim_Active()) && hMain && !IsWindowVisible(hMain))
        ShowWindow(hMain, SW_SHOW);
    // 2026-11-29：停靠的副岛被点开、滑回副位之后，窗口得自己收起来
    //（MINI_OUT 收尾时为了显示副岛没藏窗口，这里补一刀）
    if (!SideAnim_Active()) g_docked = false;      // 副岛全没了 → 解除停靠锁
    if (islandMode == MODE_IDLE && !SideAnim_Active() && hMain && IsWindowVisible(hMain))
        ShowWindow(hMain, SW_HIDE);
}

// 找一个空槽：右优先，右边占了用左边；都被占则顶掉最旧的（用户：同时来 3 条顶掉最旧）
static int SideFindSlot()
{
    if (g_side[0].kind == SIDE_NONE) return 0;
    if (g_side[1].kind == SIDE_NONE) return 1;
    return (g_side[0].bornMs <= g_side[1].bornMs) ? 0 : 1;
}

// 显示一个副岛（kind=内容类型，msg=消息文字）—— 转发到 DLL
static void SideShow(int kind, const wchar_t* msg)
{
    if (kind == SIDE_PLAYER && !covPx) CoverLoad();   // 播放器副岛要确保封面已加载
    SideAnim_Show(kind, msg);
}

// 指定槽位显示（测试中心用）：slot 0=右 1=左
static void SideShowAt(int kind, int slot, const wchar_t* msg = NULL)
{
    if (kind == SIDE_PLAYER && !covPx) CoverLoad();
    SideAnim_ShowAt(kind, slot, msg);
}

// 收起一个副岛（带动画）；kind=-1 表示全收 —— 转发到 DLL
static void SideHide(int kind)
{
    SideAnim_Hide(kind);
}

// 2026-11-29（用户）：倒计时一弹，副岛（实时时间）必须跟着出现在旁边；已经有了就不重复加。
// 这套和"副岛走天空背景"配套：副岛显示的是主岛同一块天空的延续，不会有第二个太阳。
static void SideShowTimeIfNeeded()
{
    if (SideAnim_Kind(0) == SA_TIME || SideAnim_Kind(1) == SA_TIME) return;
    SideShow(SIDE_TIME, NULL);
}

// 副岛几何：高度与主岛一致，右优先、左其次，圆形/胶囊按内容 =====
// ===== 副岛几何/绘制：全部走 sideanim.dll =====
// DLL 内部算三段式形变 + 圆角 + 影子桥；主程序只取矩形、画文字。
static void SideGeom(int i, int* sx, int* sy, int* sw, int* sh)
{
    int rects[2][4], cnt = 0;
    SideAnim_GetRects(rects, &cnt);
    // i 是"第几个非空副岛"的序号（跟 DLL 内部遍历顺序一致）
    int idx = 0;
    for (int k = 0; k < 2; k++)
    {
        if (SideAnim_Kind(k) == SA_NONE) continue;
        if (idx == i) { *sx = rects[k][0]; *sy = rects[k][1]; *sw = rects[k][2]; *sh = rects[k][3]; return; }
        idx++;
    }
    *sx = *sy = 0; *sw = *sh = 0;
}

// 画副岛 + 影子桥：DLL 画底板/封面/桥，主程序画文字（字体句柄留在主程序）
static void DrawSideIslands(BYTE* p, int stride, int cw, int ch, int cnv)
{
    if (!SideAnim_Active()) return;
    // DLL 画底板 + 影子桥 + 播放器封面
    const BYTE* cov = covPx ? (const BYTE*)covPx : NULL;
    // 2026-11-29：副岛走天空背景时不要金色影子桥（压在天空上很怪）
    SideAnim_SetNoBridge(sky.on ? 1 : 0);
    SideAnim_Draw(p, stride, cw, ch, cnv,
                  islandX, islandY, islandW, islandH, cov, COVER_S);

    // 2026-11-29（用户）：副岛 = 主岛这扇窗"往两边延伸出来的一截"，跟主岛共用同一块天空。
    // 做法：不管 DLL 画了多深的底板，直接用 SkyPixel 按**绝对坐标**重铺一遍 —— 太阳/月亮/云
    // 都按位置只出现一次，所以不会有两个太阳；天气（阴/雨/雪）自然也跟着主岛。
    // 只处理"时间副岛"；播放器副岛有封面，保持原样。
    if (sky.on)
    {
        int sr[2][4], sc = 0;
        SideAnim_GetRects(sr, &sc);
        int idxOf[2] = { -1, -1 }, seen2 = 0;
        for (int k = 0; k < 2; k++)
        {
            if (SideAnim_Kind(k) == SA_NONE) continue;
            if (seen2 < sc) idxOf[k] = seen2;
            seen2++;
        }
        double dim = (0.25 + 0.70 * skyBr / 100.0);
        int mgS = SideAnim_MergeSlot();
        for (int k = 0; k < 2; k++)
        {
            if (SideAnim_Kind(k) != SA_TIME || idxOf[k] < 0) continue;
            int ma = (k == mgS) ? SideAnim_MergeAlpha(k) : 255;
            if (ma <= 0) continue;
            int sx = sr[idxOf[k]][0], sy = sr[idxOf[k]][1], sw = sr[idxOf[k]][2], sh = sr[idxOf[k]][3];
            if (sw < 8 || sh < 8) continue;
            int rad = (sw < sh ? sw : sh) / 2;
            int y0 = sy; if (y0 < 0) y0 = 0;
            int y1 = sy + sh; if (y1 > ch) y1 = ch;
            for (int yy = y0; yy < y1; yy++)
            {
                BYTE* row = p + (size_t)yy * stride * 4;
                for (int xx = sx; xx < sx + sw; xx++)
                {
                    int cx2 = xx - cnv;
                    if (cx2 < 0 || cx2 >= cw) continue;
                    float cvg = ShapeCoverage(xx - sx, yy - sy, sw, sh, rad, rad, NULL);
                    if (cvg <= 0.0f) continue;
                    BYTE* q = row + (size_t)cx2 * 4;
                    int pa = (int)(cvg * 255.0f + 0.5f);
                    if (k == mgS)
                    {
                        pa = pa * ma / 255;
                        if (pa < 24) continue;      // 淡出段：让下面的 DLL 底板自己收
                    }
                    else if (pa < 24) { q[0] = q[1] = q[2] = q[3] = 0; continue; }   // 清掉 DLL 底板的边缘残留
                    int R, G2, B;
                    SkyPixel(sky, cx2, yy, &R, &G2, &B);
                    R = (int)(R * dim); G2 = (int)(G2 * dim); B = (int)(B * dim);
                    SkyDrawMoon(sky, cx2, yy, &R, &G2, &B);
                    if (R > 255) R = 255; if (G2 > 255) G2 = 255; if (B > 255) B = 255;
                    q[0] = (BYTE)((B * pa + 127) / 255);
                    q[1] = (BYTE)((G2 * pa + 127) / 255);
                    q[2] = (BYTE)((R * pa + 127) / 255);
                    q[3] = (BYTE)pa;
                }
            }
        }
    }

    // 主程序画文字（时间副岛=实时时间，消息副岛=消息），跨 DLL 不传字体
    // 2026-11-30 用户：副岛实时时间字太小太细 → 跟主岛走同一套字号（0.62×高）并加粗；
    // 并回迷你岛时字号再插到迷你岛那一档，交接处不跳。
    int rectsPre[2][4], cntPre = 0;
    SideAnim_GetRects(rectsPre, &cntPre);
    int sideH = (cntPre > 0 && rectsPre[0][3] > 4) ? rectsPre[0][3] : 56;
    HFONT fSide = GetCachedFont(std::min(34, std::max(13, (int)(sideH * 0.54f))), false);
    int fsNotch = 0;
    int mgSlot = SideAnim_MergeSlot();
    HDC ydc = Y;
    HGDIOBJ oldF = SelectObject(ydc, fSide);
    int rects[2][4], cnt = 0;
    SideAnim_GetRects(rects, &cnt);
    for (int slot = 0; slot < 2; slot++)
    {
        int kind = SideAnim_Kind(slot);
        // 播放器副岛：未展开时封面已经画了；展开成大岛时补一行字幕
        bool playerCaption = (kind == SA_PLAYER && SideAnim_Occupying());
        if (kind == SA_NONE || (kind == SA_PLAYER && !playerCaption)) continue;
        // 找这个 slot 在 rects 里的序号
        int idx = -1, seen = 0;
        for (int k = 0; k < 2; k++)
        {
            if (SideAnim_Kind(k) == SA_NONE) continue;
            if (k == slot) { idx = seen; break; }
            seen++;
        }
        if (idx < 0 || idx >= cnt) continue;
        int sx = rects[idx][0], sy = rects[idx][1], sw = rects[idx][2], sh = rects[idx][3];

        SelectObject(ydc, fSide);
        if (kind == SA_TIME)
        {
            int fsT = (int)(sh * 0.62f + 0.5f);
            if (fsT < 14) fsT = 14;
            if (fsT > 50) fsT = 50;
            if (slot == mgSlot)
            {
                if (!fsNotch) fsNotch = (int)(NotchFontRef() * 0.62f + 0.5f);
                int mp = SideAnim_MergeP(); if (mp < 0) mp = 1000;
                float me = easeInOutCubic(mp / 1000.0f);
                fsT = (int)(fsT + (fsNotch - fsT) * me + 0.5f);
            }
            SelectObject(ydc, GetCachedFont(fsT, true));
        }

        // 展开的播放器：先在右侧画播放/暂停圆钮（跟正常音乐岛同款）
        if (playerCaption && sh > 20)
        {
            int d = sh - 20; if (d > 52) d = 52;
            int bx = sx - cnv + sw - d - 8;                 // 靠右
            int by = sy + (sh - d) / 2;
            FillDisc(p, stride, cw, ch, bx + d/2, by + d/2, d/2, RGB(255,225,140), 60);
            int gs = d * 42 / 100;
            if (bgmPause) FillPlayTri (p, stride, cw, ch, bx+d/2, by+d/2, gs, RGB(255,225,140), 255);
            else          FillPauseBars(p, stride, cw, ch, bx+d/2, by+d/2, gs, RGB(255,225,140), 255);
        }

        wchar_t txt[128];
        if (kind == SA_TIME)
        {
            SYSTEMTIME st2; GetLocalTime(&st2);
            swprintf_s(txt, L"%02d:%02d", st2.wHour, st2.wMinute);
        }
        else if (playerCaption)
        {
            swprintf_s(txt, L"%s · 回家", bgmPause ? L"已暂停" : L"正在播放");
        }
        else { SideAnim_GetMsg(slot, txt, 128); }
        if (!txt[0]) continue;

        RECT r = { sx - cnv, sy, sx - cnv + sw, sy + sh };
        if (playerCaption)
        {
            // 跟正常音乐岛一样：封面在左（占约一个岛高），字幕居中，右边留给开关
            int coverW = sh - 8;
            int btnW   = sh - 20;
            r.left   = sx - cnv + coverW + 14;
            r.right  = sx - cnv + sw - btnW - 14;
            if (r.right < r.left + 10) r.right = r.left + 10;
        }
        SIZE ts = {0,0};
        GetTextExtentPoint32W(ydc, txt, (int)wcslen(txt), &ts);
        int rh = r.bottom - r.top;                         // 用 r 自己的高度，不是整岛 sh
        int x0 = r.left + (r.right - r.left - ts.cx) / 2;  // 在文字区里居中
        int y0 = r.top + (rh - ts.cy) / 2;
        int x1 = x0 + ts.cx, y1 = y0 + ts.cy;
        x0 -= 3; y0 -= 3; x1 += 3; y1 += 3;
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
        if (x1 > cw) x1 = cw; if (y1 > ch) y1 = ch;
        if (x1 <= x0 || y1 <= y0) continue;
        for (int yy = y0; yy < y1; yy++)
            memset(aa + (size_t)yy * stride * 4, 0, (size_t)cw * 4);
        DrawTextW(ydc, txt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        GdiFlush();
        int fa = SideAnim_MergeAlpha(slot);
        if (fa < 0) fa = 255;
        CompositeGlyph(p, (BYTE*)aa, stride, x0, y0, x1, y1, RGB(255, 225, 140), fa);
    }
    SelectObject(ydc, oldF);
}
// 把画布内容提交给窗口
#ifdef TEST_PERF
// 第 7 项：动画抖动的取证工具。只回答一个问题 —— 一帧的时间到底花在哪。
// 7 个环节：draw(主岛) / below(下面的原岛) / fade(淡出中的AI岛) / bub(消息岛)
//          / alpha(逐像素补alpha) / pos(SetWindowPos) / ulw(UpdateLayeredWindow)
static LARGE_INTEGER pfFreq;
static LARGE_INTEGER pfQ[10];
static double pfAcc[9];
static int    pfFrames = 0;
static bool   pfInit = false;

static void PfFlush(int jj, int ai, int nb)
{
    if (!pfInit) { QueryPerformanceFrequency(&pfFreq); pfInit = true; }
    for (int i = 0; i < 7; i++)
        pfAcc[i] += (double)(pfQ[i + 1].QuadPart - pfQ[i].QuadPart) * 1000.0 / (double)pfFreq.QuadPart;
    ++pfFrames;
    if (pfFrames < 30) return;

    double tot = 0.0;
    for (int i = 0; i < 7; i++) tot += pfAcc[i];
    FILE* f = fopen("D:/aab/perf.log", "a");
    if (f)
    {
        fprintf(f, "islandMode=%d ai=%d bub=%d n=%d | draw=%.2f below=%.2f fade=%.2f bubd=%.2f alpha=%.2f pos=%.2f ulw=%.2f | total=%.2f\n",
                jj, ai, nb, pfFrames,
                pfAcc[0] / 30, pfAcc[1] / 30, pfAcc[2] / 30, pfAcc[3] / 30,
                pfAcc[4] / 30, pfAcc[5] / 30, pfAcc[6] / 30, tot / 30);
        fclose(f);
    }
    for (int i = 0; i < 7; i++) pfAcc[i] = 0;
    pfFrames = 0;
}
#define PF_MARK(i) QueryPerformanceCounter(&pfQ[i])
#else
#define PF_MARK(i)
#endif

void UpdateIslandDisplay(HWND hWnd, float scale, BYTE alpha)
{
    (void)scale; (void)alpha;
#ifdef PERF_LOG
    LONGLONG _pfDraw = PerfUs();
#endif
    if (islandW < 2 || islandH < 2) return;
    // ★★ 2026-11-23 修"测试时一秒一帧"（真凶）★★
    // 原来 cnv = islandX - reserve，而变身动画(MODE_TO_MINI/BIG_IN...)里 islandX 每帧插值变化
    // → cnv 每帧变 → EnsureBuffers 每帧 DeleteObject/CreateDIBSection×2/CreateCompatibleDC×2
    // → 全画布重建，测试中心连点全触发变身，就卡成幻灯片（实测 CPU 才 5%，是反复分配不是算不过来）。
    // 现在画布【固定】：以屏幕中心为锚，宽高一次定死，islandX 怎么变都不重建 DIB。
    // 分两档：平时小/迷你岛用小画布(轻)，大岛/播放器/有副岛才用大画布。
    // 关键：档位只由"岛形态"决定，不看 islandX —— 动画期间 islandX 每帧变但档位不变，就不重建。
    // ★★ 2026-11-23 卡顿根治之二：这里不再管画布尺寸 ★★
    // 原来：按 islandW>400 分 520/150 和 1120/200 两档，每帧重算 —— 变身中途 islandW
    // 一跨 400 就地重建画布+改窗口，是"每点一次卡一下"的直接元凶。
    // 现在：cw/ch/cnv 全部归 ComputeCanvasSize 管（地板 1120×200，弹出第一帧定型，
    // 变身/hold 全程不变）。这里只兜底"画布比屏幕还宽"的极端情况。
    if (cw > B) { cw = B; cnv = 0; }
    if (!EnsureBuffers()) return;

    PF_MARK(0);
    GlobalsToState(gA);          // 先把当前全局状态收进 gA，再交给 DrawIsland
#ifdef PERFLOG
    LARGE_INTEGER pfT0, pfT1, pfF; QueryPerformanceFrequency(&pfF); QueryPerformanceCounter(&pfT0);
#endif
    // 副岛和主岛各画各的（副岛顶上去时是独立大岛，不覆盖/吞掉主岛）
    DrawIsland(X, cc, cw, ch, gA);
    // 副岛：主岛画完后接着画（clearCanvas=false），影子桥也在这里面
    DrawSideIslands(X, cc, cw, ch, cnv);
#ifdef PERF_LOG
    PerfLogW("ph_draw", PerfUs() - _pfDraw, "");
    LONGLONG _pfAlpha = PerfUs();
#endif
#ifdef PERFLOG
    QueryPerformanceCounter(&pfT1);
    {
        static double acc = 0; static int cnt = 0;
        acc += (double)(pfT1.QuadPart - pfT0.QuadPart) * 1000.0 / (double)pfF.QuadPart;
        if (++cnt >= 150)
        {
            FILE* f = fopen("D:/aab/perf.log", "a");
            if (f) { fprintf(f, "draw avg %.2f ms  mode=%d  %dx%d\n", acc / cnt, islandMode, islandW, islandH); fclose(f); }
            acc = 0; cnt = 0;
        }
    }
#endif
    PF_MARK(1);
    PF_MARK(2);
    PF_MARK(3);
    PF_MARK(4);

    // ===== 统一补 alpha =====
    // GDI（RoundRect / FillRect / TextOut）在 32 位 DIB 上画会把 alpha 字节压低，
    // 而岛用 UpdateLayeredWindow + AC_SRC_ALPHA，alpha 低就是半透明 →
    // litehtml 气泡和输入框底会"透出后面的窗口"。这里统一补回来。
    // 岛外面是纯 (0,0,0,0)，不会被误伤，圆角依旧。
    int iox = islandX - cnv;
    int ioy = islandY;
    int iow = islandW;
    int ioh = islandH;
    // 岛身**自己**那块矩形
    const int isx = iox, isy = ioy, isw = iow, ish = ioh;
    const int isr = (iow < ioh ? iow : ioh) / 2;   // 跟 DrawIsland 里一样：胶囊半径 = min(w,h)/2

    // ★ 性能关键：副岛几何一帧只从 DLL 取一次（原来每像素调 SideGeom → 几万次浮点+powf，掉到5帧）
    int sideRect[2][4], sideCnt = 0;
    SideAnim_GetRects(sideRect, &sideCnt);
    int scx[2], scy[2], scw[2], sch[2];
    for (int si = 0; si < sideCnt; si++)
    {
        scx[si] = sideRect[si][0] - cnv; scy[si] = sideRect[si][1];
        scw[si] = sideRect[si][2];       sch[si] = sideRect[si][3];
    }
    // 影子桥的 x 范围也帧首算好（整数比较，无浮点）
    int bridgeL[2], bridgeR[2];
    for (int si = 0; si < sideCnt; si++)
    {
        bridgeL[si] = std::min(iox + iow, scx[si] + scw[si]);
        bridgeR[si] = std::max(iox, scx[si]);
    }

    for (int yy = 0; yy < ch; ++yy)
    {
        BYTE* row = X + (size_t)yy * cc * 4;
        for (int xx = 0; xx < cw; ++xx)
        {
            BYTE* qq = row + (size_t)xx * 4;
            // 岛外面一律清空 —— litehtml 的 clip 对 float 元素不生效，
            // 气泡会画到岛左右外面去（截图里灰气泡伸到岛左边）。这里兜底砍掉。
            // 多岛：主岛或任一副岛矩形内都保留（原来只保主岛，副岛会被整块抹掉）
            bool inAnyIsland = (xx >= iox && xx < iox + iow &&
                                yy >= ioy && yy < ioy + ioh);
            float sideCv = 0.0f;   // 若落在副岛里，记下它的圆角覆盖率
            for (int si = 0; si < sideCnt && !inAnyIsland; si++)
            {
                if (xx >= scx[si] && xx < scx[si] + scw[si] && yy >= scy[si] && yy < scy[si] + sch[si])
                {
                    inAnyIsland = true;
                    // 副岛圆角：DLL 已按圆角画好，这里只补 alpha 到实心，不再逐像素 powf
                    sideCv = 1.0f;
                }
            }
            // 影子桥区域也要保留（帧首已算好范围，纯整数比较）
            if (!inAnyIsland && yy >= islandY + islandH/3 && yy < islandY + islandH*2/3)
            {
                for (int si = 0; si < sideCnt; si++)
                {
                    if (xx >= bridgeR[si] && xx < bridgeL[si] && bridgeL[si] - bridgeR[si] <= 80)
                    { inAnyIsland = true; break; }
                }
            }
            if (!inAnyIsland)
            {
                qq[0] = qq[1] = qq[2] = qq[3] = 0;
                continue;
            }
            bool inMain = (xx >= isx && xx < isx + isw && yy >= isy && yy < isy + ish);
            bool inSide = (!inMain && sideCv > 0.0f);
            // 副岛像素由 DLL 画好（预乘 alpha 正确），这里绝不碰，否则羽化边被补成硬边
            if (!inSide && qq[3] < 250 && (qq[0] | qq[1] | qq[2]))
            {
                int need = 255;
                if (inMain)
                {
                    float cv = ShapeCoverage(xx - isx, yy - isy, isw, ish, isr, isr);
                    int c255 = (int)(cv * 255.0f + 0.5f);
                    if (c255 < 0) c255 = 0;
                    if (c255 > 255) c255 = 255;
                    need = c255;
                }
                if (need > (int)qq[3]) qq[3] = (BYTE)need;
            }
        }
    }

    PF_MARK(5);
#ifdef PERF_LOG
    PerfLogW("ph_alpha", PerfUs() - _pfAlpha, "");
    LONGLONG _pfPos = PerfUs();
#endif
    // 窗口尺寸先跟画布对齐，再交画面：某些环境里"窗口尺寸 ≠ 源画布尺寸"就会带出一条黑边
    static int lj = -1, ll = -1, ln = -1, ls = -1;
    int shift = 0;
    if (cw != lj || ch != ll || cnv != ln || shift != ls)
    {
        SetWindowPos(hWnd, HWND_TOPMOST, cnv, shift, cw, ch, SWP_NOACTIVATE);
#ifdef PERF_LOG
        { char d[64]; sprintf_s(d, "resize %dx%d cnv=%d", cw, ch, cnv); PerfLogW("win", 0, d); }
#endif
        lj = cw; ll = ch; ln = cnv; ls = shift;
    }
    PF_MARK(6);

    // 图层整体保持不透明，**透光交给逐像素 alpha 做**（分层窗口本来就是 AC_SRC_ALPHA）。
    // 这样能做到"背景透、字不透"：
    //   背景像素的 alpha 乘 nv → 真的能看到后面的桌面/网页（不是"画暗一点"）；
    //   时间那行字的 alpha 保持满 → 透出去的同时照样看得清。
    // 踩过的两个坑：① 只压颜色不压 alpha → 只是变暗，一点不透光；
    //             ② 用图层整体不透明度 → 字跟背景一起淡，看不清。
    // ★ 提交前**绝对不要**再乘一次 alpha —— "黑边"这个坑就是它造成的，整整绕了三版。
    //   2026-11-13 查清：DrawIsland 画底板时**已经是预乘**了（搜 `row[idx]  =(BYTE)((oB * pa + 127) / 255)`），
    //   而 BlendPx / CompositeGlyph / SkyOverlay / CoverBlit 全是"吃预乘、吐预乘"的标准 over 混合，
    //   所以整块画布交出去的时候本来就是预乘 BGRA。这里再乘一遍 a/255，等于把边缘颜色平方：
    //     夜里底板 R=34、边缘 alpha 0.4 → 34×0.4×0.4 ≈ 5，贴在白桌面上就是一圈灰黑边。
    //   1.1 版"看着没事"是因为底板是浅金色，平方完还有 240+ —— 不是没有，是看不出来。
    //   下面原来还挂着一套"a<130 提亮 0.35"的补丁，既盖不住（范围太窄），
    //   又在圆角内侧糊出一圈月牙白斑（用户圈过）。预乘去掉了，补丁一起删。

    BYTE ga = (BYTE)255;
    BLENDFUNCTION blend={AC_SRC_OVER,0,ga,AC_SRC_ALPHA};
    POINT ptSrc={0,0};
    SIZE  sz={cw, ch};
    POINT ptDst={cnv, 0};
    UpdateLayeredWindow(hWnd, NULL, &ptDst, &sz, U, &ptSrc, 0, &blend, ULW_ALPHA);
    PF_MARK(7);
#ifdef PERF_LOG
    PerfLogW("ph_pos", PerfUs() - _pfPos, "");
#endif
#ifdef TEST_PERF
    PfFlush(gA.islandMode, 0, 0);
#endif
#ifdef PERF_LOG
    PerfLogW("draw", PerfUs() - _pfDraw, "");
    if (!g_perfDrawn) { PerfLogW("boot2firstdraw", PerfUs() - g_perfBoot, ""); g_perfDrawn = true; }
#endif

}

// 11 个课间时段，写死的。要改直接改这仨数组，别问我为什么不读配置
// ===== 时间段时间覆盖（4b，2026-11-04）=====
// 我可以在「自定义」里改某个时间段的开始/结束时间，不用动源码改数组。
// -1 = 没覆盖，用该作息表的默认值。
int g_ovS[11], g_ovE[11];

// 哪些时间段还在用（2026-11-04）：我可以删掉不需要的段，最少留 1 个。
// 删掉的段只是"不参与"——不进 jj、不在界面显示，名字还在，随时能恢复。
bool g_segOn[11];
// 2026-11-28（用户新功能）：弹窗开关
//   popUpAll/popDnAll = 上课/下课 弹窗总开关（只影响弹岛，不影响响铃）
//   popOn[i] = 这节课要不要弹"上下课弹窗"；schedPopOn[i] = 这节课下课要不要弹课程表
bool popUpAll = true, popDnAll = true;
bool popOn[11], schedPopOn[11];
static DWORD popOnMask = 0x7FF, schedPopMask = 0x7FF;

// 文字颜色（4d）：0=迷你岛时间 1=大岛时间 2=大岛上方小字 3=倒计时
// 0 = 没设置，用主题默认色

void LoadColCfg()
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    DWORD v = 0, sz = sizeof(v);
    for (int i = 0; i < 4; i++)
    {
        wchar_t nm[16];
        swprintf_s(nm, L"Col%d", i);
        sz = sizeof(v);
        if (RegQueryValueExW(k, nm, NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) { Col().c[i] = (COLORREF)v; Col().set[i] = true; }
    }
    {
        DWORD on = 0, so = sizeof(on);
        if (RegQueryValueExW(k, L"ColOn", NULL, NULL, (LPBYTE)&on, &so) == ERROR_SUCCESS) Col().on = (on != 0);
    }
    RegCloseKey(k);
}
void SaveColCfg()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    for (int i = 0; i < 4; i++)
    {
        wchar_t nm[16];
        swprintf_s(nm, L"Col%d", i);
        DWORD v = (DWORD)Col().c[i];
        RegSetValueExW(k, nm, 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
    }
    DWORD on = Col().on ? 1 : 0;
    RegSetValueExW(k, L"ColOn", 0, REG_DWORD, (LPBYTE)&on, sizeof(on));
    RegCloseKey(k);
}

void LoadSegOn()
{
    for (int i = 0; i < 11; i++) g_segOn[i] = true;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return;
    DWORD m = 0x7FF, sz = sizeof(m);
    if (RegQueryValueExW(k, L"SegOn", NULL, NULL, (LPBYTE)&m, &sz) == ERROR_SUCCESS)
        for (int i = 0; i < 11; i++) g_segOn[i] = (m & (1u << i)) != 0;
    RegCloseKey(k);
}
void SaveSegOn()
{
    DWORD m = 0;
    for (int i = 0; i < 11; i++) if (g_segOn[i]) m |= (1u << i);
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExW(k, L"SegOn", 0, REG_DWORD, (LPBYTE)&m, sizeof(m));
    RegCloseKey(k);
}
// 还在用的段数（至少保证 1 个）
int SegCount()
{
    int cnt = 0;
    for (int i = 0; i < pc; i++) if (g_segOn[i]) cnt++;
    return cnt;
}

void LoadTimeOverrides()
{
    for (int i = 0; i < 11; i++) { g_ovS[i] = -1; g_ovE[i] = -1; }
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return;
    short b[22] = { 0 };
    DWORD sz = sizeof(b);
    if (RegQueryValueExW(k, L"TimeOv", NULL, NULL, (LPBYTE)b, &sz) == ERROR_SUCCESS && sz >= sizeof(b))
    {
        for (int i = 0; i < 11; i++) { g_ovS[i] = b[i]; g_ovE[i] = b[11 + i]; }
    }
    RegCloseKey(k);
}
void SaveTimeOverrides()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    short b[22];
    for (int i = 0; i < 11; i++) { b[i] = (short)g_ovS[i]; b[11 + i] = (short)g_ovE[i]; }
    RegSetValueExW(k, L"TimeOv", 0, REG_BINARY, (LPBYTE)b, sizeof(b));
    RegCloseKey(k);
}

// 自定义提醒的存取：注册表里塞成 "HH:MM|文字|daily|used;..." 一行字符串
void LoadShots()
{
    g_shots.clear();
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    static wchar_t buf[2048];
    DWORD sz = sizeof(buf), type = 0;
    if (RegQueryValueExW(k, L"Shots", NULL, &type, (LPBYTE)buf, &sz) == ERROR_SUCCESS && buf[0])
    {
        wchar_t* ctx = NULL;
        for (wchar_t* p = wcstok_s(buf, L";", &ctx); p; p = wcstok_s(NULL, L";", &ctx))
        {
            int h = 0, m = 0, dy = 1, us = 0;
            wchar_t tx[32] = { 0 };
            wchar_t* f[4] = { p, NULL, NULL, NULL };
            int nf = 1;
            for (wchar_t* q = p; *q && nf < 4; q++)
                if (*q == L'|') { *q = 0; f[nf++] = q + 1; }
            if (nf < 4) continue;
            if (swscanf_s(f[0], L"%d:%d", &h, &m) != 2) continue;
            if (h < 0 || h > 23 || m < 0 || m > 59) continue;
            wcsncpy_s(tx, f[1], _TRUNCATE);
            dy = _wtoi(f[2]);
            us = _wtoi(f[3]);
            OneShot hMain;
            hMain.hour = h; hMain.minute = m; hMain.daily = (dy != 0); hMain.used = (us != 0);
            wcscpy_s(hMain.text, tx[0] ? tx : L"时间到！");
            g_shots.push_back(hMain);
        }
    }
    RegCloseKey(k);
}
void SaveShots()
{
    wchar_t buf[2048] = { 0 };
    for (size_t i = 0; i < g_shots.size(); i++)
    {
        wchar_t one[128];
        swprintf_s(one, L"%02d:%02d|%s|%d|%d;", g_shots[i].hour, g_shots[i].minute,
                   g_shots[i].text, g_shots[i].daily ? 1 : 0, g_shots[i].used ? 1 : 0);
        wcscat_s(buf, one);
    }
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    if (buf[0])
        RegSetValueExW(k, L"Shots", 0, REG_SZ, (LPBYTE)buf, (DWORD)((wcslen(buf) + 1) * sizeof(wchar_t)));
    else
        RegDeleteValueW(k, L"Shots");
    RegCloseKey(k);
}

// V1.3 首次启动：把 v1.2 Turbo 的配置**整体盖过来一次**。
// 为什么源头是 Turbo 而不是 V1.2 主线：这半年用户真正在用的是 Turbo，主线键里是 11-04 的老数据。
// ⚠️ 坑：主线键里本来就有 TimeTable / RingVol 这些老值，所以**不能拿"有没有 TimeTable"判断搬没搬过**
//    —— 那样整个迁移会被直接跳过（V1.3 会拿着上个月的配置启动）。改成看自己的标记 V13Init。
// 搬完写 V13Init=1，以后再也不动，免得用户以后改的设置被 Turbo 的老值盖回去。
// 不搬的：Ai*（V1.3 没有 AI 岛）、ExamMode（考试模式是"当下状态"不是偏好，
//        搬过来会让人装完新版本一脸懵地发现只剩迷你岛、还进不了设置）。ExamPwd 照搬。
void MigrateFromTurbo()
{
    HKEY nk = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0,
                        KEY_READ | KEY_SET_VALUE, NULL, &nk, NULL) != ERROR_SUCCESS)
        return;

    DWORD t = 0, ts = sizeof(t);
    if (RegQueryValueExW(nk, L"V13Init", NULL, NULL, (LPBYTE)&t, &ts) == ERROR_SUCCESS)
    {
        RegCloseKey(nk);          // 搬过了，一劳永逸
        return;
    }

    HKEY ok = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\IslandAlarmTurbo", 0, KEY_READ, &ok) != ERROR_SUCCESS)
    {
        RegCloseKey(nk);          // 没装过 Turbo：保持主线现有配置不动
        return;
    }

    static wchar_t nm[256];
    static BYTE buf[8192];
    for (DWORD i = 0; ; i++)
    {
        DWORD nl = 256, dl = sizeof(buf), ty = 0;
        if (RegEnumValueW(ok, i, nm, &nl, NULL, &ty, buf, &dl) != ERROR_SUCCESS) break;
        if (nm[0] == L'A' && nm[1] == L'i') continue;      // AiKey / AiHist* / AiKeyPurged 不搬（V1.3 也没有 AI 岛）
        if (!_wcsicmp(nm, L"ExamMode")) continue;          // 考试模式是状态，不是偏好（ExamPwd 继续搬）
        RegSetValueExW(nk, nm, 0, ty, buf, dl);
    }
    RegCloseKey(ok);

    DWORD done = 1;
    RegSetValueExW(nk, L"V13Init", 0, REG_DWORD, (LPBYTE)&done, sizeof(done));
    RegCloseKey(nk);
}

void LoadAlarmTimes()
{
    jj.clear();
    // 旧版（11 节，含早读 / 午自习）
    static const int hA[]  = { 7, 8, 9,10,11,12,14,15,15,16,17};
    static const int mA[]  = {15, 0, 0,15,10,30, 0, 0,55,45,35};
    static const int hAe[] = { 7, 8, 9,11,11,13,14,15,16,17,18};
    static const int mAe[] = {55,45,45, 0,55,15,45,45,40,25,15};
    // 冬季（9 节，第1节 8:00 起，午休不排时段）
    static const int hB[]  = { 8, 9,10,11,13,14,15,16,17};
    static const int mB[]  = { 0, 0,15,10,30,30,45,40,30};
    static const int hBe[] = { 8, 9,11,11,14,15,16,17,18};
    static const int mBe[] = {45,45, 0,55,15,15,30,20,10};
    // 初四冬季（早读已删，2026-11-29 用户要求）
    //   第1-4 节 / 午自习 12:30-12:50 / 第5-9 节
    static const int hC[]  = { 8, 9,10,11,12,13,14,15,16,17};
    static const int mC[]  = { 0, 0,15,10,30,30,30,25,15, 5};
    static const int hCe[] = { 8, 9,11,11,12,14,15,16,16,17};
    static const int mCe[] = {45,45, 0,55,50,15,15,10,55,45};
    const int* startH = tbl == 1 ? hB : (tbl == 2 ? hC : hA);
    const int* startM = tbl == 1 ? mB : (tbl == 2 ? mC : mA);
    const int* endH   = tbl == 1 ? hBe : (tbl == 2 ? hCe : hAe);
    const int* endM   = tbl == 1 ? mBe : (tbl == 2 ? mCe : mAe);
    // V1.3 数据模型：有运行时作息表就优先用它（用户可编辑时间点），否则回退老常量
    bool useRuntime = (g_schedCount > 0 && g_curSched >= 0 && g_curSched < g_schedCount && g_sched[g_curSched].count > 0);
    if (useRuntime) pc = g_sched[g_curSched].count;
    // 2026-11-29：g_segOn/g_ovS/popOn/bell* 都是 [11]，pc 再大就越界写（手改注册表能造出 22 节）
    if (pc > 11) pc = 11;
    if (pc < 0) pc = 0;
    for (int i=0;i<pc;i++)
    {
        if (!g_segOn[i]) continue;          // 被我删掉的段：不生成闹钟
        int sh, sm, eh, em;
        if (useRuntime)
        {
            sh = g_sched[g_curSched].slot[i].start / 60; sm = g_sched[g_curSched].slot[i].start % 60;
            eh = g_sched[g_curSched].slot[i].end   / 60; em = g_sched[g_curSched].slot[i].end   % 60;
        }
        else { sh = startH[i]; sm = startM[i]; eh = endH[i]; em = endM[i]; }
        AlarmTime s,e;
        s.hour=sh;s.minute=sm;s.second=0;s.type=ALARM_TYPE_CLASS_START;s.enabled=true;s.period=i;
        e.hour=eh;e.minute=em;e.second=0;e.type=ALARM_TYPE_CLASS_END;e.enabled=true;e.period=i;
        jj.push_back(s);
        jj.push_back(e);
    }
    // 应用我在「自定义」里改过的时间（-1 = 用默认），改完再排序
    for (int i = 0; i < pc; i++)
    {
        if (!g_segOn[i]) continue;
        for (auto& a : jj)
        {
            if (a.period != i) continue;
            int ov = (a.type == ALARM_TYPE_CLASS_START) ? g_ovS[i] : g_ovE[i];
            if (ov < 0) continue;
            a.hour = ov / 60;
            a.minute = ov % 60;
        }
    }
    std::sort(jj.begin(), jj.end(),
        [](const AlarmTime& a, const AlarmTime& b){ return a.hour*60+a.minute < b.hour*60+b.minute; });
}

void CreateIslandWindow(HINSTANCE hInstance)
{
    WNDCLASS wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"IslandAlarmWindow";
    wc.hbrBackground = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClass(&wc);

    B = GetSystemMetrics(SM_CXSCREEN);
    scrH = GetSystemMetrics(SM_CYSCREEN);
    bigW = B * ISLAND_WIDTH_PERCENT / 100;

    // 画布尺寸：留够过冲余量
    ComputeCanvasSize();   // 算画布，留够果冻过冲的地方

    // 注意：这里不再用 WS_EX_TRANSPARENT（那会让窗口完全不接收输入）。
    // 改成在 WM_NCHITTEST 里只让"岛形"范围内命中 → 其它区域照样穿透，效果一致但能收到长按/触控。
    DWORD exCommon = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;

    // 只有一个分层窗口，全部自绘：Win10 / Win11 同一套逻辑，不做任何能力探测
    hMain = CreateWindowEx(WS_EX_LAYERED | exCommon, L"IslandAlarmWindow", L"mobile",
                            WS_POPUP, 0, 0, ISLAND_MIN_WIDTH, ISLAND_MIN_HEIGHT,
                            NULL, NULL, hInstance, NULL);

    islandX = (B - ISLAND_MIN_WIDTH) / 2;
    islandY = 0;
    islandW = ISLAND_MIN_WIDTH;
    islandH = ISLAND_MIN_HEIGHT;
    // 窗口位置固定不动，只改里面那块可见形状
    SetWindowPos(hMain, HWND_TOPMOST, cnv, 0, cw, ch, SWP_NOACTIVATE);
}

// ===== 卸载：删自启动项 + 删程序目录（跑着的 exe 自己删不掉，交给临时 bat）=====
static void RemoveAutostartEntry()
{
    HKEY hKey;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                     0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS)
    {
        // V1.3 的自启动值叫 IslandAlarm；删错名字的话卸载完还会被杀软/系统拉起来
        RegDeleteValue(hKey, L"IslandAlarm");
        RegCloseKey(hKey);
    }
}

void DoUninstall(bool silent)
{
    if (!silent)
    {
        int r = MessageBoxW(NULL,
            L"确定要卸载「mobile」吗？\n\n"
            L"将删除：\n"
            L"  • 开机自启动项\n"
            L"  • 程序目录（%LOCALAPPDATA%\\IslandAlarm）\n\n"
            L"你的设置（提醒节次 / 音量 / 主题 / 迷你岛等）会保留在注册表\n"
            L"HKCU\\Software\\IslandAlarm 中，如需要可手动删除。\n\n"
            L"卸载后程序立即退出。",
            L"卸载 mobile", MB_YESNO | MB_ICONWARNING);
        if (r != IDYES) return;
    }

    RemoveAutostartEntry();

    // 写个临时 bat，等本进程退出后再删目录
    wchar_t tmpDir[MAX_PATH] = {0}, bat[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tmpDir);
    swprintf_s(bat, L"%lsislands_uninstall.bat", tmpDir);
    FILE* f = _wfopen(bat, L"w");
    if (f)
    {
        fputs("@echo off\r\n", f);
        fputs("ping -n 3 127.0.0.1 >nul\r\n", f);                 // 等本进程退出
        // 只杀"从本安装目录跑起来"的那一个。原来按镜像名一刀切（taskkill /im islands.exe），
        // 但三个系列装出来的 exe 全叫 islands.exe —— 卸载 V1.3 会顺手把正在跑的 Turbo/V1.2 打死。
        fputs("powershell -NoProfile -Command \"Get-Process islands -ErrorAction SilentlyContinue |"
              " Where-Object { $_.Path -eq (Join-Path $env:LOCALAPPDATA 'IslandAlarm\\islands.exe') } | Stop-Process -Force\" >nul 2>nul\r\n", f);
        fputs(":retry\r\n", f);
        // ★ 删的是 V1.3 自己的目录。原来这几行抄的主线路径（IslandAlarm），
        //   结果卸载 Turbo 会把同机装的主线 v1.2 整目录删掉，自己反倒留在原地（2026-11-15 修）
        fputs("del /f /q \"%LOCALAPPDATA%\\IslandAlarm\\islands.exe\" >nul 2>nul\r\n", f);
        fputs("if exist \"%LOCALAPPDATA%\\IslandAlarm\\islands.exe\" goto wait\r\n", f);
        fputs("rmdir /q \"%LOCALAPPDATA%\\IslandAlarm\" >nul 2>nul\r\n", f);
        fputs("del /f /q \"%~f0\" >nul 2>nul\r\n", f);
        fputs("exit\r\n", f);
        fputs(":wait\r\n", f);
        fputs("ping -n 2 127.0.0.1 >nul\r\n", f);
        fputs("goto retry\r\n", f);
        fclose(f);
        ShellExecuteW(NULL, L"open", bat, NULL, NULL, SW_HIDE);          // 隐藏窗口执行
    }

    if (!silent)
    {
        MessageBoxW(NULL,
            L"已卸载。\n\n"
            L"• 开机自启动项已删除\n"
            L"• 程序文件将在约 1 秒后自动删除\n"
            L"• 设置保留在注册表 HKCU\\Software\\IslandAlarm",
            L"卸载完成", MB_OK | MB_ICONINFORMATION);
    }
    if (hMain) DestroyWindow(hMain);   // 触发 WM_DESTROY → 退出消息循环
}

// ===== 自安装：双击即装（拷到我目录并启动；不建快捷方式）=====
// ===== 内置资源（2026-10-16 加）=====
// 提醒音、放学音乐、专辑封面三样都编进了 exe（见 buildres/app.rc 里的 RCDATA）。
// 这样"只拷一个 exe"就能用，不用再在旁边带 mp3 / jpg。
// MCI 和 GDI+ 都只能读**磁盘上的文件**，所以启动时把它们释放到安装目录（已存在就不覆盖，
// 我自己换过的那份永远优先）。
// 资源号：256=alin.mp3  257=Home.mp3  258=Home.jpg（要跟 app.rc 保持一致）
static int AudResId(const wchar_t* name)
{
    if (_wcsicmp(name, L"alin.mp3") == 0) return 256;
    if (_wcsicmp(name, L"Home.mp3") == 0) return 257;
    if (_wcsicmp(name, L"Home.jpg") == 0) return 258;
    return 0;
}
static bool DumpResToFile(int id, const wchar_t* dst)
{
    if (id <= 0) return false;
    HRSRC hr = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!hr) return false;
    DWORD sz = SizeofResource(NULL, hr);
    HGLOBAL hg = LoadResource(NULL, hr);
    if (!sz || !hg) return false;
    const void* p = LockResource(hg);
    if (!p) return false;
    // 磁盘上已经有一份、大小也对 → 不重写（省一次 1MB 的写盘，也保住我换过的音频）
    WIN32_FILE_ATTRIBUTE_DATA fa = {0};
    if (GetFileAttributesExW(dst, GetFileExInfoStandard, &fa) &&
        fa.nFileSizeHigh == 0 && fa.nFileSizeLow == sz) return true;
    HANDLE h = CreateFileW(dst, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    bool ok = WriteFile(h, p, sz, &wr, NULL) && wr == sz;
    CloseHandle(h);
    return ok;
}

// 读一个 exe 的文件版本（major.minor.build.revision 全取，64 位）
static DWORD64 ExeFileVersion(const wchar_t* path)
{
    DWORD64 ver = 0;
    DWORD sz = GetFileVersionInfoSizeW(path, NULL);
    if (!sz) return 0;
    std::vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(path, 0, sz, buf.data())) return 0;
    VS_FIXEDFILEINFO* fi = NULL;
    UINT len = 0;
    if (VerQueryValueW(buf.data(), L"\\", (void**)&fi, &len) && fi && len >= sizeof(VS_FIXEDFILEINFO))
        // 2026-11-05 修：只取 MS 的话，1.2.0.5 → 1.2.0.6 这种构建号变化认不出来，
        // 自安装会以为"不比现在新"从而不覆盖。MS 和 LS 一起拼成 64 位。
        ver = ((DWORD64)fi->dwFileVersionMS << 32) | (DWORD64)fi->dwFileVersionLS;
    return ver;
}

// 把正在跑的旧实例干掉。不这么做的话：安装目录的 exe 一直被占用，
// 新版本永远 CopyFile 失败 → 我双击新版却被单实例拦下，看到的还是旧版的岛。
// ⚠️ 2026-11-20（V1.3）：**不能按窗口类名直接 FindWindow 就杀**。
//    V1.2 / V1.3 / Turbo 三个系列的窗口类都叫 IslandAlarmWindow，
//    装 V1.3 时会顺手把用户正在跑的 Turbo 干掉（当天实测踩到过一次）。
//    改成枚举窗口 → 比对"进程 exe 路径是不是我这个安装目录那份" → 才杀。
struct KillCtx { const wchar_t* exe; DWORD pid; };
static BOOL CALLBACK FindOurWindowProc(HWND h, LPARAM lp)
{
    KillCtx* c = (KillCtx*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid || pid == GetCurrentProcessId()) return TRUE;
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return TRUE;
    wchar_t path[MAX_PATH] = {0};
    DWORD sz = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(hp, 0, path, &sz);
    CloseHandle(hp);
    if (ok && _wcsicmp(path, c->exe) == 0) { c->pid = pid; return FALSE; }
    return TRUE;
}

static bool KillRunningInstance()
{
    wchar_t dir[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, dir))) return true;
    wcscat_s(dir, L"\\IslandAlarm\\islands.exe");     // 只管自己安装目录那份
    KillCtx c = { dir, 0 };
    EnumWindows(FindOurWindowProc, (LPARAM)&c);
    if (!c.pid) return true;
    HANDLE hp = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, c.pid);
    if (!hp) return false;
    TerminateProcess(hp, 0);
    WaitForSingleObject(hp, 4000);
    CloseHandle(hp);
    return true;
}

// false = 已交接给新实例，本进程该退了
static bool EnsureInstalledOrRun()
{
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wchar_t dir[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, dir))) return true;
    // ★ V1.3 用独立安装目录：它和 Turbo / V1.2 是三个可并存的版本，装同一目录会互相覆盖
    wcscat_s(dir, L"\\IslandAlarm");
    wchar_t exe[MAX_PATH];
    swprintf_s(exe, L"%ls\\islands.exe", dir);

    bool fromInstalled = (_wcsicmp(self, exe) == 0);                     // 正从安装目录运行
    bool installed     = (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES);
    bool done = installed || fromInstalled;

    if (!done)
    {   // 首次运行 → 装一下
        CreateDirectoryW(dir, NULL);
        if (!CopyFileW(self, exe, FALSE)) return true;                   // 复制失败则按便携版运行
    }
    else if (installed && !fromInstalled)
    {
        // ★ 已装过一版：比版本。只有"手里这份更新"才替换。
        //   老逻辑是"有就跳过"，结果装了 v1.0 之后，以后所有版本都覆盖不上去，
        //   我双击新版 → 被单实例拦住 → 看到的永远是旧版（2026-10-29 踩到）。
        DWORD64 vSelf = ExeFileVersion(self);
        DWORD64 vInst = ExeFileVersion(exe);
        if (vSelf && vSelf > vInst)
        {
            if (KillRunningInstance())          // 先让旧实例退出（文件不占用才复制得动）
            {
                Sleep(250);
                if (CopyFileW(self, exe, FALSE))
                {
                    done = false;               // 覆盖成功 → 走下面的"启动安装目录那份"
                }
            }
        }
    }

    // 音频随行：每次启动都补一次，别只认首次安装。
    // 理由（踩过）：装了以后我才把 Home.mp3 放到 exe 旁边 —— 老逻辑在"已安装"那行就 return 了，
    // 永远搬不进去，放学音乐就一辈子不响。已存在的文件不覆盖，所以我自己换过的音频不会被冲掉。
    // 注意要搬 alin.mp3（提醒音）和 Home.mp3（放学《回家》）两类，别只搬一个。
    const wchar_t* aud[8] = { L"alin.mp3", L"Home.mp3", L"Home.wav", L"home.mp3", L"回家.mp3",
                              L"Home.jpg", L"Home.png", L"home.jpg" };
    {
        wchar_t base[MAX_PATH] = {0};
        wcscpy_s(base, self);
        wchar_t* sl = wcsrchr(base, L'\\');
        if (sl)
        {
            *(sl + 1) = 0;      // 截到最后一个反斜杠后：base 就是"原 exe 所在目录"（末尾带分隔符）
            // 注意：注释千万不能用反斜杠结尾 —— 那是"续行符"，会把下一行代码吞进注释（这里栽过）
            // ⚠️ 这个上限必须跟上面 aud[] 的元素个数一致。原来写的是 5，而数组有 8 个，
            // 结果 Home.jpg / Home.png / home.jpg **永远搬不进去** —— 自安装之后播放器就没封面了
            // （测试时是直接往安装目录里拷的封面，所以没暴露）。
            for (int i = 0; i < 8; i++)
            {
                wchar_t from[MAX_PATH] = {0};
                wchar_t to[MAX_PATH] = {0};
                swprintf_s(from, L"%ls%ls", base, aud[i]);
                swprintf_s(to, L"%ls\\%ls", dir, aud[i]);
                if (_wcsicmp(from, to) == 0) continue;                    // 本来就在安装目录里跑
                // 目标已经有了就别动 —— 我自己换过的音频/封面永远优先
                if (GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES) continue;
                // ① exe 旁边有这份文件 → 用它（这是"我想覆盖内置的"最直白的方式）
                if (GetFileAttributesW(from) != INVALID_FILE_ATTRIBUTES)
                {
                    CopyFileW(from, to, FALSE);
                    continue;
                }
                // ② 旁边没有 → 用编进 exe 的那份（只拷一个 exe 也能出声、也有封面）
                DumpResToFile(AudResId(aud[i]), to);
            }
        }
    }

    // V1.3：DLL 也得随行。只拷 exe 的话，自安装到 IslandAlarm 目录后那边没有
    // sideanim.dll，CreateProcess 一启动就弹"无法定位程序输入点"（2026-12-05 发版前补）。
    // dll 一律覆盖 —— exe 和 dll 必须配对；ini 只在目标没有时才拷，免得冲掉我自己调过的手感。
    {
        wchar_t base[MAX_PATH] = {0};
        wcscpy_s(base, self);
        wchar_t* sl = wcsrchr(base, L'\\');
        if (sl)
        {
            *(sl + 1) = 0;
            wchar_t from[MAX_PATH] = {0}, to[MAX_PATH] = {0};

            swprintf_s(from, L"%lssideanim.dll", base);
            swprintf_s(to, L"%ls\\sideanim.dll", dir);
            if (_wcsicmp(from, to) != 0 && GetFileAttributesW(from) != INVALID_FILE_ATTRIBUTES)
                CopyFileW(from, to, FALSE);

            swprintf_s(from, L"%lssideanim.ini", base);
            swprintf_s(to, L"%ls\\sideanim.ini", dir);
            if (_wcsicmp(from, to) != 0 && GetFileAttributesW(from) != INVALID_FILE_ATTRIBUTES
                && GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES)
                CopyFileW(from, to, FALSE);
        }
    }

    if (done) return true;

    // 兜底：安装目录里还是没有 dll（拷贝失败 / 被占用），就别切过去，原地当便携版跑
    {
        wchar_t dll[MAX_PATH] = {0};
        swprintf_s(dll, L"%ls\\sideanim.dll", dir);
        if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) return true;
    }

    wchar_t cmd[MAX_PATH + 4];
    swprintf_s(cmd, L"\"%ls\"", exe);
    STARTUPINFOW si = {0}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {0};
    BOOL ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi);
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }

    // 静默装完，不弹确认框
    return false;
}

void AnimTick(IslandState& IS)
{
    ScopedLoadOnly scoped(IS);      // 载入本岛状态；结束（含提前 return）收回（不还原）
    if (islandMode == MODE_BIG_IN)
    {
        // 弹出：先胖一圈再弹回来
        float t = (float)animStep / AnimSteps(ANIMATION_STEPS);
        if (t > 1.0f) t = 1.0f;
        I = t;
        islandW  = (int)(ISLAND_MIN_WIDTH  + (bigW - ISLAND_MIN_WIDTH) * springW(t));
        islandH = (int)(ISLAND_MIN_HEIGHT + (bigH - ISLAND_MIN_HEIGHT) * springH(t));
        islandY      = (int)(ISLAND_FINAL_Y * springY(t));
        islandX      = (B - islandW) / 2;
        animStep++;
        if (animStep > AnimSteps(ANIMATION_STEPS))
        {
            animStep = 0;
            islandW  = bigW;
            islandH = bigH;                 // 普通闹钟 80 / 播放器 124
            islandY      = ISLAND_FINAL_Y;
            islandX      = (B - bigW) / 2;
            I = 1.0f;
            islandMode = MODE_BIG_HOLD;
            hideAtMs = NowMs() + DISPLAY_DURATION_MS;
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_MINI_IN)
    {
        // 常驻小岛弹出（与大岛同一套果冻逻辑）
        PopTick(MINI_WIDTH, MINI_HEIGHT, AnimSteps(MINI_STEPS), &animStep);
        if (animStep > AnimSteps(MINI_STEPS))
        {
            animStep = 0;
            islandW = MINI_WIDTH; islandH = MINI_HEIGHT;
            islandY = ISLAND_FINAL_Y; islandX = (B - islandW) / 2; I = 1.0f;
            islandMode = MODE_MINI_HOLD;                       // 进入常驻
            vv = 1.0f;
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_TO_MINI)
    {
        // 缩小变身：从**起始尺寸**（ae/an/ao）过渡到**目标尺寸**（gw/gh/gy），
        // 带果冻（和"展开大岛"同一套弹簧）；步数用 ANIMATION_STEPS 与展开大岛同速率。
        // 目标是"小岛"还是"迷你岛"由此刻的 gw/gh/gy/gJ 决定 —— 大岛→小岛 / 大岛→迷你岛 / 小岛→迷你岛共用这里
        float t = (float)oo / AnimSteps(ANIMATION_STEPS);
        if (t > 1.0f) t = 1.0f;
        islandW = (int)(ae + (gw - ae) * springW(t));
        islandH = (int)(an + (gh - an) * springH(t));
        islandY = (int)(ao + (gy - ao) * springY(t));
        islandX = (B - islandW) / 2;
        vv = vv0 + (vt - vv0) * t;
        sf = sf0 + (sf1 - sf0) * t;
        spMix = spMix0 + (spMixT - spMix0) * t;
        oo++;
        if (oo > AnimSteps(ANIMATION_STEPS))
        {
            oo = 0;
            islandW = gw; islandH = gh; islandY = gy; islandX = (B - islandW) / 2;
            vv = vt; sf = sf1; spMix = spMixT;
            islandMode = gJ;
            if (islandMode == MODE_NOTCH_HOLD) { nt = true; na = NowMs(); nv = 255; ai = -1; }   // 落到迷你岛
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_TO_BIG)
    {
        // 放大变身：从起始尺寸（ae/an/ao）接到目标尺寸（gw/gh/gy），同样带果冻，文字交叉渐变。
        // 大岛目标时 gJ=3（定格显示大岛）；小岛目标时 gJ=7 —— 小岛→大岛 / 迷你岛→大岛 / 迷你岛→小岛共用这里
        float t = (float)oo / MINI_STEPS;
        if (t > 1.0f) t = 1.0f;
        islandW = (int)(ae + (gw - ae) * springW(t));
        islandH = (int)(an + (gh - an) * springH(t));
        islandY = (int)(ao + (gy - ao) * springY(t));
        islandX = (B - islandW) / 2;
        vv = vv0 + (vt - vv0) * t;
        sf = sf0 + (sf1 - sf0) * t;
        spMix = spMix0 + (spMixT - spMix0) * t;
        if (plyMix)
        {
            // 「下课了」→ 播放器：前 40% 旧字先淡出，后 65% 播放器再淡入（直接对切会显得糊）。
            // 两段重叠一点，看起来才像"换了个版面"而不是"闪了一下"。
            float outT = t / 0.40f;             if (outT > 1.0f) outT = 1.0f;
            float inT  = (t - 0.35f) / 0.65f;   if (inT < 0.0f) inT = 0.0f; if (inT > 1.0f) inT = 1.0f;
            ta   = (int)(255.0f * (1.0f - outT));
            plyA = 255.0f * inT;
        }
        oo++;
        if (oo > MINI_STEPS)
        {
            oo = 0;
            islandW = gw; islandH = gh; islandY = gy; islandX = (B - islandW) / 2;
            vv = vt; sf = sf1; spMix = spMixT;
            if (plyMix) { plyMix = false; ta = 255; plyA = 255.0f; }   // 过渡结束，播放器完全接管
            islandMode = gJ;
            if (islandMode == MODE_BIG_HOLD) hideAtMs = NowMs() + DISPLAY_DURATION_MS;   // 变身完 → 照常定格显示大岛
            if (islandMode == MODE_MINI_HOLD) { vv = 1.0f; }                       // 落到小岛
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_NOTCH_IN)
    {
        // 迷你岛弹出：从屏幕边缘上方"落"下来，宽高一起长，带一点果冻
        float t = (float)animStep / MINI_STEPS;
        if (t > 1.0f) t = 1.0f;
        int tw3 = sp ? SUPER_WIDTH : NOTCH_WIDTH;
        int th3 = sp ? SUPER_HEIGHT : NOTCH_HEIGHT;
        int ty3 = sp ? SUPER_Y : NOTCH_Y;
        islandW = (int)(ISLAND_MIN_WIDTH  + (tw3 - ISLAND_MIN_WIDTH ) * springW(t));
        islandH = (int)(ISLAND_MIN_HEIGHT + (th3 - ISLAND_MIN_HEIGHT) * springH(t));
        islandY = (int)((ty3 + th3) * springY(t)) - th3;   // 从屏幕上方落到位（离顶 NOTCH_Y）
        islandX = (B - islandW) / 2;
        vv = 1.0f; sf = 0.0f;                                                // 迷你岛也是四角圆角
        animStep++;
        if (animStep > AnimSteps(MINI_STEPS))
        {
            animStep = 0;
            // 上课时整条迷你岛往下让 3.5px（给光圈腾点视觉空间），下课再升回去，线性过渡
            {
                LONGLONG ps0 = 0, pe0 = 0;
#ifdef PROG_TEST
                double tgt = 1.0;
#else
                double tgt = (ClassInProgress(&ps0, &pe0) && pe0 > ps0) ? 1.0 : 0.0;
#endif
                // 2026-11-21 用户：有副岛时迷你岛往下挪一点（跟上课下移叠加，取更大的）
                // 原来贴顶会和并排的副岛挤在一行，观感不好。
                // 2026-11-29 用户改主意：**不要下沉**——有副岛也保持正常高度（"弹出倒计时的高度就够了"）
                if (tgt > 1.0) tgt = 1.0;
                const double st = 0.10;                 // 每 33ms 走 10% → 约 330ms 走完
                if (g_notchDrop < tgt) { g_notchDrop += st; if (g_notchDrop > tgt) g_notchDrop = tgt; }
                else if (g_notchDrop > tgt) { g_notchDrop -= st; if (g_notchDrop < tgt) g_notchDrop = tgt; }
            }
            islandW = NOTCH_WIDTH; islandH = NOTCH_HEIGHT;
            islandY = NOTCH_Y + (int)(g_notchDrop * 3.5 + 0.5);
            islandX = (B - islandW) / 2;
            nt = true; nv = 255; na = NowMs(); ai = -1;
            islandMode = MODE_NOTCH_HOLD;
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_NOTCH_OUT)
    {
        // 迷你岛收回：反向走一遍（缩回去 + 滑出屏幕边缘上方）
        float t = 1.0f - (float)P / MINI_STEPS;
        if (t < 0.0f) t = 0.0f;
        int tw3 = sp ? SUPER_WIDTH : NOTCH_WIDTH;
        int th3 = sp ? SUPER_HEIGHT : NOTCH_HEIGHT;
        int ty3 = sp ? SUPER_Y : NOTCH_Y;
        islandW = (int)(ISLAND_MIN_WIDTH  + (tw3 - ISLAND_MIN_WIDTH ) * springW(t));
        islandH = (int)(ISLAND_MIN_HEIGHT + (th3 - ISLAND_MIN_HEIGHT) * springH(t));
        islandY = (int)((ty3 + th3) * springY(t)) - th3;   // 反向：缩回屏幕上方
        islandX = (B - islandW) / 2;
        sf = 0.0f;
        P++;
        if (P > MINI_STEPS)
        {
            P = 0; nt = false; sf = 0.0f; islandMode = MODE_IDLE;
            {   // 刚收掉迷你岛，若此刻正处课间 → 把倒计时的常驻小岛补上
                LONGLONG t0 = 0;
                if (BreakInfoActive(&t0)) { pp = true; rr = t0; bb = true; animStep = 0; vv = 1.0f; islandMode = MODE_MINI_IN; }
            }
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_HOLIDAY)
    {
        // 特殊日期两段式（**大岛形状一动不动，只有文字在变**）：
        //   ① 先维持"下课了 + 时间" ② 文字渐渐淡出 ③ 换文案 ④ 「国庆节快乐」淡入 ⑤ 停一会儿再收回
        holidayStep++;
        if (holidayStep <= 24)        ta = 255 - 255 * holidayStep / 24;                             // 淡出 ≈0.5s
        else if (holidayStep == 25) { hh = true; wcscpy_s(gg, HolidayGreet()); ta = 0; FitBigWidth(NULL, gg, NULL); }    // 换文案
        else if (holidayStep <= 55)   ta = 255 * (holidayStep - 25) / 30;                            // 淡入 ≈0.6s
        else if (holidayStep <= 190)  ta = 255;                                             // 停留 ≈3s
        else if (ply)      { ta = 255; hh = false; islandMode = MODE_BIG_HOLD; ShowPlayerIsland(); }    // 祝福演完 → 接手播音乐
        else               { ta = 255; hh = false; P = 0; islandMode = MODE_BIG_OUT; }                 // 收回
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_MINI_OUT)
    {
        // 常驻小岛收回（与大岛收回同一套平滑逻辑）
        float t = (float)P / SLIDEOUT_STEPS;
        if (t > 1.0f) t = 1.0f;
        I = 1.0f - t;
        float k = 1.0f - easeInOutCubic(t);
        islandY = (int)(ISLAND_FINAL_Y * k);
        islandW = (int)(MINI_WIDTH  * k);
        islandH = (int)(MINI_HEIGHT * k);
        islandX = (B - islandW) / 2;
        P++;
        if (P > SLIDEOUT_STEPS)
        {
            P = 0;
            islandMode = MODE_IDLE;
            // 2026-11-29 修"长按停靠后整块画面消失"：副岛占着主位时不能把窗口藏了
            //（副岛画在同一个窗口上，藏了就全没了）。
            if (!SideAnim_Occupying() && !g_mgOn) ShowWindow(hMain, SW_HIDE);
            bb = false; pp = false; vv = 0.0f;
            hintVisible = false; ww = 0;
            islandW = ISLAND_MIN_WIDTH; islandH = ISLAND_MIN_HEIGHT; islandY = 0; I = 0.0f;
            return;
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else if (islandMode == MODE_BIG_OUT)
    {
        // 收回：平滑收缩上移，不抖
        float t = (float)P / SLIDEOUT_STEPS;
        if (t > 1.0f) t = 1.0f;
        I = 1.0f - t;
        float p = easeInOutCubic(t);            // 起步与收尾速度都为 0 → 全程顺滑，无突兀
        float k = 1.0f - p;
        islandY      = (int)(ISLAND_FINAL_Y * k);
        islandW  = (int)(bigW * k);
        islandH = (int)(bigH * k);
        islandX      = (B - islandW) / 2;
        P++;
        if (P > SLIDEOUT_STEPS)
        {
            P = 0;
            // 播放器岛在收回这段要一直保持"播放器内容"（不然会闪一下普通闹钟的字），到这儿才真正结束
            if (ply) { ply = false; ww = 0; hintVisible = false; }
            plyA = 255.0f; plyMix = false; ta = 255;     // 过渡状态一并清干净
            if (bigH != ISLAND_HEIGHT) { bigH = ISLAND_HEIGHT; ComputeCanvasSize(); }
            if (bb)                       // 收回结束时小岛还在等 → 直接接着弹小岛
            {
                hh = false;                           // 别带着消息标志进小岛（会画成空壳）
                animStep = 0; vv = 1.0f;
                sf = 0.0f; sf0 = 0.0f; sf1 = 0.0f;   // 小岛＝普通圆角
                islandMode = MODE_MINI_IN; R = NowMs();
                return;
            }
            if (ns && !g_mgOn)            // 没有小岛等着、但迷你岛开着 → 挂成迷你岛
            {
                nt = true; nv = 255; na = NowMs(); ai = -1; animStep = 0;
                hh = false;                           // 别带着消息标志进迷你岛
                vv = 1.0f; vv0 = 1.0f; vt = 1.0f; sf = 0.0f;   // 迷你岛＝四角圆角（悬浮样式）
                islandMode = MODE_NOTCH_IN; R = NowMs();
                return;
            }
            islandMode = MODE_IDLE;
            if (!SideAnim_Occupying() && !g_mgOn) ShowWindow(hMain, SW_HIDE);   // 停靠中：窗口留着显示副岛
            L = false;
            hh = false;
            islandW  = ISLAND_MIN_WIDTH;
            islandH = ISLAND_MIN_HEIGHT;
            islandY = 0;
            I = 0.0f;
            return;
        }
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
}

// 弹出前：定位 + 显示
void PrepareBackdropBeforeShow()
{
    EnsureBuffers();
    SetWindowPos(hMain, HWND_TOPMOST, cnv, 0, cw, ch, SWP_NOACTIVATE);
    ShowWindow(hMain, SW_SHOWNOACTIVATE);
    RegisterTouchWindow(hMain, 0);   // 触屏：让岛能收到触控（没触屏也无害）
}

// 取某个时段的开始/结束时间点（按 period 号 + 类型查表）
bool GetPeriodTime(int period, AlarmType type, int* hh, int* mm)
{
    for (const auto& a : jj)
        if (a.period == period && a.type == type) { *hh = a.hour; *mm = a.minute; return true; }
    return false;
}

// 当前是否处在"课间"，是则给出倒计时目标（下一节课开始时刻，NowMs 口径）
// 课间长度因时段而不同（有的 15 分钟，有的别的），这里直接用"下一节的开始 - 本节的下课"算，不写死
bool BreakInfoActive(LONGLONG* outTargetMs)
{
    SYSTEMTIME st; GetLocalTime(&st);
    int nowSec = st.wHour*3600 + st.wMinute*60 + st.wSecond;
    int minNow = st.wHour*60 + st.wMinute;
    LONGLONG base = NowMs() - (LONGLONG)nowSec*1000 - (LONGLONG)st.wMilliseconds;   // 今天零点
    for (int i = 0; i + 1 < pc; i++)
    {
        int eh, em, nh, nm;
        if (!GetPeriodTime(i, ALARM_TYPE_CLASS_END,   &eh, &em)) continue;
        if (!GetPeriodTime(i + 1, ALARM_TYPE_CLASS_START, &nh, &nm)) continue;
        int endMin = eh*60 + em, nextMin = nh*60 + nm;
        if (nextMin <= endMin) continue;                       // 跨天/异常，忽略
        if (nextMin - endMin > 45) continue;                   // 长课间（午休）不显示倒计时
        // 注意：这里**故意不看 PeriodEnabled** —— 倒计时（显示）与铃声（打钩）是两码事：
        // 我要求"每个课间都显示倒计时，但不必每个课间都响铃"，所以没打钩的时段也照样显示倒计时
        if (minNow >= endMin && minNow < nextMin)
        {
            *outTargetMs = base + (LONGLONG)nextMin*60*1000;
            return true;
        }
    }
    return false;
}

// 当前正在上第几节？给出这节课的开始/结束时刻（毫秒，今天零点起算）。
// 迷你岛底部那条进度线用它 —— BreakInfoActive 只给"下个节点"，算不出"这节上到哪了"。
bool ClassInProgress(LONGLONG* startMs, LONGLONG* endMs)
{
    SYSTEMTIME st; GetLocalTime(&st);
    int nowSec = st.wHour*3600 + st.wMinute*60 + st.wSecond;
    int minNow = st.wHour*60 + st.wMinute;
    LONGLONG base = NowMs() - (LONGLONG)nowSec*1000 - (LONGLONG)st.wMilliseconds;
    for (int i = 0; i < pc; i++)
    {
        int sh, sm, eh, em;
        if (!GetPeriodTime(i, ALARM_TYPE_CLASS_START, &sh, &sm)) continue;
        if (!GetPeriodTime(i, ALARM_TYPE_CLASS_END,   &eh, &em)) continue;
        int s2 = sh*60 + sm, e2 = eh*60 + em;
        if (e2 <= s2) continue;
        if (minNow >= s2 && minNow < e2)
        {
            *startMs = base + (LONGLONG)s2 * 60000;
            *endMs   = base + (LONGLONG)e2 * 60000;
            return true;
        }
    }
    return false;
}

// 刚下课的这一节，它的课间到几点结束？（下课瞬间调用，用来立刻起倒计时）
bool NextBreakTarget(LONGLONG* outTargetMs)
{
    SYSTEMTIME st; GetLocalTime(&st);
    int nowSec = st.wHour*3600 + st.wMinute*60 + st.wSecond;
    int minNow = st.wHour*60 + st.wMinute;
    LONGLONG base = NowMs() - (LONGLONG)nowSec*1000 - (LONGLONG)st.wMilliseconds;
    for (int i = 0; i + 1 < pc; i++)
    {
        int eh, em, nh, nm;
        if (!GetPeriodTime(i, ALARM_TYPE_CLASS_END,   &eh, &em)) continue;
        if (!GetPeriodTime(i + 1, ALARM_TYPE_CLASS_START, &nh, &nm)) continue;
        if (nh*60 + nm - (eh*60 + em) > 45) continue;          // 长课间（午休）不算
        if (eh*60 + em == minNow && nh*60 + nm > minNow)
        {
            *outTargetMs = base + (LONGLONG)(nh*60 + nm)*60*1000;
            return true;
        }
    }
    return false;
}

// 常驻小岛心跳（约 33ms）：刷倒计时 / 课间结束就收 / 提示淡入淡出 / 到秒才重绘
void MiniHoldTick()
{
    if (g_cdManual) { nt = false; pp = true; bb = true; }   // 手动倒计时：稳稳待在小岛形态，别被迷你岛的文本分支吃掉
#ifdef B3_LOG
    {
        FILE* f = fopen("D:/aab/b3.log", "a");
        if (f) { fprintf(f, "tick mode=%d nt=%d pp=%d bb=%d cd=%d left=%lld W=%d H=%d\n",
                         islandMode, nt?1:0, pp?1:0, bb?1:0, g_cdManual?1:0,
                         (long long)(rr - NowMs()), islandW, islandH); fclose(f); }
    }
#endif
    hh = false;          // 兜底：常驻岛期间一律按"不是消息"画

    // 手动倒计时：跟课间无关，只看自己那个 rr
    if (g_cdManual)
    {
        if (NowMs() >= rr) { g_cdManual = false; HideMiniIsland(); return; }
        // ⚠️ 2026-11-20 修：这里原来**直接 return**，一秒都不重绘。
        //    后果①倒计时数字永远停在起始值（实测卡在 14:59）；
        //    后果②画布停在变身那一帧，迷你岛的黑胶囊还叠在小岛上没被擦掉。
        //    每秒重绘一次就都好了（顺带把最后 60 秒变红也带上了）。
        int nowSec = (int)(NowMs() / 1000);
        if (nowSec != ai) { ai = nowSec; UpdateIslandDisplay(hMain, 1.0f, 255); }
        return;
    }

    LONGLONG tgt = 0;
    bool brk = BreakInfoActive(&tgt);
    if (brk)
    {
        if (!pp || rr != tgt) { pp = true; rr = tgt; ai = -1; }
    }
    else                               // 课间结束了
    {
        // 课间结束：留一小段窗口等"上课"闹钟，好让它直接变身，而不是先缩回再弹一次

        if (ja == 0) ja = NowMs();
        if (NowMs() - ja > 1600) { ja = 0; HideMiniIsland(); return; }
    }
    if (brk) ja = 0;                   // 还在课间 / 课间又开始了 → 清掉衔接窗口

    int nowSec = (int)(NowMs() / 1000);
    bool need = false;
    if (nowSec != ai) { ai = nowSec; need = true; }

    // 提示文字淡入淡出
    int target = hintVisible ? 255 : 0;
    if (ww != target)
    {
        int step = 42;
        if (ww < target) { ww += step; if (ww > target) ww = target; }
        else             { ww -= step; if (ww < target) ww = target; }
        need = true;
    }
    if (need) UpdateIslandDisplay(hMain, 1.0f, 255);
}

// 全局轮询（钩子不可用时的兜底）：鼠标/被提升为鼠标的触控都能查到
void PollGesture()
{
    static bool prevDown = false;
    POINT pt = { 0, 0 };
    bool mouseDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (mouseDown) GetCursorPos(&pt); else pt = g_touchPt;
    bool down = mouseDown || g_touchDown;   // 触控按下也算"按下"
    if (down && !prevDown)
    {
        if (IslandHitTest(pt))
        {
            if (!xx) { xx = true; yy = NowMs(); hintVisible = true; }
        }
        else
        {
            int cxm = B / 2;
            if (islandMode == MODE_IDLE && pt.y <= 40 && pt.x > cxm - bigW / 2 && pt.x < cxm + bigW / 2)
            { swipeDownDetected = true; swipeStartMs = NowMs(); swipeStartY = pt.y; }
        }
    }
    else if (!down && prevDown)
    {
        if (xx) { xx = false; hintVisible = false; }
        if (swipeDownDetected) swipeDownDetected = false;
    }
    prevDown = down;
}

// 交互心跳（约 100ms）：长按判满 → 关掉常驻小岛；下滑后停留够 3 秒 → 展开常驻小岛
void GestureTick()
{
    PollGesture();
    LONGLONG now = NowMs();

    if (xx && (islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD) && now - yy >= LONGPRESS_MS)
    {
        xx = false; hintVisible = false;                     // 长按关闭
        // G4（2026-11-24 用户）：多岛并行时长按倒计时 → 倒计时向上收回，
        // 副岛（实时时间）线性平移占据主岛位，成为"小迷你岛"；点击它可召唤回倒计时。
        int tSlot = -1;
        for (int k = 0; k < 2; k++) if (SideAnim_Kind(k) == SA_TIME) { tSlot = k; break; }
        if (tSlot >= 0)
        {
            nt = false; pp = false; hh = false;
            bb = true;      // 保住课间状态：别让"课间必显倒计时"的兜底把倒计时又弹回来
            ae = islandW; an = islandH; ao = islandY;
            islandMode = MODE_MINI_OUT; P = 0; R = NowMs();   // 倒计时向上收回
            SideAnim_OccupyLin(tSlot, (B - NOTCH_WIDTH) / 2, NOTCH_Y, NOTCH_WIDTH, NOTCH_HEIGHT);
            g_docked = true;                                   // 停靠中：兜底别再弹倒计时
        }
        else HideMiniIsland();
    }
    if (swipeDownDetected && now - swipeStartMs >= SWIPE_HOLD_MS)
    {
        POINT pt; GetCursorPos(&pt);
        if (islandMode == MODE_IDLE && pt.y - swipeStartY >= SWIPE_DY)
        {
            swipeDownDetected = false;                            // 下滑 → 展开迷你岛（实时时间归它）
            ns = true; SaveNotchCfg();
            ShowNotch();
        }
        else if (now - swipeStartMs > SWIPE_HOLD_MS + 5000) swipeDownDetected = false;   // 兜底，别一直挂着
    }
    // 2026-11-29 修"顶部下滑 3 秒展开迷你岛永远触发不了"：
    // 原来这里"没活儿就 KillTimer"，可手势判定恰恰发生在 IDLE（窗口 HTTRANSPARENT、
    // 收不到任何按下）→ 定时器一停就没人轮询鼠标位置，功能死锁。现在心跳常驻（120ms，
    // 只是读一下光标坐标，几乎不耗 CPU），由启动时的 SetTimer(hMain,12) 一直跑到退出。
    (void)xx;
}


void StartTimerThread()
{
    kk = CreateEvent(NULL, FALSE, FALSE, NULL);
    ll = CreateWaitableTimer(NULL, TRUE, NULL);
    mm = CreateThread(NULL, 0, TimerThreadProc, NULL, 0, NULL);
}

BOOL GetNextAlarmTime(FILETIME* pNextTime, AlarmType* pType, int* pPeriod)
{
    if (jj.empty()) return FALSE;
    SYSTEMTIME stNowUtc; GetSystemTime(&stNowUtc);
    FILETIME ftNowUtc; SystemTimeToFileTime(&stNowUtc, &ftNowUtc);
    ULONGLONG minDiff = ULLONG_MAX;
    bool found = false;
    AlarmType nextType = ALARM_TYPE_SINGLE;
    int nextPeriod = -1;
    FILETIME nextFT;
            // 手动倒计时：大岛收完落到迷你岛之后再切成小岛（放在循环外，周六没闹钟也得跑）
            if (gCdStartPending && g_cdManual && (islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_IN))
            {
                gCdStartPending = false;
                pp = true; bb = true; hh = false;
                nt = false; ae = islandW; an = islandH; ao = islandY;
                gw = MINI_WIDTH; gh = MINI_HEIGHT; gy = ISLAND_FINAL_Y; gJ = 7;
                oo = 0; vv0 = 1.0f; vt = 1.0f; sf0 = 1.0f; sf1 = 0.0f;
                skyClear = false;
                islandMode = MODE_TO_BIG;
                PrepareBackdropBeforeShow();
                SideShowTimeIfNeeded();
                R = NowMs();
            }
    for (const auto& alarm : jj)
    {
        if (!alarm.enabled) continue;
        SYSTEMTIME stLocal; GetLocalTime(&stLocal);
        SYSTEMTIME target = stLocal;
        target.wHour=alarm.hour;target.wMinute=alarm.minute;target.wSecond=alarm.second;target.wMilliseconds=0;
        SYSTEMTIME targetUtc;
        TzSpecificLocalTimeToSystemTime(NULL, &target, &targetUtc);
        FILETIME ftTarget; SystemTimeToFileTime(&targetUtc, &ftTarget);
        ULARGE_INTEGER uliCurrent, uliTarget;
        uliCurrent.LowPart=ftNowUtc.dwLowDateTime;uliCurrent.HighPart=ftNowUtc.dwHighDateTime;
        uliTarget.LowPart=ftTarget.dwLowDateTime;uliTarget.HighPart=ftTarget.dwHighDateTime;
        if (uliTarget.QuadPart <= uliCurrent.QuadPart)
        {
            ULONGLONG oneDay = 10000000ULL*60*60*24;
            uliTarget.QuadPart += oneDay;
            ftTarget.dwLowDateTime=(DWORD)uliTarget.LowPart;ftTarget.dwHighDateTime=(DWORD)uliTarget.HighPart;
        }
        ULONGLONG diff = uliTarget.QuadPart - uliCurrent.QuadPart;
        if (diff < minDiff) { minDiff=diff; nextFT=ftTarget; nextType=alarm.type; nextPeriod=alarm.period; found=true; }
    }
    if (found) { *pNextTime=nextFT; *pType=nextType; if (pPeriod) *pPeriod=nextPeriod; return TRUE; }
    return FALSE;
}

DWORD WINAPI TimerThreadProc(LPVOID lpParam)
{
    while (true)
    {
        FILETIME ftNext; AlarmType nextType; int nextPeriod = -1;
        if (!GetNextAlarmTime(&ftNext, &nextType, &nextPeriod))
        {
            if (WaitForSingleObject(kk, 60000) == WAIT_OBJECT_0) return 0;
            continue;
        }
        FILETIME ftNow; GetSystemTimeAsFileTime(&ftNow);
        ULARGE_INTEGER uliNow, uliNext;
        uliNow.LowPart=ftNow.dwLowDateTime;uliNow.HighPart=ftNow.dwHighDateTime;
        uliNext.LowPart=ftNext.dwLowDateTime;uliNext.HighPart=ftNext.dwHighDateTime;
        LONGLONG diffMs = (uliNext.QuadPart - uliNow.QuadPart) / 10000;
        if (diffMs < 0) diffMs = 0;
        while (diffMs > 0)
        {
            DWORD waitMs = (diffMs > 30000) ? 30000 : (DWORD)diffMs;
            if (WaitForSingleObject(kk, waitMs) == WAIT_OBJECT_0) return 0;
            GetSystemTimeAsFileTime(&ftNow);
            uliNow.LowPart=ftNow.dwLowDateTime;uliNow.HighPart=ftNow.dwHighDateTime;
            diffMs = (uliNext.QuadPart - uliNow.QuadPart) / 10000;
            if (diffMs < 0) diffMs = 0;
        }
        PostMessage(hMain, WM_ALARM_TRIGGER, (WPARAM)nextType, (LPARAM)nextPeriod);
        if (WaitForSingleObject(kk, 2000) == WAIT_OBJECT_0) return 0;
    }
    return 0;
}

// 找同目录的 alin.mp3（安装时会一并拷到我目录）
void AudioResolvePath()
{
    nn[0] = 0;
    wchar_t exe[MAX_PATH] = {0};
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return;
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (!slash) return;
    slash[1] = 0;
    swprintf_s(nn, L"%lsalin.mp3", exe);
    if (GetFileAttributesW(nn) == INVALID_FILE_ATTRIBUTES) nn[0] = 0;
}

// MCI 播 mp3：系统自带解码器，支持音量 0~1000
// 播 mp3。找不到文件就闭嘴，绝不弹框打扰（上课呢）
// 程序自己的图标（资源里那个 1 ICON）：托盘 / 任务栏 / 标题栏 都用它
HICON AppIcon(bool small)
{
    static HICON big = NULL, sml = NULL;
    HINSTANCE hi = GetModuleHandleW(NULL);
    if (small)
    {
        if (!sml) sml = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                          GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
        if (!sml) sml = LoadIcon(NULL, IDI_APPLICATION);
        return sml;
    }
    if (!big) big = LoadIconW(hi, MAKEINTRESOURCEW(1));
    if (!big) big = LoadIcon(NULL, IDI_APPLICATION);
    return big;
}

// ===== 放学 BGM《回家》：同目录找 Home.mp3 / Home.wav（没有就安静地不播）=====
// 状态量都声明在文件上方（DrawIsland 要用），这里只有路径和几个动作函数
wchar_t bgmPath[MAX_PATH] = {0};
// 《回家》的播放时刻：固定 19:30（2026-10-13 我要求 —— 从"放学那一下"挪出来，放学恢复打铃）
// 音乐岛（《回家》）触发时刻，按作息表分开（2026-11-04 我定的）：
//   初四夏季(0) 19:30 不变 / 冬季(1) 默认不弹 / 初四冬季(2) 提前到 18:30
const int BGM_HOUR = 19;
const int BGM_MIN  = 30;
static int BgmHour()
{
    if (tbl == 2) return 18;
    // 2026-11-29 修"全新安装永远不播《回家》"：tbl==1 原来返回 -1（=不播），
    // 而默认 tbl 就是 1 → 一首歌都听不到。冬季也和夏季一样 19:30 放。
    return 19;
}
static int BgmMinute()
{
    if (tbl == 2) return 30;
    return 30;
}
int  nb = -1;                      // 上次处理过的分钟；每分钟跟着走，用于"到点只放一次"

void HomeResolvePath()
{
    bgmPath[0] = 0;
    wchar_t exe[MAX_PATH] = {0};
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return;
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (!slash) return;
    slash[1] = 0;
    const wchar_t* cand[] = { L"Home.mp3", L"Home.wav", L"home.mp3", L"回家.mp3" };
    for (int i = 0; i < 4; i++)
    {
        swprintf_s(bgmPath, L"%ls%ls", exe, cand[i]);
        if (GetFileAttributesW(bgmPath) != INVALID_FILE_ATTRIBUTES) return;
    }
    bgmPath[0] = 0;
}
void BgmStop()
{
    if (!bgmPlay) return;
    mciSendStringW(L"close bgm", NULL, 0, NULL);      // 会顺带发一条 MCI_NOTIFY_ABORTED，不是"放完了"
    bgmPlay = false;
    bgmPause = false;
}
void BgmPause()
{
    if (!bgmPlay || bgmPause) return;
    if (mciSendStringW(L"pause bgm", NULL, 0, NULL) == 0) { bgmPause = true; plyPauseAt = NowMs(); }
}
void BgmResume()
{
    if (!bgmPlay || !bgmPause) return;
    if (mciSendStringW(L"resume bgm", NULL, 0, NULL) == 0) { bgmPause = false; plyPauseAt = 0; }
}
void BgmToggle() { if (bgmPause) BgmResume(); else BgmPause(); }

void BgmPlay()
{
    if (g_examOn) return;                    // 考试模式：放学音乐也不放
    StartAmp();          // 顺便把底部半圆的耳朵打开（MCI 拿不到 PCM，靠 WASAPI 回环）
    if (!bgmOn) return;
    if (!bgmPath[0]) HomeResolvePath();
    if (!bgmPath[0]) return;
    BgmStop();
    wchar_t cmd[MAX_PATH + 64];
    swprintf_s(cmd, L"open \"%ls\" type mpegvideo alias bgm", bgmPath);
    if (mciSendStringW(cmd, NULL, 0, NULL) != 0) return;
    int v = bgmV * 10; if (v < 0) v = 0; if (v > 1000) v = 1000;
    swprintf_s(cmd, L"setaudio bgm volume to %d", v);
    mciSendStringW(cmd, NULL, 0, NULL);
    bgmPlay = true;
    bgmPause = false;
    // 带 notify：曲子自然放完时系统会给主窗口发 MM_MCINOTIFY，我们据此自动收掉播放器岛。
    // 不这么做就只能轮询 status，而 MCI 的状态查询在某些驱动上会同步阻塞 UI 线程。
    mciSendStringW(L"play bgm from 0 notify", NULL, 0, hMain);
}

void AudioPlay(AlarmType type, int vol)
{
    if (!fuck) return;
    if (!nn[0]) AudioResolvePath();
    if (!nn[0]) return;
    mciSendStringW(L"close ilsaudio", NULL, 0, NULL);
    wchar_t cmd[MAX_PATH + 64];
    swprintf_s(cmd, L"open \"%ls\" type mpegvideo alias ilsaudio", nn);
    if (mciSendStringW(cmd, NULL, 0, NULL) != 0) return;
    // vol < 0 表示"用全局默认"（试听走这条）；否则用这一节课自己的音量
    if (vol < 0) vol = (type == ALARM_TYPE_CLASS_END) ? bellDnVolume : bellUpVolume;
    int v = vol * 10;
    if (v < 0) v = 0;
    if (v > 1000) v = 1000;
    swprintf_s(cmd, L"setaudio ilsaudio volume to %d", v);
    mciSendStringW(cmd, NULL, 0, NULL);
    mciSendStringW(L"play ilsaudio from 0", NULL, 0, NULL);
}
void AudioStop() { mciSendStringW(L"close ilsaudio", NULL, 0, NULL); }

// 独立试听：从文件时长的 pct% 处开始放。固定 80% 音量，不读也不改任何铃音配置。
static void AudioPreview(int pct)
{
    if (g_examOn) return;                    // 考试模式：试听同样禁掉
    if (!nn[0]) AudioResolvePath();
    if (!nn[0]) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    mciSendStringW(L"close ilstry", NULL, 0, NULL);
    wchar_t cmd[MAX_PATH + 64];
    swprintf_s(cmd, L"open \"%ls\" type mpegvideo alias ilstry", nn);
    if (mciSendStringW(cmd, NULL, 0, NULL) != 0) return;
    wchar_t buf[64] = { 0 };
    mciSendStringW(L"status ilstry length", buf, 64, NULL);
    int len = _wtoi(buf);
    if (len < 1000) len = 30000;                 // 拿不到时长就按 30 秒算
    int from = len * pct / 100;
    swprintf_s(cmd, L"setaudio ilstry volume to 800");
    mciSendStringW(cmd, NULL, 0, NULL);
    swprintf_s(cmd, L"play ilstry from %d", from);
    mciSendStringW(cmd, NULL, 0, NULL);
}

// 播放别占着 UI 线程：MCI 的 open/play 会同步等解码器就绪（实测卡 ~200ms），
// 这 200ms 正好把"岛弹出 / 变身"的第一帧挡住，看着就是"动画卡了一下才动"。
// 丢到后台线程放 → 画面和声音同时开始。
struct AudioJob { AlarmType type; int vol; };
static DWORD WINAPI TryThreadProc(LPVOID p) { AudioPreview((int)(INT_PTR)p); return 0; }
static void AudioPreviewAsync(int pct)
{
    HANDLE h = CreateThread(NULL, 0, TryThreadProc, (LPVOID)(INT_PTR)pct, 0, NULL);
    if (h) CloseHandle(h);
}

static DWORD WINAPI AudioThreadProc(LPVOID p)
{
    AudioJob* cw = (AudioJob*)p;
    AudioPlay(cw->type, cw->vol);
    delete cw;
    return 0;
}
void AudioPlayAsync(AlarmType type)          // 试听：用全局音量
{
    if (g_examOn) return;                    // 考试模式：一点声音都不许有
    AudioJob* cw = new AudioJob{ type, -1 };
    HANDLE h = CreateThread(NULL, 0, AudioThreadProc, cw, 0, NULL);
    if (h) CloseHandle(h);      // 不 Join：让它自己放完
    else delete cw;
}
// 到点响铃：带这一节课自己的音量
void AudioPlayAsyncVol(AlarmType type, int vol)
{
    if (g_examOn) return;                    // 考试模式：上下课铃也一起禁掉
    AudioJob* cw = new AudioJob{ type, vol };
    HANDLE h = CreateThread(NULL, 0, AudioThreadProc, cw, 0, NULL);
    if (h) CloseHandle(h);
    else delete cw;
}

void LoadAudioCfg()
{
    HKEY hKey; DWORD v = 0, sz = sizeof(v);
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        if (RegQueryValueEx(hKey, L"AudioOn", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS)
            fuck = (v != 0);
        v = 30; sz = sizeof(v);
        if (RegQueryValueEx(hKey, L"AudioVol", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS)
        { bellUpVolume = bellDnVolume = (int)v; }                     // 老版本的单音量 → 迁移成两路
        v = (DWORD)bellUpVolume; sz = sizeof(v);
        if (RegQueryValueEx(hKey, L"AudioVolStart", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) bellUpVolume = (int)v;
        v = (DWORD)bellDnVolume; sz = sizeof(v);
        if (RegQueryValueEx(hKey, L"AudioVolEnd", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) bellDnVolume = (int)v;
        v = 1; sz = sizeof(v);
        if (RegQueryValueEx(hKey, L"HomeOn", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) bgmOn = (v != 0);
        v = 15; sz = sizeof(v);
        if (RegQueryValueEx(hKey, L"HomeVol", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) bgmV = (int)v;
        if (bgmV < 0) bgmV = 0; if (bgmV > 100) bgmV = 100;
        if (bellUpVolume < 0) bellUpVolume = 0; if (bellUpVolume > 100) bellUpVolume = 100;
        if (bellDnVolume < 0) bellDnVolume = 0; if (bellDnVolume > 100) bellDnVolume = 100;
        DWORD mu = 0x7FF, md = 0x7FF; sz = sizeof(DWORD);
        if (RegQueryValueEx(hKey, L"BellUpMask", NULL, NULL, (LPBYTE)&mu, &sz) != ERROR_SUCCESS) mu = 0x7FF;
        sz = sizeof(DWORD);
        if (RegQueryValueEx(hKey, L"BellDownMask", NULL, NULL, (LPBYTE)&md, &sz) != ERROR_SUCCESS) md = 0x7FF;
        for (int i = 0; i < 11; i++)
        {
            bellUp[i] = (mu & (1u << i)) != 0;
            bellDn[i] = (md & (1u << i)) != 0;
        }
        // 22 个音量打包成一个 22 字节的二进制值（不加 22 个键）
        BYTE bv[22] = { 0 };
        DWORD bsz = sizeof(bv);
        if (RegQueryValueEx(hKey, L"BellVols", NULL, NULL, bv, &bsz) == ERROR_SUCCESS && bsz >= 22)
        {
            for (int i = 0; i < 11; i++)
            {
                bellUpVol[i] = bv[i];
                bellDnVol[i] = bv[11 + i];
                if (bellUpVol[i] < 0) bellUpVol[i] = 0; if (bellUpVol[i] > 100) bellUpVol[i] = 100;
                if (bellDnVol[i] < 0) bellDnVol[i] = 0; if (bellDnVol[i] > 100) bellDnVol[i] = 100;
            }
        }
        RegCloseKey(hKey);
    }
    AudioResolvePath();
}
void SaveAudioCfg()
{
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD v = fuck ? 1 : 0;
        RegSetValueEx(hKey, L"AudioOn", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        v = (DWORD)bellUpVolume;
        RegSetValueEx(hKey, L"AudioVolStart", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        v = (DWORD)bellDnVolume;
        RegSetValueEx(hKey, L"AudioVolEnd", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        v = bgmOn ? 1 : 0;
        RegSetValueEx(hKey, L"HomeOn", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        v = (DWORD)bgmV;
        RegSetValueEx(hKey, L"HomeVol", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        DWORD mu = 0, md = 0;
        for (int i = 0; i < 11; i++)
        {
            if (bellUp[i]) mu |= (1u << i);
            if (bellDn[i]) md |= (1u << i);
        }
        RegSetValueEx(hKey, L"BellUpMask",   0, REG_DWORD, (LPBYTE)&mu, sizeof(mu));
        RegSetValueEx(hKey, L"BellDownMask", 0, REG_DWORD, (LPBYTE)&md, sizeof(md));
        BYTE bv[22] = { 0 };
        for (int i = 0; i < 11; i++) { bv[i] = (BYTE)bellUpVol[i]; bv[11 + i] = (BYTE)bellDnVol[i]; }
        RegSetValueEx(hKey, L"BellVols", 0, REG_BINARY, bv, 22);
        RegCloseKey(hKey);
    }
}

void LoadSkyCfg()
{
    HKEY hKey;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        DWORD v = 38, sz = sizeof(v);
        if (RegQueryValueEx(hKey, L"SkyBright", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS)
        {
            skyBr = (int)v;
            // 旧默认 38 是"为了不抢视野压暗一半"的档位，现在改成以天空为底，一律提到全亮
            if (skyBr <= 38) skyBr = 100;
        }
        // DebugHud 必须在这里读 —— 之前写成在 RegCloseKey 之后读，用的是野句柄，
        // 静默失败，HUD 开关永远读不出来（2026-11-05 另一个 AI 审出来的）。
        DWORD hd = 0, hz = sizeof(hd);
        if (RegQueryValueExW(hKey, L"DebugHud", NULL, NULL, (LPBYTE)&hd, &hz) == ERROR_SUCCESS)
            g_hud = (hd != 0);
        // 动画速度：同样必须在这个块里读（同样的野句柄坑，绝不能再踩一次）
        DWORD av = 100, asz = sizeof(av);
        if (RegQueryValueExW(hKey, L"AnimSpeed", NULL, NULL, (LPBYTE)&av, &asz) == ERROR_SUCCESS)
        {
            int v2 = (int)av;
            if (v2 < 50) v2 = 50;
            if (v2 > 200) v2 = 200;
            g_animSpeed = v2 / 100.0f;
        }
        RegCloseKey(hKey);
    }
    if (skyBr < 0) skyBr = 0;
    if (skyBr > 100) skyBr = 100;
    if (skyBr > 100) skyBr = 100;
    HKEY h2;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &h2) == ERROR_SUCCESS)
    {
        DWORD a = 0, b = 0, sz = sizeof(DWORD);
        if (RegQueryValueEx(h2, L"SkyAnimReplay", NULL, NULL, (LPBYTE)&a, &sz) == ERROR_SUCCESS) skyReplay = (a != 0);
        sz = sizeof(DWORD); DWORD pf = 1;
        if (RegQueryValueEx(h2, L"PageFlip", NULL, NULL, (LPBYTE)&pf, &sz) == ERROR_SUCCESS) pageFlipAnim = (pf != 0);
        sz = sizeof(DWORD);
        if (RegQueryValueEx(h2, L"NotchAlpha", NULL, NULL, (LPBYTE)&b, &sz) == ERROR_SUCCESS) notchA = (int)b;
        sz = sizeof(DWORD);
        DWORD c2 = 1;
        if (RegQueryValueEx(h2, L"SkyOn", NULL, NULL, (LPBYTE)&c2, &sz) == ERROR_SUCCESS) skyEn = (c2 != 0);
        sz = sizeof(DWORD); DWORD sr = 0xFFFFFFFF;
        if (RegQueryValueEx(h2, L"SunRise", NULL, NULL, (LPBYTE)&sr, &sz) == ERROR_SUCCESS) sunRiseMin = (int)sr;
        sz = sizeof(DWORD); DWORD ss = 0xFFFFFFFF;
        if (RegQueryValueEx(h2, L"SunSet", NULL, NULL, (LPBYTE)&ss, &sz) == ERROR_SUCCESS) sunSetMin = (int)ss;
        sz = sizeof(DWORD); DWORD sd = 0;
        if (RegQueryValueEx(h2, L"SunDay", NULL, NULL, (LPBYTE)&sd, &sz) == ERROR_SUCCESS) sunDay = (int)sd;
        RegCloseKey(h2);
    }
    if (notchA < 5) notchA = 5;
    if (notchA > 100) notchA = 100;
}
void SaveSkyCfg()
{
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD v = (DWORD)skyBr;
        RegSetValueEx(hKey, L"SkyBright", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        DWORD r = skyReplay ? 1 : 0;
        RegSetValueEx(hKey, L"SkyAnimReplay", 0, REG_DWORD, (LPBYTE)&r, sizeof(r));
        DWORD pfv = pageFlipAnim ? 1 : 0;
        RegSetValueEx(hKey, L"PageFlip", 0, REG_DWORD, (LPBYTE)&pfv, sizeof(pfv));
        DWORD na2 = (DWORD)notchA;
        RegSetValueEx(hKey, L"NotchAlpha", 0, REG_DWORD, (LPBYTE)&na2, sizeof(na2));
        DWORD so2 = skyEn ? 1 : 0;
        RegSetValueEx(hKey, L"SkyOn", 0, REG_DWORD, (LPBYTE)&so2, sizeof(so2));
        if (sunDay && sunRiseMin >= 0 && sunSetMin > sunRiseMin)
        {
            DWORD r2 = (DWORD)sunRiseMin, s2 = (DWORD)sunSetMin, d2 = (DWORD)sunDay;
            RegSetValueEx(hKey, L"SunRise", 0, REG_DWORD, (LPBYTE)&r2, sizeof(r2));
            RegSetValueEx(hKey, L"SunSet",  0, REG_DWORD, (LPBYTE)&s2, sizeof(s2));
            RegSetValueEx(hKey, L"SunDay",  0, REG_DWORD, (LPBYTE)&d2, sizeof(d2));
        }
        RegCloseKey(hKey);
    }
}


static void SavePerfCfg()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0,
                        KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
    {
        DWORD v = (gFrameMs > 20) ? 1 : 0;
        RegSetValueExW(k, L"LowPerf", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegCloseKey(k);
    }
}

static void LoadPerfCfg()
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        DWORD v = 0, sz = sizeof(v);
        if (RegQueryValueExW(k, L"LowPerf", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS && v)
            gFrameMs = 33;
        RegCloseKey(k);
    }
}


// 第 i 个时段是否勾选（按 period 字段找；老代码用 i*2 取下标，排序后就对不上了 —— 那是个真 bug）
// 妈了个巴子的，早年这里按下标 i*2 找勾选状态，排序之后全错位了 —— 我还以为自己没勾
bool PeriodEnabled(int i)
{
    for (const auto& a : jj) if (a.period == i) return a.enabled;
    return false;
}
void SetPeriodEnabled(int i, bool en)
{
    for (auto& a : jj) if (a.period == i) a.enabled = en;
}

void LoadPeriodEnabled()
{
    HKEY hKey;
    bool found = false;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        DWORD dwData = 0, dwSize = sizeof(dwData);
        if (RegQueryValueEx(hKey, L"PeriodEnabled", NULL, NULL, (LPBYTE)&dwData, &dwSize) == ERROR_SUCCESS)
        {
            found = true;
            for (int i = 0; i < pc; i++)
                SetPeriodEnabled(i, (dwData & (1 << i)) != 0);
        }
        // 2026-11-28：弹窗开关（缺省全开，保持老行为）
        DWORD sz2 = sizeof(DWORD), v2 = 0x7FF;
        if (RegQueryValueEx(hKey, L"PopOnMask", NULL, NULL, (LPBYTE)&v2, &sz2) == ERROR_SUCCESS) popOnMask = v2;
        sz2 = sizeof(DWORD); v2 = 0x7FF;
        if (RegQueryValueEx(hKey, L"SchedPopMask", NULL, NULL, (LPBYTE)&v2, &sz2) == ERROR_SUCCESS) schedPopMask = v2;
        sz2 = sizeof(DWORD); v2 = 1;
        if (RegQueryValueEx(hKey, L"PopUpAll", NULL, NULL, (LPBYTE)&v2, &sz2) == ERROR_SUCCESS) popUpAll = (v2 != 0);
        sz2 = sizeof(DWORD); v2 = 1;
        if (RegQueryValueEx(hKey, L"PopDnAll", NULL, NULL, (LPBYTE)&v2, &sz2) == ERROR_SUCCESS) popDnAll = (v2 != 0);
        RegCloseKey(hKey);
    }
    for (int i = 0; i < 11; i++)
    {
        popOn[i] = (popOnMask & (1u << i)) != 0;
        schedPopOn[i] = (schedPopMask & (1u << i)) != 0;
    }
    if (!found)
    {
        DWORD defaultMask = 0;
        for (int i = pc - 4; i < pc; i++) if (i >= 0) defaultMask |= (1 << i);   // 最后 4 节
        for (int i = 0; i < pc; i++)
            SetPeriodEnabled(i, (defaultMask & (1 << i)) != 0);
        SavePeriodEnabled();
    }
}

// 大岛上方文字（2026-11-04 可自定义，默认还是"上课了/下课了"）
wchar_t g_msgStart[32] = L"上课了";
wchar_t g_msgEnd[32]   = L"下课了";

void LoadMsgCfg()
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    wchar_t b[32] = { 0 };
    DWORD sz = sizeof(b), type = 0;
    if (RegQueryValueExW(k, L"MsgStart", NULL, &type, (LPBYTE)b, &sz) == ERROR_SUCCESS && b[0])
        wcscpy_s(g_msgStart, b);
    sz = sizeof(b);
    if (RegQueryValueExW(k, L"MsgEnd", NULL, &type, (LPBYTE)b, &sz) == ERROR_SUCCESS && b[0])
        wcscpy_s(g_msgEnd, b);
    RegCloseKey(k);
}
void SaveMsgCfg()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExW(k, L"MsgStart", 0, REG_SZ, (LPBYTE)g_msgStart, (DWORD)((wcslen(g_msgStart) + 1) * sizeof(wchar_t)));
    RegSetValueExW(k, L"MsgEnd",   0, REG_SZ, (LPBYTE)g_msgEnd,   (DWORD)((wcslen(g_msgEnd)   + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}

// 大岛上的"事件标签"文案（画岛和量宽度都用它，避免两处写不一样）
void AlarmLabel(AlarmType t, wchar_t* out)
{
    if (t == ALARM_TYPE_CLASS_START)      wcscpy_s(out, 32, g_msgStart);
    else if (t == ALARM_TYPE_CLASS_END)   wcscpy_s(out, 32, g_msgEnd);
    else                                  wcscpy_s(out, 32, g_customText);
}

// 让大岛宽度贴合文字：量出标签与主文字里更宽的那个，再加上留白
// （原来固定屏宽 50%，写"下课了"时两侧空一大片；现在字占多少岛就多宽，有上下限兜底）
void FitBigWidth(const wchar_t* label, const wchar_t* big, const wchar_t* extra, int extraPx)
{
    int fsLarge = (int)(12 + ((int)(ISLAND_HEIGHT*0.62) - 12));
    int fsSmall = (int)(8  + ((int)(ISLAND_HEIGHT*0.20) - 8 ));
    if (fsLarge < 12) fsLarge = 12;
    if (fsSmall < 8)  fsSmall = 8;
    HDC dc = GetDC(NULL);
    SIZE s1 = {0,0}, s2 = {0,0}, s3 = {0,0};
    HGDIOBJ old = SelectObject(dc, GetCachedFont(fsLarge, true));
    if (big && big[0])   GetTextExtentPoint32W(dc, big,   (int)wcslen(big),   &s1);
    if (extra && extra[0]) GetTextExtentPoint32W(dc, extra, (int)wcslen(extra), &s3);
    SelectObject(dc, GetCachedFont(fsSmall, false));
    if (label && label[0]) GetTextExtentPoint32W(dc, label, (int)wcslen(label), &s2);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    int need = s1.cx;
    if (s3.cx > need) need = s3.cx;
    if (s2.cx > need) need = s2.cx;
    need += 120 + extraPx;                           // 左右各留 60 的呼吸空间（extraPx 给播放键等托底）
    int lo = B * 22 / 100, hi = B * 92 / 100;        // 最短/最长（别太窄也别顶到屏幕边）
    if (need < lo) need = lo;
    if (need > hi) need = hi;
    bigW = need;
    ComputeCanvasSize();
}

// 播放器下面那行"长按关闭播放器"只显示一小会儿，之后自己淡掉（一直挂着太吵）
LONGLONG plyHintUntil = 0;

// 让大岛以"音乐播放器"样式出现并常驻。
// 三种来路都要照顾到：
//   ① 大岛正定格（islandMode= MODE_BIG_HOLD）→ 形状不动，内容换成播放器，并把定格时间顶到很久以后
//   ② 小岛/迷你岛在显示（islandMode= MODE_MINI_IN/7/11/12）→ 直接放大变身成大岛
//   ③ 什么都没显示（islandMode= MODE_IDLE）→ 照常从最小尺寸弹出
//   ④ 节日两段式正在演（islandMode= MODE_HOLIDAY）→ 先别抢，等它演完（见 AnimTick 里 islandMode= MODE_HOLIDAY 的收尾）
void ShowPlayerIsland()
{
    if (g_examOn) return;           // 考试模式：播放器岛也不许弹
    // 2026-11-29：占用主位的副岛先收掉（同上：别让它叠在播放器大岛上）
    if (SideAnim_Occupying())
    {
        int occK = SideAnim_OccupiedKind();
        if (occK != SA_NONE) SideHide(occK);
        g_docked = false;
    }
    bool grow = (bigH != PLAYER_H || bigW != PLAYER_W);            // 现在的尺寸是不是"播放器尺寸"
    ply = true;
    plyA = 255.0f; plyMix = false;                              // 默认完全不透明；要走过渡再单独置
    ww = 255; plyHintUntil = NowMs() + 8000;                    // 露一下"长按关闭播放器"
    if (islandMode == MODE_HOLIDAY) return;                                        // 节日两段式优先级更高（它收尾时会再叫一次）
    CoverLoad();                                                // 每次进场重读一次封面（我可能刚放进来）
    bigH = PLAYER_H;                                            // 播放器比普通大岛高
    bigW = PLAYER_W;                                               // 也比普通大岛长
    ComputeCanvasSize();

    // 2026-11-29：弹出/变大还在途中 → 目标尺寸一起改成播放器尺寸，
    // 否则会以 80 高落地、却按 124 的播放器版式画（错位）
    if (islandMode == MODE_BIG_IN || islandMode == MODE_TO_BIG)
    {
        gw = PLAYER_W; gh = PLAYER_H;
        hideAtMs = NowMs() + PLAYER_LONG;
        return;
    }
    if (islandMode == MODE_BIG_HOLD && !grow)                                        // 已经是大岛且尺寸已对 → 原地换内容
    {
        hideAtMs = NowMs() + PLAYER_LONG;
        UpdateIslandDisplay(hMain, 1.0f, 255);
        return;
    }
    if (islandMode == MODE_IDLE)                                                 // 什么都没显示 → 从最小尺寸弹出
    {
        islandW = ISLAND_MIN_WIDTH; islandH = ISLAND_MIN_HEIGHT; islandY = 0; islandX = (B - islandW) / 2;
        vv0 = 0.0f; vt = 0.0f; vv = 0.0f;
        sf0 = 0.0f; sf1 = 0.0f; sf = 0.0f;
        animStep = 0; I = 0.0f; islandMode = MODE_BIG_IN;
        PrepareBackdropBeforeShow();
        R = NowMs();
        return;
    }
    // 其余情况（大岛定格里但尺寸还是普通大岛 / 小岛 / 迷你岛）→ 走放大变身，长成播放器那个长方形。
    // 同时开"接场过渡"：前 40% 把「下课了」淡出去，后 65% 播放器再淡进来（见 AnimTick 的 islandMode= MODE_TO_BIG）。
    ae = islandW; an = islandH; ao = islandY;                                     // 从当前尺寸接着长，接缝处不跳
    sf0 = sf; sf1 = 0.0f; nt = false;
    gw = bigW; gh = bigH; gy = ISLAND_FINAL_Y; gJ = 3;
    vv0 = 0.0f; vt = 0.0f; oo = 0; islandMode = MODE_TO_BIG;
    // ★ 这条变身路以前漏了 hideAtMs：hideAtMs 还是上一轮的（比如 AI 岛收回时设的 +5 秒），
    //   早过期 → 下一帧就被当"该收了"，islandMode 变 4 把 ply 清掉，播放器刚出来就没了。
    hideAtMs = NowMs() + PLAYER_LONG;
    plyMix = true; plyA = 0.0f; ta = 255;
    R = NowMs();
}

// 收掉播放器：停音乐 + 收回大岛
void ClosePlayer()
{
    BgmStop();
    ply = false;
    bgmPause = false;
    if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD) { P = 0; islandMode = MODE_BIG_OUT; R = NowMs(); }
    else UpdateIslandDisplay(hMain, 1.0f, 255);
}

void PlayerTick()
{
    LONGLONG now = NowMs();
    // 按了暂停后 5 秒还没继续播 → 自动把播放器收掉（我要求）
    if (ply && bgmPause && plyPauseAt && now - plyPauseAt >= PLAYER_PAUSE_CLOSE_MS)
    {
        ClosePlayer();
        return;
    }
    if (now < plyHintUntil)
    {
        if (ww < 255) { ww = 255; UpdateIslandDisplay(hMain, 1.0f, 255); }
        return;
    }
    if (ww > 0)
    {
        ww -= 26; if (ww < 0) ww = 0;
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
}

// 点在播放/暂停键上？是就切一下，并返回 true（顺便别让这一下还去当"长按"）
bool PlayerButtonHit(POINT ptScreen)
{
    // 必须"确实画着播放器"才算数：放学那一下大岛是按普通高度弹的（bigH 还没换成播放器高度），
    // 那时按钮根本没画，plyBtn 里是上一轮的残留坐标，认了就会莫名其妙把音乐暂停。
    if (!ply || bigH != PLAYER_H || plyA < 128.0f) return false;
    if (plyBtn.right <= plyBtn.left) return false;
    if (ptScreen.x < plyBtn.left || ptScreen.x >= plyBtn.right ||
        ptScreen.y < plyBtn.top  || ptScreen.y >= plyBtn.bottom) return false;
    BgmToggle();
    plyHintUntil = NowMs() + 4000;      // 点一下把提示再叫出来几秒
    ww = 255;
    UpdateIslandDisplay(hMain, 1.0f, 255);
    return true;
}

void LoadTimeTable()
{
    HKEY hKey; DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        if (RegQueryValueEx(hKey, L"TimeTable", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) tbl = (int)v;
        RegCloseKey(hKey);
    }
    if (tbl < 0 || tbl > 2) tbl = 1;                       // 认不出就用"冬季"
    pc = (tbl == 0) ? 11 : (tbl == 2 ? 10 : 9);   // 初四冬季 10 节（早读已删，只剩午自习）
    ff = (tbl == 0) ? ffA : (tbl == 1 ? ffB : ffC);
}
void SaveTimeTable()
{
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD v = (DWORD)tbl;
        RegSetValueEx(hKey, L"TimeTable", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegCloseKey(hKey);
    }
}

void SavePeriodEnabled()
{
    DWORD dwData = 0;
    for (int i = 0; i < pc; i++)
        if (PeriodEnabled(i)) dwData |= (1 << i);
    DWORD po = 0, sp = 0;
    for (int i = 0; i < 11; i++)
    {
        if (popOn[i]) po |= (1u << i);
        if (schedPopOn[i]) sp |= (1u << i);
    }
    popOnMask = po; schedPopMask = sp;
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        RegSetValueEx(hKey, L"PeriodEnabled", 0, REG_DWORD, (LPBYTE)&dwData, sizeof(dwData));
        RegSetValueEx(hKey, L"PopOnMask", 0, REG_DWORD, (LPBYTE)&po, sizeof(po));
        RegSetValueEx(hKey, L"SchedPopMask", 0, REG_DWORD, (LPBYTE)&sp, sizeof(sp));
        DWORD u = popUpAll ? 1 : 0, d2 = popDnAll ? 1 : 0;
        RegSetValueEx(hKey, L"PopUpAll", 0, REG_DWORD, (LPBYTE)&u, sizeof(u));
        RegSetValueEx(hKey, L"PopDnAll", 0, REG_DWORD, (LPBYTE)&d2, sizeof(d2));
        RegCloseKey(hKey);
    }
}

void CreateTrayIcon(HWND hWnd)
{
    NOTIFYICONDATA nid = {0};
    nid.cbSize = sizeof(NOTIFYICONDATA);
    nid.hWnd = hWnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = AppIcon();
    wcscpy_s(nid.szTip, L"mobile");
    BOOL ok = Shell_NotifyIcon(NIM_ADD, &nid);
    if (nid.hIcon) DestroyIcon(nid.hIcon);
    // 2026-12-02：开机自启动时任务是抢在托盘就绪前跑的，NIM_ADD 会失败 → 图标永远不出现，
    // 看着就像"自启动没生效"。失败就每 2 秒重试，15 次还没成就放弃（别无限刷）。
    static int tries = 0;
    if (hWnd)
    {
        if (ok) { KillTimer(hWnd, 40); tries = 0; }
        else if (tries < 15) { tries++; SetTimer(hWnd, 40, 2000, NULL); }
    }
}

void RemoveTrayIcon(HWND hWnd)
{
    NOTIFYICONDATA nid = {0};
    nid.cbSize = sizeof(NOTIFYICONDATA);
    nid.hWnd = hWnd;
    nid.uID = 1;
    Shell_NotifyIcon(NIM_DELETE, &nid);
}

// 今天下一个"上课"时刻（只看 CLASS_START，不看下课/自定义提醒）。
// 点迷你岛时用它做"下节预告"——教室里最常问的就是"下节什么课、几点"。
bool NextClassStart(int* hh, int* mm, int* period, bool forSchedule)
{
    SYSTEMTIME st; GetLocalTime(&st);
    int curMin = st.wHour * 60 + st.wMinute;
    int best = -1;
    // ⚠️ 2026-11-21 修（用户报"上午课表错、下午对"）：
    // 课表查询必须忽略 a.enabled（那是"要不要响铃"的勾选，用户只勾了下午几节，
    // 于是上午查"下一节"永远跳到下午，显示成下午的科目 —— 周四第三节显示体育就是这么来的）。
    // "这节课是否存在"由 g_segOn 决定（删掉的段 LoadAlarmTimes 根本不生成），跟响铃勾选无关。
    auto usable = [&](const AlarmTime& a) -> bool {
        if (a.type != ALARM_TYPE_CLASS_START) return false;
        if (forSchedule) return true;             // 课表：不看响铃勾选
        return a.enabled;                         // 提醒：看勾选
    };
    for (const auto& a : jj)
    {
        if (!usable(a)) continue;
        int m = a.hour * 60 + a.minute;
        if (m > curMin && (best < 0 || m < best)) best = m;
    }
    if (best < 0) return false;
    *hh = best / 60; *mm = best % 60;
    if (period)
    {
        for (const auto& a : jj)
        {
            if (!usable(a)) continue;
            if (a.hour * 60 + a.minute == best) { *period = a.period; break; }
        }
    }
    return true;
}

void ShowNextAlarmTime()
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    int curMin = st.wHour * 60 + st.wMinute;
    int nextMin = -1;
    for (const auto& alarm : jj)
    {
        if (!alarm.enabled) continue;              // 没打钩的不算
        int alm = alarm.hour * 60 + alarm.minute;
        if (alm > curMin) { nextMin = alm; break; }
    }
    if (nextMin < 0)
    {
        for (const auto& alarm : jj)
            if (alarm.enabled) { nextMin = alarm.hour * 60 + alarm.minute; break; }
    }
    if (nextMin >= 0)
    {
        wchar_t msg[64];
        swprintf_s(msg, L"下次提醒时间为 %02d:%02d", nextMin / 60, nextMin % 60);
        ShowMessageIsland(msg);
    }
    else
    {
        ShowMessageIsland(L"暂无提醒时间");
    }
}

// ===== 设置窗口：真·系统窗口（标准控件，会出现在任务栏里）=====
HWND stw = NULL;                  // 设置窗口
HWND sPeriod[11] = {0};           // 时段勾选框（＝到点弹岛）
HWND sPopChk[11] = {0};            // 2026-11-28：每节课"弹上下课弹窗"
HWND sSchedPopChk[11] = {0};       // 2026-11-28：每节课"弹课程表"
HWND sPopUpAll = NULL, sPopDnAll = NULL;   // 上课/下课弹窗总开关
HWND sBellUp[11] = {0};           // 每节课的上课铃勾选
HWND sBellDn[11] = {0};           // 每节课的下课铃勾选
HWND sBellUpVol[11] = {0};        // 每节课的上课铃音量滑块
HWND sBellDnVol[11] = {0};        // 每节课的下课铃音量滑块
HWND sBellUpPct[11] = {0};        // 上课铃音量百分比
HWND sBellDnPct[11] = {0};        // 下课铃音量百分比
HWND sTryPos = NULL;              // 试听进度条（0~100%）
HWND sTryPct = NULL;              // 试听位置百分比
HWND sMsgStartEdit = NULL;
HWND sMsgEndEdit = NULL;
HWND sPerCombo = NULL, sPerStart = NULL, sPerEnd = NULL;
HWND sShotTime = NULL, sShotText = NULL, sShotKind = NULL, sShotList = NULL;
HWND sColTarget = NULL, sPal[16] = { 0 }, sColOn = NULL;
HWND sHud = NULL;
HWND sAnimSpd = NULL, sAnimSpdPct = NULL;
HWND sCdMin = NULL, sCdLabel = NULL;
HWND sTbl[3] = {0};               // （已废弃：主页改成动态作息列表 2026-11-25 D）
HWND sSchedItem[MAX_SCHEDULES] = {0};   // 主页：动态作息单选项
HWND sSchedHint = NULL;                 // 主页：作息列表下面的说明（跟着列表长度走）
int  sSchedHintX = 0, sSchedHintY0 = 0;
HWND sVol[3] = {0};               // 音量滑块：0=上课铃 1=下课铃 2=《回家》
HWND sVolPct[3] = {0};            // 音量百分比
HWND sBgmOn = NULL;               // 放学播放《回家》
HWND sAudioOn = NULL, sHoliday = NULL, sMini = NULL;
HWND sLowPerf = NULL;                    // 低配模式勾选框
HWND sSkyBr = NULL, sSkyBrPct = NULL;   // 天空亮度滑块 + 百分比
HWND sNotchA = NULL, sNotchAPct = NULL; // 迷你岛静止透明度滑块 + 百分比
HWND sSkyRe = NULL, sSkyGo = NULL;      // 天空动画：重播 / 直接变
HWND sPageFlip[2] = {NULL, NULL};
static HWND sSecRoll = NULL, sSecJumpR = NULL;   // 2026-12-05：秒针 滚动/跳秒       // 页面切换：翻页渐隐 / 直接切换（2026-11-25 C）
HWND sSkyMode[2] = {0};                 // 底板模式：0=天气 1=纯色
HFONT sFont = NULL;
#define ID_NAV_BASE 1100       // 左侧导航按钮：1100..1104
#define ID_BELLUP_BASE 1120    // 每节课的上课铃勾选：1120..1130
#define ID_POPUP_UP   1111     // 2026-11-28：上课弹窗总开关
#define ID_POPUP_DN   1112     // 2026-11-28：下课弹窗总开关
#define ID_POPGRID_BASE 1155   // 2026-11-28：每节课"弹上下课弹窗"：1155..1165
#define ID_SCHEDPOP_BASE 2100  // 每节课"弹课程表"：2100..2110
// 2026-11-30 修撞号：原来用 1185..1195，正好压住 ID_PERIOD_DEL(1185)/ID_PERIOD_ALL(1186)/
// ID_ANIM_SPD(1189)/ID_SHOT_TIME..DEL(1190..1195) —— 点前两节的"课表"会误删时间段，
// 点第八节的"课表"会误触"添加自定义提醒"并弹"时间格式不对"。
#define ID_BELLDN_BASE 1140    // 每节课的下课铃勾选：1140..1150
#define ID_BELLUP_VOL_BASE 1200   // 每节课上课铃音量滑块：1200..1210
#define ID_BELLDN_VOL_BASE 1220   // 每节课下课铃音量滑块：1220..1230
static HWND sStatus = NULL;    // 导航栏底部常驻状态
static std::wstring g_checkMsg;   // 打开设置时自检出来的问题（每行一条，空=全好）
#define ID_SET_EXAM     1240   // 考试模式开关（作息表页最上面）
#define ID_SET_EXAM_PWD 1241   // 自定义页：二级密码输入框
#define ID_SET_EXAM_PWD_SAVE 1242
#define ID_SET_SCHED_POP 1243  // 自定义页：下课后自动弹课表（2026-11-20）
#define ID_SUBTAB_BASE   1250  // 自定义页的五个胶囊子标签：1250..1254（2026-11-20）
#define ID_SELFTEST_BASE 1260  // 更多页的单项测试胶囊：1260..1268（9 项，2026-11-21）
// 2026-11-23 内嵌测试中心（"更多"页下半部分）
#define ID_TC_CAT    1500        // 6 个分类胶囊 1500..1505（1300被课表格子/色块占用，踩过）
#define ID_TC_END    1510        // 2026-11-25：结束测试（一键回正常状态）
#define ID_TC_BASE   1600        // 测试项按钮 1600..1699（1400被课表格子占用）
#define TC_CAT_COUNT 6
#define ID_COURSE_COMBO  1270  // 课表页：课表选择下拉
#define ID_SCHED_COMBO   1271  // 课表页：作息表选择下拉
#define ID_COURSE_NEW    1272
#define ID_COURSE_DEL    1273
#define ID_COURSE_RENAME 1274
#define ID_SCHED_NEW     1275
#define ID_SCHED_DEL     1276
#define ID_SCHED_RENAME  1277
#define ID_SCHED_ITEM    1700  // 2026-11-25（D）：主页作息列表单选 1700..1715（16 套）
#define ID_SCHED_RESTORE 1278
#define ID_COURSE_SAVE   1279
#define ID_COURSE_IMPORT 1278   // 2026-11-29：导入 Excel 课表
#define ID_COURSE_RESET  1280
#define ID_CLEAN_OLD    1281  // 更多页：清理旧版残留
#define ID_CELL_BASE     1300  // 课表格子 EDIT：1300 + row*5 + col（最多 22*5=110 → 1300..1409）
static HWND sCleanInfo = NULL;   // 更多页显示扫描结果
static HWND sCourseCombo = NULL, sSchedCombo = NULL, g_courseHint = NULL;
static HWND sCell[5][MAX_SLOTS] = { {0} };   // [列][行]
static HWND sRowLab[MAX_SLOTS] = {0};        // 课表左侧"节次"标签
// 2026-11-29：Excel 导入后的"待保存"状态 + 保存按钮动画
static bool     g_courseDirty = false;        // 导入了但没点保存 → 保存按钮上挂金色光圈
static LONGLONG g_saveAnimT0 = 0;             // 保存点击动画起点（0=没在播）
static HWND     sSaveBtn = NULL;

// C4（2026-11-21）：7 个测试项，每项就是原全套里的一段步骤区间。
// 点哪个跑哪段；「全套」= 0..15 跟原来一模一样。
struct TsItem { const wchar_t* label; int b, e; };
static const TsItem tsItems[] = {
    { L"全套",     0, 15 },
    { L"迷你岛",   0,  3 },
    { L"大岛",     4,  5 },
    { L"小岛",     6,  7 },
    { L"课表",    16, 16 },   // 16 = ShowScheduleIsland() 单步
    { L"播放器",  14, 15 },
    { L"提醒音",  17, 17 },   // 17 = 只放音，不弹岛
    { L"多岛",    18, 18 },   // 18 = 倒计时主岛 + 实时时间副岛（两边压缩），停住看
    { L"音乐多岛", 23, 24 },  // 23 = 音乐副岛单挂（不自动展开），让用户自己点开看
};
static const int TS_COUNT = (int)(sizeof(tsItems) / sizeof(tsItems[0]));
static int tsBegin = 0, tsEnd = 15;
#define SUB_PAGES 6
static int  gSubPage = 0;                  // 自定义页当前子标签
static int  gCardBottom = 344;             // 卡片下沿（跟着当前组的内容高度走）
static std::vector<HWND> gSubCtl[SUB_PAGES];   // 每组控件（切标签时整组显/隐）
static HWND sSubTab[SUB_PAGES] = { 0 };
#define ID_SET_LOWPERF 1085   // 低配模式勾选
#define ID_SET_CLOSE 1090
#define ID_SET_PREV0 1091
#define ID_SET_PREV1 1092
#define ID_SET_TRY   1170   // 独立试听：从进度条选的位置开始放
#define ID_MSG_START_EDIT 1171   // 自定义：上课文字
#define ID_MSG_END_EDIT   1172   // 自定义：下课文字
#define ID_MSG_SAVE       1173   // 保存文字
#define ID_MSG_RESET      1174   // 恢复默认
#define ID_PERIOD_COMBO   1180   // 时间段下拉
#define ID_PERIOD_START   1181   // 该段开始时间
#define ID_PERIOD_END     1182   // 该段结束时间
#define ID_PERIOD_APPLY   1183   // 应用
#define ID_PERIOD_RESET   1184   // 恢复该段默认
#define ID_PERIOD_DEL     1185   // 删除该段
#define ID_PERIOD_ALL     1186   // 恢复所有段
#define ID_SET_HUD        1199   // 调试 HUD 开关
#define ID_ANIM_SPD        1189   // 动画速度滑块（避开已用的）
#define ID_COL_ON         1176   // 自定义颜色总开关（默认关＝强制金色）
#define ID_COL_TARGET     1177   // 文字颜色：改哪一项
#define ID_COL_RESET      1178   // 恢复默认色
#define ID_COL_RESET_ALL  1179   // 四个颜色一起恢复
#define ID_PAL_BASE       1300   // 16 个色块：1300..1315
#define ID_CD_MIN         1196   // 一次性倒计时：分钟
#define ID_CD_LABEL       1197   // 一次性倒计时：文字前缀
#define ID_CD_START       1198   // 立即开始
#define ID_SHOT_TIME      1190   // 自定义提醒：时间
#define ID_SHOT_TEXT      1191   // 自定义提醒：文字
#define ID_SHOT_KIND      1192   // 自定义提醒：每天/一次性
#define ID_SHOT_ADD       1193   // 添加
#define ID_SHOT_LIST      1194   // 列表
#define ID_SHOT_DEL       1195   // 删除选中
#define ID_SET_BGM_ON 1093
#define ID_SET_PREV2 1094
#define ID_SET_SKY_ANIM_RE 1095   // 天空动画：每次重播
#define ID_SET_SKY_ANIM_GO 1096   // 天空动画：直接变过去
#define ID_PAGE_FLIP       1097   // 页面切换：翻页渐隐（2026-11-25 C）
#define ID_PAGE_DIRECT     1098   // 页面切换：直接切换（老样式）
#define ID_SEC_ROLL   2120   // 秒针：滚动
#define ID_SEC_JUMP   2121   // 秒针：跳秒

// GUI 专用字体（2026-11-21）：自绘控件的字发虚，是因为借了 GetCachedFont 的
// ANTIALIASED_QUALITY（无 ClearType）—— 那套是给岛的灰度蒙版用的，ClearType 会破坏蒙版。
// 设置窗口是普通窗口 DC，可以用 ClearType，字立刻锐利。
static HFONT GetGuiFont(int size, bool bold)
{
    static std::map<int, HFONT> guiFonts[2];
    std::map<int, HFONT>& m = guiFonts[bold ? 1 : 0];
    auto it = m.find(size);
    if (it != m.end()) return it->second;
    HFONT f = CreateFont(size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    m[size] = f;
    return f;
}

static HFONT SetUiFont()
{
    if (sFont) return sFont;
    NONCLIENTMETRICSW ncm;
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0))
        sFont = CreateFontIndirectW(&ncm.lfMessageFont);
    if (!sFont) sFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    return sFont;
}

// ===== GUI 分页（2026-10-27）=====
// 左侧导航 5 项，右侧内容按页显示。控件创建时按 gSetPage 自动登记到对应页，
// 切页就是批量 ShowWindow —— 不动任何业务逻辑，风险最小。
#define SET_PAGES 6
static int                gSetPage = -1;      // -1 = 不属于任何页（导航/状态栏自己）
static int                gCurPage = 0;
static std::vector<HWND>  gPageCtl[SET_PAGES];
static HWND               sNav[SET_PAGES] = { 0 };

// ===== 切页渐变：内容区截图覆盖层渐隐 =====
// 为什么要这么绕：Win32 子控件没有独立透明度（给控件加 WS_EX_LAYERED 会让 STATIC/BUTTON
// 背景变黑块，试过，已回滚）。整窗淡出又像"先消失再出现"，我明确否决。
// 所以改成：切页前把右侧内容区截一张图 → 用一个 layered 覆盖窗口把这张图盖上去 →
// 底下立刻换成新页 → 覆盖层 alpha 从 255 降到 0，旧内容渐隐、新内容逐渐露出来。
// 左侧导航和状态栏完全不动。
static HWND    sOvWnd = NULL;
static HDC     sOvDC = NULL;
static HBITMAP sOvBmp = NULL, sOvOld = NULL;
static int     sOvW = 0, sOvH = 0, sOvX = 0, sOvY = 0, sOvA = 0;
static void*   sOvBits = NULL;      // DIB 像素，截完要把 alpha 刷成 255
static int     sNavW = 190;      // 内容区左边（客户区坐标），布局时同步
// ⚠️ 2026-10-27：截图覆盖层这套先停用 —— overlay 始终不显示（换过窗口类、补过 alpha 都没跑通），
//    不能为了一个渐变把每次切页都拖慢（截图 + 刷 alpha 是实打实的开销）。
//    当前是直接切页。真要做"只有右侧渐变"，正路是把内容区改成自绘控件，见待办 N4。
static bool    sOvOK = false;

static void OvEnsure(int w, int h)
{
    if (!sOvOK || w <= 0 || h <= 0) { sOvOK = false; return; }
    if (sOvWnd && sOvW == w && sOvH == h) return;

    if (sOvWnd)   { DestroyWindow(sOvWnd); sOvWnd = NULL; }
    if (sOvDC)    { DeleteDC(sOvDC);  sOvDC = NULL; }
    if (sOvBmp)   { DeleteObject(sOvBmp); sOvBmp = NULL; }

    // STATIC 是系统控件类，拿来当顶层 popup 不可靠 → 注册一个自己的空窗口类
    static bool regOv = false;
    if (!regOv)
    {
        regOv = true;
        WNDCLASSW wc = { 0 };
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"MobileFadeWnd";
        RegisterClassW(&wc);
    }
    sOvWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                             L"MobileFadeWnd", L"", WS_POPUP, 0, 0, w, h,
                             NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!sOvWnd) { sOvOK = false; return; }

    HDC sc = GetDC(NULL);
    sOvDC = CreateCompatibleDC(sc);
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    sOvBits = NULL;
    sOvBmp = CreateDIBSection(sc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    sOvBits = bits;
    ReleaseDC(NULL, sc);
    if (!sOvBmp) { sOvOK = false; return; }
    sOvOld = (HBITMAP)SelectObject(sOvDC, sOvBmp);
    sOvW = w; sOvH = h;
}

static void OvShow(int alpha)
{
    if (!sOvWnd || !sOvOK) return;
    SIZE sz = { sOvW, sOvH };
    POINT src = { 0, 0 }, dst = { sOvX, sOvY };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)alpha, 0 };   // AlphaFormat=0 → 用整体 alpha
    UpdateLayeredWindow(sOvWnd, NULL, &dst, &sz, sOvDC, &src, 0, &bf, ULW_ALPHA);
    ShowWindow(sOvWnd, SW_SHOWNOACTIVATE);
    SetWindowPos(sOvWnd, stw, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// 设置窗口打开时跑一遍轻量自检：只查"能确定"的，结果挂在左下角。
// 运行时行为（动画、点击）在这里看不到，那些归 check.exe。
static void RunSelfCheck()
{
    g_checkMsg.clear();

    // ① 提醒音
    if (!nn[0]) AudioResolvePath();
    if (!nn[0]) g_checkMsg += L"提醒音文件没找到\n";

    // ③ 注册表
    {
        HKEY hk;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hk) != ERROR_SUCCESS)
            g_checkMsg += L"配置文件读不到\n";
        else RegCloseKey(hk);
    }

    // ④ 音量数组长度（长度不对会让所有节次回到默认音量）
    {
        HKEY hk;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hk) == ERROR_SUCCESS)
        {
            DWORD sz = 0;
            if (RegQueryValueExW(hk, L"BellVols", NULL, NULL, NULL, &sz) == ERROR_SUCCESS && sz != 22)
                g_checkMsg += L"每节课音量数据异常\n";
            RegCloseKey(hk);
        }
    }

    // ⑤ 铃开关高位残留（换过作息表会有）
    {
        HKEY hk;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hk) == ERROR_SUCCESS)
        {
            DWORD mu = 0, sz = sizeof(mu);
            if (RegQueryValueExW(hk, L"BellUpMask", NULL, NULL, (LPBYTE)&mu, &sz) == ERROR_SUCCESS)
            {
                DWORD valid = (pc >= 11) ? 0x7FF : ((1u << pc) - 1);
                if (mu & ~valid)
                {
                    // 不是错误：多半是之前在节数更多的作息表里全勾过，换到少节数的表后
                    // 高位就空着了。写清楚有几个、说明不影响使用，别让人以为是坏了。
                    int extra = 0;
                    for (int i = pc; i < 11; i++) if (mu & (1u << i)) extra++;
                    wchar_t eb[96];
                    swprintf_s(eb, L"多出 %d 个铃声开关（超出当前 %d 个时间段），不影响使用\n", extra, pc);
                    g_checkMsg += eb;
                }
            }
            RegCloseKey(hk);
        }
    }
}

static void ScrollApply(int off, int offX = 0);   // 定义在后面（滚动那套）
static void ScrollCollect();                        // 同上：重算自定义页的内容范围
static void ScrollLeave(int p);                     // 离开自定义页时把滚动归零
static void ApplySubPage(int n);                    // 自定义页的子标签切换（定义在 SetCtl 之后）
static void ApplyCourseRows();                      // 课表格子按当前作息节数显示/隐藏
static void SyncCourseToSched();                    // 换作息时优先选绑定到它的课表

static void PageApply(int p)
{
    // 2026-11-30：离开自定义页先把滚动偏移归零。否则下次 ScrollCollect 会把"歪掉的位置"当成新基准，
    // 越切越偏（用户报的"二级菜单按钮错位"）。
    ScrollLeave(p);
    for (int i = 0; i < SET_PAGES; i++)
        for (HWND h : gPageCtl[i]) if (h) ShowWindow(h, (i == p) ? SW_SHOW : SW_HIDE);
    if (p == 1)
        for (int k = 0; k < 11; k++)
        {
            // 换表后多出来的节次：三列都得藏，不然会剩下孤零零的铃勾选
            if (sPeriod[k]) ShowWindow(sPeriod[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sBellUp[k]) ShowWindow(sBellUp[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sBellDn[k]) ShowWindow(sBellDn[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sBellUpVol[k]) ShowWindow(sBellUpVol[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sBellDnVol[k]) ShowWindow(sBellDnVol[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sBellUpPct[k]) ShowWindow(sBellUpPct[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sBellDnPct[k]) ShowWindow(sBellDnPct[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sPopChk[k])      ShowWindow(sPopChk[k],      (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
            if (sSchedPopChk[k]) ShowWindow(sSchedPopChk[k], (k < pc && g_segOn[k]) ? SW_SHOW : SW_HIDE);
        }
    gCurPage = p;
    if (p == 0) RefreshSchedList();   // 2026-11-30：上面的循环会把 16 个作息槽全亮出来，这里按实际套数收掉
    if (p == 2)
    {
        // 2026-11-20：自定义页改成子标签结构 —— 先把不属于当前标签的组藏掉
        ApplySubPage(gSubPage);
        // 2026-11-14：以前这里只调 ScrollApply(0)，而它只设 POS、不设 RANGE，
        // 于是自定义页的滚动条范围一直是 0 —— 那颗条根本不出现，
        // 底部那行「一次性倒计时 …开始」永远够不着（用户报的"进度条没了"）。
        ScrollCollect();                 // 重新算内容范围并同步给系统滚动条
        ScrollApply(0);                  // 每次进这页都从顶部开始
    }
    else
    {
        // 2026-11-14 用户要求"滚动条要一直常驻"：
        // 以前这里把范围清零，切到别的页整条就消失了。
        // 现在给一个"滑块占满"的范围 —— 条一直在，只是这一页没超出、拖不动。
        RECT cr = { 0 };
        GetClientRect(stw, &cr);
        int vh = cr.bottom > 2 ? cr.bottom : 640;
        int vw = cr.right  > 2 ? cr.right  : 980;
        SCROLLINFO si = { sizeof(si) };
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0; si.nPos = 0;
        si.nMax = vh; si.nPage = (UINT)vh;
        SetScrollInfo(stw, SB_VERT, &si, TRUE);
        si.nMax = vw; si.nPage = (UINT)vw;
        SetScrollInfo(stw, SB_HORZ, &si, TRUE);
    }
    for (int i = 0; i < SET_PAGES; i++)
        if (sNav[i]) {
            SendMessageW(sNav[i], BM_SETSTATE, (i == p) ? TRUE : FALSE, 0);
            InvalidateRect(sNav[i], NULL, TRUE);    // 自绘导航：选中态变了要重画
        }
    // 2026-11-20：整页重画一次。不然上一页的卡片/控件残影会留在背景上
    //（实测切到「更多」还能看到「其他」那一页的按钮轮廓）
    if (stw) InvalidateRect(stw, NULL, TRUE);
}

static void SetSwitchPage(int p)
{
    if (p < 0 || p >= SET_PAGES) return;
    if (p == gCurPage && sOvA == 0)
    {
        for (int i = 0; i < SET_PAGES; i++)
            if (sNav[i]) SendMessageW(sNav[i], BM_SETSTATE, (i == p) ? TRUE : FALSE, 0);
        return;
    }
    // 2026-11-25（C）：主题里选了"直接切换"就不做翻页渐隐，直接换页
    if (!pageFlipAnim)
    {
        gCurPage = p;          // PageApply 里会再写一次，这里先写让导航同步
        PageApply(p);
        return;
    }
    // 2026-11-28（bug4）：上一轮渐隐还没播完就快速又切页 ——
    // 老的覆盖层还贴在屏幕上，再截一张会叠出"上一页按钮的鬼影"（用户报的"按钮重叠"）。
    // 处理：把旧覆盖层先撕掉，直接换页，不再截图渐隐。
    if (sOvA > 0)
    {
        if (sOvWnd) ShowWindow(sOvWnd, SW_HIDE);
        KillTimer(stw, 2);
        sOvA = 0;
        PageApply(p);
        return;
    }

    // 1) 先把"右侧内容区当前长什么样"截下来
    RECT cr; GetClientRect(stw, &cr);
    int cx = sNavW + 16, cy = 0;
    int cw = cr.right - cx - 16, ch = cr.bottom;
    if (cw < 8 || ch < 8) cw = 0;

    bool shot = false;
    if (cw > 0 && sOvOK)
    {
        POINT pt = { cx, cy };
        ClientToScreen(stw, &pt);
        OvEnsure(cw, ch);
        if (sOvOK)
        {
            UpdateWindow(stw);                       // 保证截到的是最终画面
            HDC sdc = GetDC(stw);
            if (sdc)
            {
                BitBlt(sOvDC, 0, 0, cw, ch, sdc, cx, cy, SRCCOPY);
                ReleaseDC(stw, sdc);
                // ⚠️ BitBlt 拷出来的 alpha 字节是 0，UpdateLayeredWindow 会当成全透明什么都不显示。
                //    必须手动刷成 255（整体透明度交给 SourceConstantAlpha 控制）。
                if (sOvBits)
                {
                    BYTE* bp = (BYTE*)sOvBits;
                    size_t n2 = (size_t)cw * ch;
                    for (size_t q = 0; q < n2; q++) bp[q * 4 + 3] = 255;
                }
                shot = true;
            }
            sOvX = pt.x; sOvY = pt.y;
        }
    }

    // 2) 底下立刻换页
    PageApply(p);

    // 3) 覆盖层渐隐，露出新页
    if (shot)
    {
        sOvA = 235;
        OvShow(sOvA);
        SetTimer(stw, 2, 16, NULL);                  // 约 12 帧 ≈ 0.19 秒
    }
}

static void PageFadeTick()
{
    if (!sOvWnd) { KillTimer(stw, 2); return; }
    sOvA -= 22;
    if (sOvA <= 0)
    {
        sOvA = 0;
        ShowWindow(sOvWnd, SW_HIDE);
        KillTimer(stw, 2);
        return;
    }
    OvShow(sOvA);
}

// 2026-11-29：标签点击穿透 —— STATIC 默认不转发鼠标消息，只要和按钮重叠就会吃掉第一次点击
static LRESULT CALLBACK StaticPassSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefSubclassProc(h, m, w, l);
}

static HWND SetCtl(const wchar_t* cls, const wchar_t* txt, DWORD style,
                   int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                             x, y, w, h, stw, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    // ⚠️ 原来是 `cls != L"msctls_trackbar32"`（比指针，恒真），滑条也被硬塞字体。
    // 现在滑条是自绘 MobileSlider，内容比较才对；保留跳过滑条的本意。
    if (c && wcscmp(cls, L"MobileSlider") != 0 && wcscmp(cls, L"msctls_trackbar32") != 0)
        SendMessageW(c, WM_SETFONT, (WPARAM)SetUiFont(), TRUE);
    // 2026-11-29：标签（STATIC）一律"点击穿透"。原来标签会吃掉落在它身上的点击
    //（Win32 静态控件不转发鼠标消息），只要和按钮重叠半个像素，那个按钮就得点两次。
    if (c && !wcscmp(cls, L"STATIC") && id == -1)
        SetWindowSubclass(c, StaticPassSub, 9, 0);
    if (c && gSetPage >= 0 && gSetPage < SET_PAGES) gPageCtl[gSetPage].push_back(c);
    if (c && gSetPage == 2 && gSubPage >= 0 && gSubPage < SUB_PAGES) gSubCtl[gSubPage].push_back(c);
    return c;
}

// ===== 单选按钮自绘（C，2026-11-25）：原生单选那个白圈太扎眼，改成平涂圆环 + 蓝点 =====
// 只接管 WM_PAINT；点击/互斥/BM_GETCHECK 全交给按钮自己的过程，老代码不受影响。
static LRESULT CALLBACK RadioSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (m == WM_PAINT)
    {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        COLORREF pageBg = (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250);
        HBRUSH hb = CreateSolidBrush(pageBg);
        FillRect(dc, &rc, hb);
        DeleteObject(hb);
        bool on = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        int d = 16;
        int cy = (rc.top + rc.bottom) / 2;
        RECT rr = { rc.left + 3, cy - d / 2, rc.left + 3 + d, cy + d / 2 };
        DrawSquircleDC(dc, rr, d / 2.0, 2.0, pageBg, pageBg,
                       on ? RGB(58, 110, 200) : RGB(200, 205, 214), 1.6);
        if (on)
        {
            RECT rd = { rr.left + 4, rr.top + 4, rr.right - 4, rr.bottom - 4 };
            DrawSquircleDC(dc, rd, (d - 8) / 2.0, 2.0, pageBg, RGB(58, 110, 200), RGB(58, 110, 200), 0.0);
        }
        wchar_t txt[128] = { 0 };
        GetWindowTextW(h, txt, 128);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(58, 64, 76));
        HFONT f = GetGuiFont(15, false);
        HGDIOBJ of = SelectObject(dc, f);
        RECT tr = rc; tr.left = rr.right + 9;
        DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS || m == BM_SETCHECK)
    {
        LRESULT r = DefSubclassProc(h, m, w, l);
        InvalidateRect(h, NULL, TRUE);
        return r;
    }
    return DefSubclassProc(h, m, w, l);
}
static HWND SetRadio(const wchar_t* txt, int x, int y, int w, int h, int id, bool group = false)
{
    HWND c = SetCtl(L"BUTTON", txt, BS_AUTORADIOBUTTON | (group ? WS_GROUP : 0), x, y, w, h, id);
    if (c) SetWindowSubclass(c, RadioSub, 1, 0);
    return c;
}

// 自定义页的子标签：只显示当前这一组，别的组整组藏起来。
// 注意：这里**不**调 ScrollCollect（PageApply 会紧跟着调），否则切标签时滚动条会跳。
static void ApplySubPage(int n)
{
    if (n < 0 || n >= SUB_PAGES) n = 0;
    gSubPage = n;
    static const int cardBottom[SUB_PAGES] = { 344, 318, 358, 282, 312, 560 };
    gCardBottom = cardBottom[n];
    for (int g = 0; g < SUB_PAGES; g++)
        for (HWND c : gSubCtl[g])
            if (c) ShowWindow(c, (g == n) ? SW_SHOW : SW_HIDE);
    if (n == 5) ApplyCourseRows();   // 课表子页：上面会把 22 行全亮出来，按当前节数收掉多出来的
    for (int i = 0; i < SUB_PAGES; i++)
        if (sSubTab[i]) InvalidateRect(sSubTab[i], NULL, TRUE);
    if (stw) InvalidateRect(stw, NULL, TRUE);
}

// 下拉只列"还在用"的段；每项用 CB_SETITEMDATA 记住真实段号，避免索引错位
static void RefreshPeriodCombo()
{
    if (!sPerCombo) return;
    int curSel = (int)SendMessageW(sPerCombo, CB_GETCURSEL, 0, 0);
    int curSeg = (curSel >= 0) ? (int)SendMessageW(sPerCombo, CB_GETITEMDATA, curSel, 0) : -1;
    SendMessageW(sPerCombo, CB_RESETCONTENT, 0, 0);
    int newSel = -1;
    for (int i = 0; i < pc; i++)
    {
        if (!g_segOn[i]) continue;
        int idx = (int)SendMessageW(sPerCombo, CB_ADDSTRING, 0, (LPARAM)SlotName(i));
        SendMessageW(sPerCombo, CB_SETITEMDATA, idx, i);
        if (i == curSeg) newSel = idx;
    }
    if (newSel < 0) newSel = 0;
    SendMessageW(sPerCombo, CB_SETCURSEL, newSel, 0);
}
// 下拉当前选中的真实段号（没有返回 -1）
static int ComboSeg()
{
    if (!sPerCombo) return -1;
    int idx = (int)SendMessageW(sPerCombo, CB_GETCURSEL, 0, 0);
    if (idx < 0) return -1;
    return (int)SendMessageW(sPerCombo, CB_GETITEMDATA, idx, 0);
}

// 把「时间段设置」那两个框填成当前选中段的真实时间
static void FillPeriodTimes()
{
    if (!sPerCombo || !sPerStart || !sPerEnd) return;
    int i = ComboSeg();
    if (i < 0 || i >= pc) return;
    int sh = 0, sm = 0, eh = 0, em = 0;
    GetPeriodTime(i, ALARM_TYPE_CLASS_START, &sh, &sm);
    GetPeriodTime(i, ALARM_TYPE_CLASS_END,   &eh, &em);
    wchar_t b[16];
    swprintf_s(b, L"%02d:%02d", sh, sm); SetDlgItemTextW(stw, ID_PERIOD_START, b);
    swprintf_s(b, L"%02d:%02d", eh, em); SetDlgItemTextW(stw, ID_PERIOD_END,   b);
}

// 把 g_shots 刷进列表控件
static void RefreshShotList()
{
    if (!sShotList) return;
    SendMessageW(sShotList, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < g_shots.size(); i++)
    {
        wchar_t line[96];
        swprintf_s(line, L"%02d:%02d   %s   %s",
                   g_shots[i].hour, g_shots[i].minute,
                   g_shots[i].text,
                   g_shots[i].daily ? L"每天" : (g_shots[i].used ? L"一次性（已响过）" : L"一次性"));
        SendMessageW(sShotList, LB_ADDSTRING, 0, (LPARAM)line);
    }
}

// "08:05" → 485；格式不对返回 false
static bool ParseHM(const wchar_t* s, int* outMin)
{
    int h = -1, m = -1;
    if (!s || swscanf_s(s, L"%d:%d", &h, &m) != 2) return false;
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    *outMin = h * 60 + m;
    return true;
}

// ===== 页内滚动（T6，2026-11-04）=====
// Win32 原生控件不随容器滚动，只能在滚动时把每个控件整体 SetWindowPos 挪位。
// 只对「自定义」页生效（那页内容会越来越长）。
struct ScrollCtl { HWND h; int x0, y0, w, hgt; };
static std::vector<ScrollCtl> g_scCtl;
static int g_scOff  = 0;       // 纵向（0=顶部）
static int g_scOffX = 0;       // 横向（0=最左），暂时不用
static int g_scMax  = 0;       // 纵向最大
static int g_scMaxX = 0;       // 横向最大，暂时不用
static int g_scDragY = -1;     // 触摸/鼠标拖动的起点（-1 = 没在拖）

// 记录「自定义」页所有控件的原始位置（建窗时调一次）
static void ScrollCollect()
{
    g_scCtl.clear();
    g_scOff = 0;
    if (!stw) return;
    RECT cr; GetClientRect(stw, &cr);
    int bottom = 0;
    for (HWND h : gPageCtl[2])
    {
        if (!h) continue;
        if (!IsWindowVisible(h)) continue;   // 藏着的子页/多余行不算内容高度，否则滚动条能滚到空白里
        RECT r; GetWindowRect(h, &r);
        POINT p = { r.left, r.top };
        ScreenToClient(stw, &p);
        ScrollCtl c;
        c.h = h; c.x0 = p.x; c.y0 = p.y;
        c.w = r.right - r.left; c.hgt = r.bottom - r.top;
        g_scCtl.push_back(c);
        if (p.y + c.hgt > bottom) bottom = p.y + c.hgt;
    }
    // 可视区：底部留 12px 余量
    int viewH = cr.bottom - 12;
    g_scMax = bottom - viewH;
    if (g_scMax < 0) g_scMax = 0;

    int right = 0;
    for (const auto& c : g_scCtl)
        if (c.x0 + c.w > right) right = c.x0 + c.w;
    g_scMaxX = right - (cr.right - 8);
    if (g_scMaxX < 0) g_scMaxX = 0;

    // 同步系统滚动条：范围 = 内容总尺寸，页 = 可视尺寸
    {
        SCROLLINFO si = { sizeof(si) };
        si.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin   = 0;
        si.nMax   = right;                 // 横向内容总宽
        si.nPage  = cr.right;              // 可视宽
        si.nPos   = g_scOffX;
        SetScrollInfo(stw, SB_HORZ, &si, TRUE);

        si.nMax   = bottom;                // 纵向内容总高
        si.nPage  = cr.bottom;
        si.nPos   = g_scOff;
        SetScrollInfo(stw, SB_VERT, &si, TRUE);
    }
}

// 把「自定义」页整体上移/下移 off 像素
static void ScrollApply(int off, int offX)
{
    if (off < 0) off = 0;
    if (off > g_scMax) off = g_scMax;
    if (offX < 0) offX = 0;
    if (offX > g_scMaxX) offX = g_scMaxX;
    g_scOff = off; g_scOffX = offX;
    if (stw)
    {
        SCROLLINFO si = { sizeof(si) };
        si.fMask = SIF_POS;
        si.nPos  = offX;  SetScrollInfo(stw, SB_HORZ, &si, TRUE);
        si.nPos  = off;   SetScrollInfo(stw, SB_VERT, &si, TRUE);
    }
    // 2026-11-14：滚动时"所有控件先消失再出现"的闪屏，就是这行造成的。
    //   RDW_ALLCHILDREN 会连每个子控件一起擦掉重画，且窗口没 WS_CLIPCHILDREN，
    //   父窗口擦背景时把控件区域也涂了一遍 → 肉眼能看到"唰"一下全空。
    //   现在：一次批量移动（DeferWindowPos，避免逐个重排），然后只让父窗口重画
    //   **没被控件盖住的那几条**（WS_CLIPCHILDREN 自动裁掉控件区域）。
    {
        HDWP dwp = BeginDeferWindowPos((int)g_scCtl.size());
        for (const auto& c : g_scCtl)
        {
            if (dwp) dwp = DeferWindowPos(dwp, c.h, NULL, c.x0 - offX, c.y0 - off, 0, 0,
                                          SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            else SetWindowPos(c.h, NULL, c.x0 - offX, c.y0 - off, 0, 0,
                              SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (dwp) EndDeferWindowPos(dwp);
    }
    RedrawWindow(stw, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
}

static void ScrollLeave(int p)
{
    if (p != 2 && (g_scOff != 0 || g_scOffX != 0)) ScrollApply(0, 0);
}

// 触摸/鼠标拖动滚动（2026-11-04）
// 为什么要子类化：Win32 里子控件的鼠标消息**不会冒泡**给父窗口，所以"在页面上拖"
// 只能靠给控件装子类。只装 STATIC —— 它们占的面积最大、本身不处理鼠标，
// 装上去不会干扰按钮点击/滑条拖动/输入框选字。
static POINT g_scDrag0 = { 0, 0 };
static int   g_scDragOff  = 0;
static int   g_scDragOffX = 0;
static bool  g_scDragging = false;

// 2026-11-13 改成"先按住、超过阈值才算拖动"：
//   ① 鼠标按下不再立刻 return 0（否则按钮点不了）
//   ② 加 WM_POINTERDOWN/UPDATE/UP —— 触控拖动走的是这套，只处理 WM_MOUSEMOVE 手指根本拖不动
static POINT g_scDownPt = {0,0};
static bool  g_scPotential = false;

LRESULT CALLBACK ScrollSub(HWND h, UINT m, WPARAM w, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
    switch (m)
    {
    case WM_LBUTTONDOWN:
    case WM_POINTERDOWN:
    {
        // 自绘滑块自己吃指针事件（它要拖）—— 别进页面拖动逻辑，直接放行
        if (m == WM_POINTERDOWN)
        {
            wchar_t c0[32] = { 0 };
            GetClassNameW(h, c0, 32);
            if (!_wcsicmp(c0, L"MobileSlider")) return DefSubclassProc(h, m, w, lp);
        }
        if (m == WM_LBUTTONDOWN) GetCursorPos(&g_scDrag0);
        else { g_scDrag0.x = GET_X_LPARAM(lp); g_scDrag0.y = GET_Y_LPARAM(lp); ClientToScreen(h, &g_scDrag0); }
        g_scDownPt   = g_scDrag0;
        g_scDragOff  = g_scOff;
        g_scDragOffX = g_scOffX;
        g_scDragging = false;          // 先不拖，等超过阈值
        g_scPotential = true;
        SetCapture(h);
        // 鼠标往下传，按钮能响应点击
        // 2026-11-28 修"触控点击按钮没反应"：指针事件原来在这里被吞掉返回 0，
        // 按钮收不到任何点击（只有鼠标能用）。现在指针按下也往下传，
        // 并且在 POINTERUP 里按 6px 阈值补一次点击（见下）。
        return DefSubclassProc(h, m, w, lp);
    }
    case WM_MOUSEMOVE:
    case WM_POINTERUPDATE:
    {
        if (g_scPotential || g_scDragging)
        {
            POINT p;
            if (m == WM_MOUSEMOVE) GetCursorPos(&p);
            else { p.x = GET_X_LPARAM(lp); p.y = GET_Y_LPARAM(lp); ClientToScreen(h, &p); }
            int dx = p.x - g_scDownPt.x;
            int dy = p.y - g_scDownPt.y;
            if (!g_scDragging && (dx > 6 || dx < -6 || dy > 6 || dy < -6))
                g_scDragging = true;   // 超过 6px 才认成拖动，避免点击被吞
            if (g_scDragging)
            {
                ScrollApply(g_scDragOff - dy, g_scDragOffX - dx);
                return 0;
            }
        }
        break;
    }
    case WM_LBUTTONUP:
    case WM_POINTERUP:
    {
        // 2026-11-28：触控点击补合成 —— 指针抬起且没拖过（<6px）→ 当成点了一下这个控件。
        // 按钮类发 BM_CLICK（BS_OWNERDRAW/勾选/单选都能接住），下拉框展开/收起，输入框给焦点。
        // 2026-11-29 修"所有按钮都要点两次"：原来先 ReleaseCapture 再转发，标准按钮的判定是
        // "抬起时 capture 必须还在自己身上"才算点击 —— 捕获被我们先撤掉，按钮当成拖出去了，
        // BN_CLICKED 根本不触发。鼠标路径改成先转发 UP、再释放捕获。
        bool wasDrag = g_scDragging;
        bool tracked = g_scPotential || wasDrag;
        g_scPotential = false;
        g_scDragging  = false;
        if (!tracked) return DefSubclassProc(h, m, w, lp);   // 没跟过的控件（滑块等）原样放行
        if (m == WM_LBUTTONUP)
        {
            LRESULT r = DefSubclassProc(h, m, w, lp);
            ReleaseCapture();
            return r;
        }
        ReleaseCapture();
        if (!wasDrag)
        {
            wchar_t cls[32] = { 0 };
            GetClassNameW(h, cls, 32);
            if (!_wcsicmp(cls, L"Button")) SendMessageW(h, BM_CLICK, 0, 0);
            else if (!_wcsicmp(cls, L"ComboBox"))
            {
                BOOL open = (BOOL)SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0);
                SendMessageW(h, CB_SHOWDROPDOWN, !open, 0);
            }
            else if (!_wcsicmp(cls, L"Edit")) SetFocus(h);
        }
        return (m == WM_LBUTTONUP) ? DefSubclassProc(h, m, w, lp) : 0;
    }
    case WM_CAPTURECHANGED:
        g_scPotential = false;
        g_scDragging  = false;
        break;
    }
    return DefSubclassProc(h, m, w, lp);
}

// 给「自定义」页里的 STATIC 全部装上拖动子类（建窗时调一次）
static void InstallScrollDrag()
{
    for (const auto& c : g_scCtl)
    {
        // 所有控件都装：用户手指随便按哪都能拖（靠 6px 阈值区分点击和拖动）
        SetWindowSubclass(c.h, ScrollSub, 1, 0);
    }
}

// 下拉框的项高：默认 16px 手指根本点不中，统一撑到 26
// （触摸键盘不用我们管 —— Windows 自己在 EDIT 获得焦点时会弹）
// ⚠️ 2026-11-20：下拉框"点开一下就消失"的修复。
// 实测日志：真实点击 → WM_SETFOCUS → CBN_DROPDOWN → **CBN_KILLFOCUS → CBN_CLOSEUP**，
// 在最小 Win32 程序里同样的点击是正常的（只有 DROPDOWN，不会 KILLFOCUS）。
// 说明是这个窗口的默认点击处理把展开动作又收起了一遍。这里接管点击：
//   · 按下时自己 CB_SHOWDROPDOWN（已经展开就收起），然后吞掉消息；
//   · 松开也吞掉，不让默认处理再 toggle 一次。
// 列表本身是独立窗口，点选项仍然走它自己的消息，不受影响。
static LRESULT CALLBACK ComboClickFix(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref)
{
    // 2026-11-20：系统会给下拉框自己画一个箭头按钮，WM_DRAWITEM 只覆盖文字区，
    // 盖不住它。所以 WM_PAINT 里让系统先画完，再整块盖一层自己的圆角框 + 文字 + 箭头。
    if (m == WM_PAINT)
    {
        LRESULT r = DefSubclassProc(h, m, w, l);
        HDC dc = GetDC(h);
        RECT rc; GetClientRect(h, &rc);
        if (rc.right > rc.left && rc.bottom > rc.top)
        {
            HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
            FillRect(dc, &rc, wb);
            DeleteObject(wb);
            RECT cr = { rc.left, rc.top, rc.right, rc.bottom };
            DrawSquircleDC(dc, cr, 8, 4.0,
                           (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250),
                           RGB(255, 255, 255), RGB(221, 225, 232), 1.0);

            wchar_t txt[128] = { 0 };
            int sel = (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
            if (sel >= 0) SendMessageW(h, CB_GETLBTEXT, (WPARAM)sel, (LPARAM)txt);
            RECT tr = rc;
            tr.left += 12; tr.right -= 28;
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(58, 65, 80));
            HFONT f = GetGuiFont(15, false);
            HGDIOBJ of = SelectObject(dc, f);
            DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, of);

            int ax = rc.right - 16, ay = (rc.top + rc.bottom) / 2 - 2;
            HPEN ap = CreatePen(PS_SOLID, 2, RGB(120, 128, 142));
            HGDIOBJ oa = SelectObject(dc, ap);
            MoveToEx(dc, ax - 4, ay, NULL);
            LineTo(dc, ax, ay + 4);
            LineTo(dc, ax + 4, ay);
            SelectObject(dc, oa);
            DeleteObject(ap);
        }
        ReleaseDC(h, dc);
        return r;
    }
    if (m == WM_LBUTTONDOWN)
    {
        if (SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0)) SendMessageW(h, CB_SHOWDROPDOWN, FALSE, 0);
        else                                           SendMessageW(h, CB_SHOWDROPDOWN, TRUE, 0);
        return 0;
    }
    if (m == WM_LBUTTONUP) return 0;
    return DefSubclassProc(h, m, w, l);
}

static void MakeComboTouchFriendly(HWND c)
{
    if (!c) return;
    SendMessageW(c, CB_SETITEMHEIGHT, (WPARAM)-1, 26);   // 收起时的框高
    SendMessageW(c, CB_SETITEMHEIGHT, 0, 26);            // 展开后每一项的高度
    SetWindowSubclass(c, ComboClickFix, 1, 0);           // 接管点击，否则展开即被收起
}

// ===== 自绘滑条（2026-11-20，C1 第 6 步）=====
// 系统 trackbar 没法自绘，这里自己写一个：只实现 TBM_SETRANGE / TBM_SETPOS /
// TBM_GETPOS 三条消息 + 拖动通知，外面那套 WM_HSCROLL 处理一行都不用改。
struct SliderData { int mn, mx, pos; bool drag; };

static void SliderNotify(HWND h, int code)
{
    SendMessageW(GetParent(h), WM_HSCROLL,
                 MAKEWPARAM(code, GetDlgCtrlID(h)), (LPARAM)h);
}

static void SliderSetFromX(HWND h, SliderData* d, int x, int code)
{
    RECT rc; GetClientRect(h, &rc);
    int x0 = 8, x1 = rc.right - 8;
    if (x1 <= x0) return;
    int span = d->mx - d->mn;
    int v = d->mn + (int)((double)(x - x0) / (double)(x1 - x0) * span + 0.5);
    if (v < d->mn) v = d->mn;
    if (v > d->mx) v = d->mx;
    if (v != d->pos)
    {
        d->pos = v;
        InvalidateRect(h, NULL, TRUE);
        SliderNotify(h, code);
    }
}

static LRESULT CALLBACK SliderProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    SliderData* d = (SliderData*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m)
    {
    case WM_CREATE:
        d = new SliderData{ 0, 100, 0, false };
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)d);
        return 0;
    case TBM_SETRANGE:
    {
        if (!d) return 0;
        int a = (int)LOWORD(l), b = (int)HIWORD(l);
        if (b < a) { int t = a; a = b; b = t; }
        d->mn = a; d->mx = b;
        if (d->pos < a) d->pos = a;
        if (d->pos > b) d->pos = b;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    case TBM_SETPOS:
        if (!d) return 0;
        d->pos = (int)l;
        if (d->pos < d->mn) d->pos = d->mn;
        if (d->pos > d->mx) d->pos = d->mx;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case TBM_GETPOS:
        return d ? d->pos : 0;
    case WM_ERASEBKGND:
    {
        HBRUSH b = CreateSolidBrush((gCurPage == 2) ? RGB(255, 255, 255) : RGB(247, 248, 250));
        RECT rc; GetClientRect(h, &rc);
        FillRect((HDC)w, &rc, b);
        DeleteObject(b);
        return 1;
    }
    case WM_LBUTTONDOWN:
        if (!d) return 0;
        d->drag = true;
        SetCapture(h);
        SliderSetFromX(h, d, GET_X_LPARAM(l), TB_THUMBTRACK);
        return 0;
    case WM_MOUSEMOVE:
        if (d && d->drag) SliderSetFromX(h, d, GET_X_LPARAM(l), TB_THUMBTRACK);
        return 0;
    case WM_LBUTTONUP:
        if (d && d->drag)
        {
            d->drag = false;
            ReleaseCapture();
            SliderSetFromX(h, d, GET_X_LPARAM(l), TB_ENDTRACK);
        }
        return 0;
    case WM_PAINT:
    {
        if (!d) break;
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        bool en = IsWindowEnabled(h) != 0;
        int cy = (rc.top + rc.bottom) / 2;
        int x0 = 8, x1 = rc.right - 8;
        if (x1 > x0)
        {
            // 轨道（G1：统一超椭圆胶囊，抗锯齿）
            RECT trk = { x0, cy - 3, x1, cy + 3 };
            DrawSquircleDC(dc, trk, 3, 2.0, (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250),
                           en ? RGB(228, 232, 239) : RGB(240, 241, 244),
                           en ? RGB(228, 232, 239) : RGB(240, 241, 244), 0.0);

            // 已选段
            double t = (d->mx > d->mn) ? (double)(d->pos - d->mn) / (double)(d->mx - d->mn) : 0.0;
            int xp = x0 + (int)((x1 - x0) * t);
            if (xp > x0)
            {
                RECT fil = { x0, cy - 3, xp, cy + 3 };
                DrawSquircleDC(dc, fil, 3, 2.0, (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250),
                               en ? RGB(74, 123, 208) : RGB(190, 196, 206),
                               en ? RGB(74, 123, 208) : RGB(190, 196, 206), 0.0);
            }

            // 圆点
            int r = 8;
            HBRUSH kb = CreateSolidBrush(en ? RGB(255, 255, 255) : RGB(246, 247, 249));
            HPEN   kp = CreatePen(PS_SOLID, 1, en ? RGB(150, 165, 190) : RGB(210, 214, 220));
            HGDIOBJ ob2 = SelectObject(dc, kb);
            HGDIOBJ op2 = SelectObject(dc, kp);
            Ellipse(dc, xp - r, cy - r, xp + r, cy + r);
            SelectObject(dc, ob2);
            SelectObject(dc, op2);
            DeleteObject(kb); DeleteObject(kp);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ENABLE:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_NCDESTROY:
        if (d) { SetWindowLongPtrW(h, GWLP_USERDATA, 0); delete d; }
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

static HWND SetSlider(int x, int y, int w, int h, int id)
{
    static bool reg = false;
    if (!reg)
    {
        WNDCLASSW wc = { 0 };
        wc.lpfnWndProc = SliderProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"MobileSlider";
        wc.hCursor = LoadCursor(NULL, IDC_HAND);
        RegisterClassW(&wc);
        reg = true;
    }
    HWND c = CreateWindowExW(0, L"MobileSlider", L"", WS_CHILD | WS_VISIBLE,
                             x, y, w, h, stw, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    if (c)
    {
        if (gSetPage >= 0 && gSetPage < SET_PAGES) gPageCtl[gSetPage].push_back(c);
        if (gSetPage == 2 && gSubPage >= 0 && gSubPage < SUB_PAGES) gSubCtl[gSubPage].push_back(c);
    }
    return c;
}

// ===== 自绘勾选框（2026-11-20，C1 第 2 步）=====
// BS_OWNERDRAW 的按钮不会自己切换状态：点击要手动翻转 BM_SETCHECK 再通知父窗口。
// 这样外面所有 `BM_GETCHECK` / `BM_SETCHECK` 的老代码一行都不用改。
static LRESULT CALLBACK CheckBoxSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref)
{
    if (m == WM_LBUTTONDOWN) { SetCapture(h); return 0; }
    if (m == WM_LBUTTONUP)
    {
        ReleaseCapture();
        POINT p; GetCursorPos(&p);
        RECT r; GetWindowRect(h, &r);
        if (PtInRect(&r, p))
        {
            LRESULT st = SendMessageW(h, BM_GETCHECK, 0, 0);
            SendMessageW(h, BM_SETCHECK, st == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
            SendMessageW(GetParent(h), WM_COMMAND,
                         MAKEWPARAM(GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
        }
        return 0;
    }
    // ⚠️ BS_OWNERDRAW 的按钮**不保存** check 状态（BM_SETCHECK 对它是空操作，
    // BM_GETCHECK 永远返回 0）。外面几十处 BM_GETCHECK/BM_SETCHECK 都得继续能用，
    // 所以在这里用窗口属性自己存一份，把这两条消息接管掉。
    if (m == BM_SETCHECK)
    {
        SetPropW(h, L"mchkst", (HANDLE)(INT_PTR)((w == BST_CHECKED) ? 1 : 0));
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    if (m == BM_GETCHECK) return GetPropW(h, L"mchkst") ? BST_CHECKED : BST_UNCHECKED;
    if (m == WM_SETTEXT)
    {
        LRESULT r = DefSubclassProc(h, m, w, l);
        InvalidateRect(h, NULL, TRUE);
        return r;
    }
    return DefSubclassProc(h, m, w, l);
}

static HWND SetCheck(const wchar_t* txt, int x, int y, int w, int h, int id)
{
    HWND c = SetCtl(L"BUTTON", txt, BS_OWNERDRAW, x, y, w, h, id);
    if (c)
    {
        SetPropW(c, L"mchk", (HANDLE)1);
        SetWindowSubclass(c, CheckBoxSub, 3, 0);
    }
    return c;
}

// ===== 自绘输入框外观（2026-11-20，C1 第 5 步）=====
// 打字内核仍然用系统 EDIT（输入法、光标、选区、密码圆点都靠它，重写一遍纯属自找麻烦），
// 这里只做两件事：去掉系统边框 + 内边距 + 自己画圆角外框（聚焦时变蓝）。
static LRESULT CALLBACK EditFrameSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref)
{
    if (m == WM_PAINT)
    {
        LRESULT r = DefSubclassProc(h, m, w, l);
        HDC dc = GetDC(h);
        RECT rc; GetClientRect(h, &rc);
        bool focus = (GetFocus() == h);
        // 2026-11-28（bug2）：只画圆角环 + 角外底色，中间透明 —— 实心填充会把 EDIT 的文字盖死，
        // 之前"课表不显示文字、点一下闪一下"就是它（闪的是选区）。
        COLORREF ebg = (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250);
        DrawSquircleRingDC(dc, rc, 8, 4.0, ebg,
                           focus ? RGB(90, 140, 220) : RGB(221, 225, 232), 1.0);
        ReleaseDC(h, dc);
        return r;
    }
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS)
    {
        LRESULT r = DefSubclassProc(h, m, w, l);
        InvalidateRect(h, NULL, TRUE);
        return r;
    }
    return DefSubclassProc(h, m, w, l);
}

static HWND SetEdit(const wchar_t* txt, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = SetCtl(L"EDIT", txt, (style & ~WS_BORDER), x, y, w, h, id);
    if (c)
    {
        SendMessageW(c, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(10, 10));
        SetWindowSubclass(c, EditFrameSub, 5, 0);
    }
    return c;
}

// ===== 自绘按钮（2026-11-20，C1 第 3 步）=====
// BS_OWNERDRAW 按钮点击照样会发 BN_CLICKED，所以外面所有命令处理不用改；
// 只是按下态要自己画（ODS_SELECTED）。
static HWND SetBtn(const wchar_t* txt, int x, int y, int w, int h, int id)
{
    HWND c = SetCtl(L"BUTTON", txt, BS_OWNERDRAW, x, y, w, h, id);
    if (c) SetPropW(c, L"mbtn", (HANDLE)1);
    return c;
}

// 列表（LISTBOX）的触摸拖动滚动（2026-11-04）
// 原来的问题：列表只能拖右边那根十几像素的滚动条，手指根本抓不住。
// 做法：按住拖动 → 按项高换算成行数 → LB_SETTOPINDEX；
//       没拖动（位移 < 6px）→ 当成普通点击，选中手指下面那一项。
LRESULT CALLBACK ListScrollSub(HWND h, UINT m, WPARAM w, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
    static POINT base = { 0, 0 };
    static int   top0 = 0;
    static bool  dragging = false, moved = false;

    switch (m)
    {
    case WM_LBUTTONDOWN:
        GetCursorPos(&base);
        top0 = (int)SendMessageW(h, LB_GETTOPINDEX, 0, 0);
        dragging = true;
        moved = false;
        SetCapture(h);
        return 0;                       // 先吞掉，拖动判定完再决定要不要当点击

    case WM_MOUSEMOVE:
        if (dragging)
        {
            POINT p; GetCursorPos(&p);
            int dy = p.y - base.y;
            if (!moved && (dy > 6 || dy < -6)) moved = true;
            if (moved)
            {
                int ih = (int)SendMessageW(h, LB_GETITEMHEIGHT, 0, 0);
                if (ih <= 0) ih = 18;
                // 手往上滑（dy<0）→ 内容往下走 → topindex 变大
                int cnt = -dy / ih;
                SendMessageW(h, LB_SETTOPINDEX, top0 + cnt, 0);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (dragging)
        {
            dragging = false;
            ReleaseCapture();
            if (!moved)
            {
                // 没拖动：手指按在哪一项就选哪一项
                POINT p; GetCursorPos(&p);
                ScreenToClient(h, &p);
                LRESULT r = SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(p.x, p.y));
                if (HIWORD(r) == 0)
                    SendMessageW(h, LB_SETCURSEL, LOWORD(r), 0);
            }
        }
        return 0;

    case WM_CAPTURECHANGED:
        dragging = false;
        break;
    }
    return DefSubclassProc(h, m, w, lp);
}

// 把控件状态从程序里同步过来（打开时、以及每次改动之后都调一次）
void SetSyncControls()
{
    if (!stw) return;
    for (int i = 0; i < 3; i++)
        if (sTbl[i]) SendMessageW(sTbl[i], BM_SETCHECK, (tbl == i) ? BST_CHECKED : BST_UNCHECKED, 0);
    for (int i = 0; i < 11; i++)
    {
        if (!sPeriod[i]) continue;
        // 文字/勾选状态照常刷（跟当前在哪一页无关），**只有显隐**受页影响：
        // 不加页判断的话，SetSyncControls 在 PageApply 之后跑会把整列点回可见；
        // 但把文字也一起套进去，切页时就再也不会设置节次名了（2026-11-04 两次都踩到）
        if (i < pc)
        {
            SetWindowTextW(sPeriod[i], SlotName(i));
            SendMessageW(sPeriod[i], BM_SETCHECK, PeriodEnabled(i) ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        ShowWindow(sPeriod[i], (gCurPage == 1 && i < pc && g_segOn[i]) ? SW_SHOW : SW_HIDE);
        // 两个铃：跟着总开关走 —— 关掉时只是灰掉，不影响"到点弹岛"那一列
        if (sBellUp[i])
        {
            ShowWindow(sBellUp[i], (gCurPage == 1 && i < pc && g_segOn[i]) ? SW_SHOW : SW_HIDE);
            SendMessageW(sBellUp[i], BM_SETCHECK, bellUp[i] ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(sBellUp[i], fuck ? TRUE : FALSE);
        }
        if (sBellDn[i])
        {
            ShowWindow(sBellDn[i], (gCurPage == 1 && i < pc && g_segOn[i]) ? SW_SHOW : SW_HIDE);
            SendMessageW(sBellDn[i], BM_SETCHECK, bellDn[i] ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(sBellDn[i], fuck ? TRUE : FALSE);
        }
        if (sBellUpVol[i])
        {
            ShowWindow(sBellUpVol[i], (gCurPage == 1 && i < pc && g_segOn[i]) ? SW_SHOW : SW_HIDE);
            SendMessageW(sBellUpVol[i], TBM_SETPOS, TRUE, bellUpVol[i]);
            EnableWindow(sBellUpVol[i], fuck ? TRUE : FALSE);
        }
        if (sBellUpPct[i])
        {
            ShowWindow(sBellUpPct[i], (gCurPage == 1 && i < pc && g_segOn[i]) ? SW_SHOW : SW_HIDE);
            wchar_t pb2[16]; swprintf_s(pb2, L"%d%%", bellUpVol[i]);
            SetWindowTextW(sBellUpPct[i], pb2);
            EnableWindow(sBellUpPct[i], fuck ? TRUE : FALSE);
        }
        if (sBellDnVol[i])
        {
            ShowWindow(sBellDnVol[i], (gCurPage == 1 && i < pc && g_segOn[i]) ? SW_SHOW : SW_HIDE);
            SendMessageW(sBellDnVol[i], TBM_SETPOS, TRUE, bellDnVol[i]);
            EnableWindow(sBellDnVol[i], fuck ? TRUE : FALSE);
        }
        if (sBellDnPct[i])
        {
            ShowWindow(sBellDnPct[i], (gCurPage == 1 && i < pc && g_segOn[i]) ? SW_SHOW : SW_HIDE);
            wchar_t pb3[16]; swprintf_s(pb3, L"%d%%", bellDnVol[i]);
            SetWindowTextW(sBellDnPct[i], pb3);
            EnableWindow(sBellDnPct[i], fuck ? TRUE : FALSE);
        }
    }
    if (sAudioOn)  SendMessageW(sAudioOn,  BM_SETCHECK, fuck ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sHoliday)  SendMessageW(sHoliday,  BM_SETCHECK, holidayEnabled  ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sMini)     SendMessageW(sMini,     BM_SETCHECK, ns   ? BST_CHECKED : BST_UNCHECKED, 0);
    wchar_t b[16];
    if (sVol[0])    SendMessageW(sVol[0], TBM_SETPOS, TRUE, bellUpVolume);
    if (sVol[1])    SendMessageW(sVol[1], TBM_SETPOS, TRUE, bellDnVolume);
    if (sVol[2])    SendMessageW(sVol[2], TBM_SETPOS, TRUE, bgmV);
    if (sVolPct[0]) { swprintf_s(b, L"%d%%", bellUpVolume);   SetWindowTextW(sVolPct[0], b); }
    if (sVolPct[1]) { swprintf_s(b, L"%d%%", bellDnVolume); SetWindowTextW(sVolPct[1], b); }
    if (sVolPct[2]) { swprintf_s(b, L"%d%%", bgmV); SetWindowTextW(sVolPct[2], b); }
    if (sBgmOn)     SendMessageW(sBgmOn, BM_SETCHECK, bgmOn ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sLowPerf) SendMessageW(sLowPerf, BM_SETCHECK,
                               (WPARAM)(gFrameMs > 20 ? BST_CHECKED : BST_UNCHECKED), 0);
    if (sSkyBr)     SendMessageW(sSkyBr, TBM_SETPOS, TRUE, skyBr);
    if (sHud)       SendMessageW(sHud, BM_SETCHECK, g_hud ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sAnimSpd)   SendMessageW(sAnimSpd, TBM_SETPOS, TRUE, (LPARAM)(int)(g_animSpeed * 100.0f + 0.5f));
    if (sAnimSpdPct)
    {
        wchar_t b[16];
        swprintf_s(b, L"%.1fx", g_animSpeed);
        SetWindowTextW(sAnimSpdPct, b);
    }
    if (sSkyBrPct)  { swprintf_s(b, L"%d%%", skyBr); SetWindowTextW(sSkyBrPct, b); }
    if (sNotchA)    SendMessageW(sNotchA, TBM_SETPOS, TRUE, notchA);
    if (sNotchAPct) { swprintf_s(b, L"%d%%", notchA); SetWindowTextW(sNotchAPct, b); }
    // 自定义页：把当前文字填进去（每次同步都刷，切页/保存后都能看到最新值）
    if (sColOn) SendMessageW(sColOn, BM_SETCHECK, Col().on ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sMsgStartEdit) SetWindowTextW(sMsgStartEdit, g_msgStart);
    if (sMsgEndEdit)   SetWindowTextW(sMsgEndEdit,   g_msgEnd);
    if (sSkyRe)     SendMessageW(sSkyRe, BM_SETCHECK,  skyReplay ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sSkyGo)     SendMessageW(sSkyGo, BM_SETCHECK, !skyReplay ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sPageFlip[0]) SendMessageW(sPageFlip[0], BM_SETCHECK,  pageFlipAnim ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sSecRoll)  SendMessageW(sSecRoll,  BM_SETCHECK, !secJump ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sSecJumpR) SendMessageW(sSecJumpR, BM_SETCHECK,  secJump ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sPageFlip[1]) SendMessageW(sPageFlip[1], BM_SETCHECK, !pageFlipAnim ? BST_CHECKED : BST_UNCHECKED, 0);
    RefreshSchedList();          // 2026-11-25（D）：主页作息列表跟着同步
    // 2026-11-28：弹窗开关同步
    if (sPopUpAll) SendMessageW(sPopUpAll, BM_SETCHECK, popUpAll ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sPopDnAll) SendMessageW(sPopDnAll, BM_SETCHECK, popDnAll ? BST_CHECKED : BST_UNCHECKED, 0);
    for (int i3 = 0; i3 < 11; i3++)
    {
        if (sPopChk[i3])
        {
            ShowWindow(sPopChk[i3], (gCurPage == 1 && i3 < pc && g_segOn[i3]) ? SW_SHOW : SW_HIDE);
            SendMessageW(sPopChk[i3], BM_SETCHECK, popOn[i3] ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(sPopChk[i3], popUpAll || popDnAll ? TRUE : FALSE);
        }
        if (sSchedPopChk[i3])
        {
            ShowWindow(sSchedPopChk[i3], (gCurPage == 1 && i3 < pc && g_segOn[i3]) ? SW_SHOW : SW_HIDE);
            SendMessageW(sSchedPopChk[i3], BM_SETCHECK, schedPopOn[i3] ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(sSchedPopChk[i3], popDnAll ? TRUE : FALSE);
        }
    }
    if (sExam)      SendMessageW(sExam, BM_SETCHECK, g_examOn ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sSchedPop)  SendMessageW(sSchedPop, BM_SETCHECK, g_schedPop ? BST_CHECKED : BST_UNCHECKED, 0);
#ifdef P0_LOG
    {
        FILE* f = fopen("D:/aab/p0.log", "a");
        if (f) { fprintf(f, "[sync] g_examOn=%d sExam=%p after=%d\n", g_examOn ? 1 : 0, (void*)sExam,
                         sExam ? (int)SendMessageW(sExam, BM_GETCHECK, 0, 0) : -1); fclose(f); }
    }
#endif
    if (sSkyMode[0]) SendMessageW(sSkyMode[0], BM_SETCHECK,  skyEn ? BST_CHECKED : BST_UNCHECKED, 0);
    if (sSkyMode[1]) SendMessageW(sSkyMode[1], BM_SETCHECK, !skyEn ? BST_CHECKED : BST_UNCHECKED, 0);
    // 天空关了，亮度 / 动画那几个控件就没意义了 → 灰掉（看着也明白它们是天空的一部分）
    BOOL se = skyEn ? TRUE : FALSE;
    if (sSkyBr)    EnableWindow(sSkyBr, se);
    if (sSkyBrPct) EnableWindow(sSkyBrPct, se);
    if (sSkyRe)    EnableWindow(sSkyRe, se);
    if (sSkyGo)    EnableWindow(sSkyGo, se);
}

LRESULT CALLBACK SetProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_COMMAND:
    {
        int id = LOWORD(wParam);
        // 左侧导航：只切页，不动任何业务状态
        if (id >= ID_NAV_BASE && id < ID_NAV_BASE + SET_PAGES)
        {
            SetSwitchPage(id - ID_NAV_BASE);
            return 0;
        }
        if (id >= ID_SUBTAB_BASE && id < ID_SUBTAB_BASE + SUB_PAGES)
        {
            ApplySubPage(id - ID_SUBTAB_BASE);
            return 0;
        }
        if (id == ID_SET_CLOSE) { DestroyWindow(hWnd); return 0; }
        if (id == ID_PERIOD_COMBO && HIWORD(wParam) == CBN_SELCHANGE)        {
            FillPeriodTimes();
            return 0;
        }
        if (id == ID_PERIOD_APPLY)
        {
            int i = ComboSeg();
            if (i >= 0 && i < pc)
            {
                wchar_t b1[16] = { 0 }, b2[16] = { 0 };
                GetDlgItemTextW(hWnd, ID_PERIOD_START, b1, 16);
                GetDlgItemTextW(hWnd, ID_PERIOD_END,   b2, 16);
                int sm = 0, em = 0;
                if (!ParseHM(b1, &sm) || !ParseHM(b2, &em))
                {
                    MessageBoxW(hWnd, L"时间格式不对。要写成 HH:MM，比如 08:00、14:35。", L"时间段设置", MB_OK | MB_ICONWARNING);
                }
                else if (em <= sm)
                {
                    MessageBoxW(hWnd, L"结束时间必须晚于开始时间。", L"时间段设置", MB_OK | MB_ICONWARNING);
                }
                else
                {
                    g_ovS[i] = sm;
                    g_ovE[i] = em;
                    SaveTimeOverrides();
                    LoadAlarmTimes();          // 立刻重载，铃声/弹岛马上用新时间
                    FillPeriodTimes();
                }
            }
            return 0;
        }
        if (id == ID_PERIOD_RESET)
        {
            int i = ComboSeg();
            if (i >= 0 && i < pc)
            {
                g_ovS[i] = -1;
                g_ovE[i] = -1;
                SaveTimeOverrides();
                LoadAlarmTimes();
                FillPeriodTimes();
            }
            return 0;
        }
        if (id == ID_SHOT_ADD)
        {
            wchar_t bt[16] = { 0 }, bx[32] = { 0 };
            GetDlgItemTextW(hWnd, ID_SHOT_TIME, bt, 16);
            GetDlgItemTextW(hWnd, ID_SHOT_TEXT, bx, 32);
            int m = 0;
            if (!ParseHM(bt, &m))
            {
                MessageBoxW(hWnd, L"时间格式不对。要写成 HH:MM，比如 19:30。", L"自定义提醒", MB_OK | MB_ICONWARNING);
            }
            else
            {
                OneShot hMain;
                hMain.hour = m / 60; hMain.minute = m % 60;
                wcscpy_s(hMain.text, bx[0] ? bx : L"时间到！");
                int k = sShotKind ? (int)SendMessageW(sShotKind, CB_GETCURSEL, 0, 0) : 0;
                hMain.daily = (k != 1);
                hMain.used = false;
                g_shots.push_back(hMain);
                SaveShots();
                RefreshShotList();
                if (sShotText) SetWindowTextW(sShotText, L"");
            }
            return 0;
        }
        if (id == ID_SHOT_DEL)
        {
            int sel = sShotList ? (int)SendMessageW(sShotList, LB_GETCURSEL, 0, 0) : -1;
            if (sel >= 0 && sel < (int)g_shots.size())
            {
                g_shots.erase(g_shots.begin() + sel);
                SaveShots();
                RefreshShotList();
            }
            return 0;
        }
        if (id == ID_CD_START)
        {
            wchar_t b[16] = { 0 }, lb[24] = { 0 };
            GetDlgItemTextW(hWnd, ID_CD_MIN, b, 16);
            GetDlgItemTextW(hWnd, ID_CD_LABEL, lb, 24);
            int m = _wtoi(b);
            if (m <= 0 || m > 600)
            {
                MessageBoxW(hWnd, L"分钟数要在 1~600 之间。", L"一次性倒计时", MB_OK | MB_ICONWARNING);
            }
            else
            {
                if (lb[0]) wcscpy_s(g_cdLabel, lb);
                g_cdManual = true;
                rr = NowMs() + (LONGLONG)m * 60000;
                ShowMiniIsland();       // 手动模式跳过课间检查
            }
            return 0;
        }
        if (id >= ID_PAL_BASE && id < ID_PAL_BASE + 16)
        {
            int t = sColTarget ? (int)SendMessageW(sColTarget, CB_GETCURSEL, 0, 0) : 0;
            if (t >= 0 && t < 4)
            {
                Col().c[t] = kPal[id - ID_PAL_BASE];
                Col().set[t] = true;
                SaveColCfg();
                InvalidateRect(hWnd, NULL, TRUE);
                if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT)
                    UpdateIslandDisplay(hMain, 1.0f, 255);
            }
            return 0;
        }
        if (id == ID_SET_HUD)
        {
            g_hud = (SendMessageW(sHud, BM_GETCHECK, 0, 0) == BST_CHECKED);
            SaveSkyCfg();
            if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD)
                UpdateIslandDisplay(hMain, 1.0f, 255);     // 立刻重画，HUD 马上出现/消失
            return 0;
        }
        if (id == ID_SET_SCHED_POP && HIWORD(wParam) == BN_CLICKED)
        {
            g_schedPop = (SendMessageW(sSchedPop, BM_GETCHECK, 0, 0) == BST_CHECKED);
            if (!g_schedPop) g_schedPopupAt = 0;      // 刚排上 3 秒的那条也撤掉，别关了还弹
            SaveSchedCfg();
            return 0;
        }
        if (id == ID_COL_ON)
        {
            Col().on = !Col().on;
            SaveColCfg();
            SetSyncControls();
            if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT)
                UpdateIslandDisplay(hMain, 1.0f, 255);
            return 0;
        }
        if (id == ID_COL_RESET_ALL)
        {
            for (int i = 0; i < 4; i++) { Col().c[i] = 0; Col().set[i] = false; }
            SaveColCfg();
            InvalidateRect(hWnd, NULL, TRUE);
            if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT)
                UpdateIslandDisplay(hMain, 1.0f, 255);
            return 0;
        }
        if (id == ID_COL_RESET)
        {
            int t = sColTarget ? (int)SendMessageW(sColTarget, CB_GETCURSEL, 0, 0) : 0;
            if (t >= 0 && t < 4)
            {
                Col().c[t] = 0;
                Col().set[t] = false;
                SaveColCfg();
                InvalidateRect(hWnd, NULL, TRUE);
                if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_OUT)
                    UpdateIslandDisplay(hMain, 1.0f, 255);
            }
            return 0;
        }
        if (id == ID_PERIOD_DEL)
        {
            int i = ComboSeg();
            if (i >= 0 && i < pc)
            {
                if (SegCount() <= 1)
                {
                    MessageBoxW(hWnd, L"至少得留一个时间段。全删了就没有作息了。", L"删除时间段", MB_OK | MB_ICONWARNING);
                }
                else
                {
                    g_segOn[i] = false;
                    SaveSegOn();
                    LoadAlarmTimes();
                    RefreshPeriodCombo();
                    FillPeriodTimes();
                    SetSyncControls();
                }
            }
            return 0;
        }
        if (id == ID_PERIOD_ALL)
        {
            for (int i = 0; i < 11; i++) g_segOn[i] = true;
            SaveSegOn();
            LoadAlarmTimes();
            RefreshPeriodCombo();
            FillPeriodTimes();
            SetSyncControls();
            return 0;
        }
        if (id == ID_SET_EXAM && HIWORD(wParam) == BN_CLICKED)
        {
            bool on = (SendMessageW(sExam, BM_GETCHECK, 0, 0) == BST_CHECKED);
            if (on && MessageBoxW(hWnd,
                    L"开启考试模式后：\n\n· 只显示迷你岛时间，其他所有岛都不会弹出\n· 关闭实时天气，底板固定纯色\n· 退出需要从托盘再次进入设置并输入密码\n\n确定开启？",
                    L"考试模式", MB_YESNO | MB_ICONWARNING) != IDYES)
            {
                SendMessageW(sExam, BM_SETCHECK, BST_UNCHECKED, 0);   // 用户反悔，复选框弹回去
                return 0;
            }
            ApplyExamMode(on);
            // P1：开考之后 GUI 立刻收掉（学生不能再在窗口里点来点去）
            if (on && stw) DestroyWindow(stw);   // WM_DESTROY 会把 stw 置空
            return 0;
        }
        if (id == ID_SET_EXAM_PWD_SAVE && HIWORD(wParam) == BN_CLICKED)
        {
            wchar_t buf[32] = { 0 };
            GetDlgItemTextW(hWnd, ID_SET_EXAM_PWD, buf, 32);
            if (wcslen(buf) < 4)
            {
                MessageBoxW(hWnd, L"密码至少 4 位。", L"考试模式", MB_OK | MB_ICONWARNING);
                return 0;
            }
            wcscpy_s(g_examPwd, buf);
            SaveExamCfg();
            SetDlgItemTextW(hWnd, ID_SET_EXAM_PWD, L"");
            MessageBoxW(hWnd, L"密码已保存。", L"考试模式", MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        if (id == ID_MSG_SAVE)
        {
            wchar_t b1[32] = { 0 }, b2[32] = { 0 };
            GetDlgItemTextW(hWnd, ID_MSG_START_EDIT, b1, 32);
            GetDlgItemTextW(hWnd, ID_MSG_END_EDIT,   b2, 32);
            // 空着就用默认，别让大岛变成一片空白
            if (b1[0]) wcscpy_s(g_msgStart, b1); else wcscpy_s(g_msgStart, L"上课了");
            if (b2[0]) wcscpy_s(g_msgEnd,   b2); else wcscpy_s(g_msgEnd,   L"下课了");
            SaveMsgCfg();
            SetSyncControls();
            return 0;
        }
        if (id == ID_MSG_RESET)
        {
            wcscpy_s(g_msgStart, L"上课了");
            wcscpy_s(g_msgEnd,   L"下课了");
            SaveMsgCfg();
            SetSyncControls();
            return 0;
        }
        if (id == ID_SET_TRY)
        {
            int pct = sTryPos ? (int)SendMessageW(sTryPos, TBM_GETPOS, 0, 0) : 0;
            AudioPreviewAsync(pct);
            return 0;
        }
        if (id == ID_SET_PREV2) { BgmPlay(); if (bgmPlay) ShowPlayerIsland(); return 0; }   // 试听顺便预览播放器样式
        if (id == ID_SET_BGM_ON)
        {
            bgmOn = !bgmOn;
            if (!bgmOn) BgmStop();
            SaveAudioCfg(); SetSyncControls();
            return 0;
        }
        if (id >= ID_PERIOD_BASE && id < ID_PERIOD_BASE + 11)
        {
            SendMessageW(hMain, WM_COMMAND, (WPARAM)id, 0);     // 复用主窗口那套（勾选 + 存盘）
            SetSyncControls();
            return 0;
        }
        if (id >= ID_BELLUP_BASE && id < ID_BELLUP_BASE + 11)
        {
            int b = id - ID_BELLUP_BASE;
            bellUp[b] = !bellUp[b];
            SaveAudioCfg(); SetSyncControls();
            return 0;
        }
        if (id >= ID_BELLDN_BASE && id < ID_BELLDN_BASE + 11)
        {
            int b = id - ID_BELLDN_BASE;
            bellDn[b] = !bellDn[b];
            SaveAudioCfg(); SetSyncControls();
            return 0;
        }
        // C4（2026-11-21）：单项测试胶囊，设里点就直接开跑。放转发块之前，别被那串 case 吞掉。
        if (id >= ID_SELFTEST_BASE && id < ID_SELFTEST_BASE + TS_COUNT)
        {
            SelfTestStart(id - ID_SELFTEST_BASE);
            return 0;
        }
        // 2026-11-25：结束测试 —— 直接回到正常状态（岛收回、副岛收起、播放器退出、手动倒计时清掉，
        // 有常驻迷你岛就把它恢复回来；HUD 打开时也能重新看到）
        if (id == ID_TC_END)
        {
            TcEndTest();
            return 0;
        }
        // 2026-11-23 内嵌测试中心：分类切换 + 测试项
        if (id >= ID_TC_CAT && id < ID_TC_CAT + TC_CAT_COUNT)
        {
            TcApplyCat(id - ID_TC_CAT);
            return 0;
        }
        if (id >= ID_TC_BASE && id < ID_TC_BASE + 100)
        {
            TcRun(id - ID_TC_BASE);
            // 2026-11-23 用户：每点一个测试项就把 GUI 收进任务栏很烦 —— 去掉最小化。
            return 0;
        }
        if (id == ID_COURSE_COMBO && HIWORD(wParam) == CBN_SELCHANGE)
        {
            int n = (int)SendMessageW(sCourseCombo, CB_GETCURSEL, 0, 0);
            if (n >= 0 && n < g_courseCount) { g_curCourse = n; RefreshCourseUI(); }
            return 0;
        }
        if (id == ID_SCHED_COMBO && HIWORD(wParam) == CBN_SELCHANGE)
        {
            int n = (int)SendMessageW(sSchedCombo, CB_GETCURSEL, 0, 0);
            if (n >= 0 && n < g_schedCount) { g_curSched = n; SyncCourseToSched(); RefreshCourseUI(); }
            return 0;
        }
        if (id == ID_COURSE_IMPORT)
        {
            // 2026-11-29：选 xlsx → 按内容识别 → 填格子不保存（二次确认在"保存课表"）
            wchar_t path[MAX_PATH] = { 0 };
            OPENFILENAMEW ofn = { 0 };
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = stw;
            ofn.lpstrFilter = L"Excel 课表 (*.xlsx)\0*.xlsx\0所有文件\0*.*\0";
            ofn.lpstrFile = path;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) ImportCourseFromXlsx(path);
            return 0;
        }
        if (id == 1999)   // 自动化冒烟入口：固定路径导入（不弹文件框）
        {
            ImportCourseFromXlsx(L"D:/aab/test_import.xlsx");
            return 0;
        }
        if (id == ID_COURSE_SAVE)
        {
            if (g_curCourse >= 0 && g_curCourse < g_courseCount)
            {
                CourseDef& c = g_course[g_curCourse];
                int rows = (g_curSched >= 0 && g_curSched < g_schedCount) ? g_sched[g_curSched].count : 11;
                if (rows < 1) rows = 1; if (rows > MAX_SLOTS) rows = MAX_SLOTS;
                c.count = rows;
                for (int r = 0; r < rows; r++)
                    for (int d = 0; d < 5; d++)
                        if (sCell[d][r]) GetWindowTextW(sCell[d][r], c.cell[d][r], MAX_NAME_CHARS);
                SaveCourses();
                // 2026-11-29（用户）：保存后 → 金色光圈消失 + 两段动画（按一下 + 闪一下）
                g_courseDirty = false;
                g_saveAnimT0 = NowMs();
                if (stw) SetTimer(stw, 31, 30, NULL);
                if (sSaveBtn) InvalidateRect(sSaveBtn, NULL, TRUE);
                ShowMessageIsland(L"课表已保存");
            }
            return 0;
        }
        if (id == ID_COURSE_RESET)
        {
            if (g_curCourse >= 0 && g_curCourse < g_courseCount)
            {
                ScheduleDef s; CourseDef c; MakeBuiltIn(s, c);
                c.id = g_course[g_curCourse].id;      // 保留当前 ID / 名字 / 宿主
                wcscpy_s(c.name, g_course[g_curCourse].name);
                c.host = g_course[g_curCourse].host;
                g_course[g_curCourse] = c;
                SaveCourses(); RefreshCourseUI();
                ShowMessageIsland(L"课表已恢复默认");
            }
            return 0;
        }
        if (id == ID_COURSE_NEW)
        {
            if (g_courseCount < MAX_COURSES)
            {
                CourseDef& c = g_course[g_courseCount];
                memset(&c, 0, sizeof(c));
                c.id = g_courseCount; c.used = 1; c.host = g_curSched; c.count = 11;
                swprintf_s(c.name, L"课表%d", g_courseCount + 1);
                int rows = (g_curSched >= 0 && g_curSched < g_schedCount) ? g_sched[g_curSched].count : 11;
                if (rows < 1) rows = 1; if (rows > MAX_SLOTS) rows = MAX_SLOTS;
                c.count = rows;
                g_curCourse = g_courseCount++;
                SaveCourses(); RefreshCourseUI();
            }
            return 0;
        }
        if (id == ID_COURSE_DEL)
        {
            if (g_courseCount > 1 && g_curCourse >= 0 && g_curCourse < g_courseCount)
            {
                for (int i = g_curCourse; i < g_courseCount - 1; i++) g_course[i] = g_course[i + 1];
                memset(&g_course[g_courseCount - 1], 0, sizeof(CourseDef));
                g_courseCount--;
                if (g_curCourse >= g_courseCount) g_curCourse = g_courseCount - 1;
                SaveCourses(); RefreshCourseUI();
            }
            return 0;
        }
        if (id == ID_COURSE_RENAME)
        {
            if (g_curCourse >= 0 && g_curCourse < g_courseCount)
            {
                wchar_t nb[MAX_NAME_CHARS] = {0};
                if (AskRename(stw, 0, g_course[g_curCourse].name, nb))
                {
                    wcscpy_s(g_course[g_curCourse].name, nb);
                    SaveCourses(); RefreshCourseUI();
                }
            }
            return 0;
        }
        if (id == ID_SCHED_RENAME)
        {
            if (g_curSched >= 0 && g_curSched < g_schedCount)
            {
                // 内置表(ID=0)名字只读
                if (g_sched[g_curSched].id == 0)
                {
                    MessageBoxW(stw, L"内置作息表的名字和时间点不能修改（可删除后恢复）。", L"课表", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                wchar_t nb[MAX_NAME_CHARS] = {0};
                if (AskRename(stw, 1, g_sched[g_curSched].name, nb))
                {
                    wcscpy_s(g_sched[g_curSched].name, nb);
                    SyncCourseToSched(); SaveSchedules(); RefreshCourseUI();
                }
            }
            return 0;
        }
        if (id == ID_SCHED_NEW)
        {
            if (g_schedCount < MAX_SCHEDULES)
            {
                ScheduleDef& s = g_sched[g_schedCount];
                memset(&s, 0, sizeof(s));
                // 2026-11-29 修 id 撞号：用 max(id)+1（删中间一套后 g_schedCount 会重复）
                int nid = 0;
                for (int q = 0; q < g_schedCount; q++) if (g_sched[q].id + 1 > nid) nid = g_sched[q].id + 1;
                s.id = nid; s.used = 1;
                swprintf_s(s.name, L"作息表%d", g_schedCount + 1);
                // 复制当前作息表作为起点
                if (g_curSched >= 0 && g_curSched < g_schedCount)
                {
                    ScheduleDef src = g_sched[g_curSched];
                    s.count = src.count;
                    // 2026-11-29：名字原样复制。原来按序号重新生成（MakeSlotName(i)），
                    // 早读删掉后序号错位，会把"午自习"改名成"第五时间段"。
                    for (int i = 0; i < src.count; i++)
                    {
                        s.slot[i].start = src.slot[i].start;
                        s.slot[i].end = src.slot[i].end;
                        wcscpy_s(s.slot[i].name, src.slot[i].name);
                    }
                }
                else s.count = 11;
                g_curSched = g_schedCount++;
                SyncCourseToSched(); SaveSchedules(); RefreshCourseUI();
                ShowMessageIsland(L"已新建作息表");
            }
            return 0;
        }
        if (id == ID_SCHED_DEL)
        {
            // 至少留一套；删掉后所有 host=被删ID 的课表变无宿主(host=-1)，数据保留
            if (g_schedCount > 1 && g_curSched >= 0 && g_curSched < g_schedCount)
            {
                int deadId = g_sched[g_curSched].id;
                for (int i = g_curSched; i < g_schedCount - 1; i++) g_sched[i] = g_sched[i + 1];
                memset(&g_sched[g_schedCount - 1], 0, sizeof(ScheduleDef));
                g_schedCount--;
                if (g_curSched >= g_schedCount) g_curSched = g_schedCount - 1;
                for (int i = 0; i < g_courseCount; i++)
                    if (g_course[i].host == deadId) g_course[i].host = -1;
                SaveSchedules(); SaveCourses(); RefreshCourseUI();
                ShowMessageIsland(L"作息表已删除（相关课表转为未绑定）");
            }
            return 0;
        }
        if (id == ID_SCHED_RESTORE)
        {
            // 恢复内置 ID=0（若已存在则不重复加）
            bool exists = false;
            for (int i = 0; i < g_schedCount; i++) if (g_sched[i].id == 0) { exists = true; break; }
            if (!exists && g_schedCount < MAX_SCHEDULES)
            {
                ScheduleDef s; CourseDef dummy; MakeBuiltIn(s, dummy);
                g_sched[g_schedCount++] = s;
                g_curSched = g_schedCount - 1;
                SyncCourseToSched(); SaveSchedules(); RefreshCourseUI();
                ShowMessageIsland(L"内置作息已恢复");
            }
            return 0;
        }
        if (id >= ID_CELL_BASE && id < ID_CELL_BASE + 5 * MAX_SLOTS)
        {
            return 0;   // 格子编辑由 EN_CHANGE / 保存按钮统一处理
        }
        if (id == ID_CLEAN_OLD)
        {
            bool done = ShowCleanDialog(stw);
            if (sCleanInfo)
            {
                wchar_t t[128];
                swprintf_s(t, done ? L"已清理 %d 项（文件已送回收站）" : L"已取消清理", g_cleanDeleted);
                SetWindowTextW(sCleanInfo, t);
            }
            return 0;
        }
        // ⚠️ 这两个必须**单独一段、放在前面**：下面那一大串 case 是"共用同一个转发块"的，
        // 把新的 case 插到它们中间，会让前面的 ID（开机自启动/立即测试…）一起掉进新分支里
        // 直接 return，等于把那些按钮全废掉（踩过）。
        if (id == ID_SET_SKY_ANIM_RE || id == ID_SET_SKY_ANIM_GO)
        {
            skyReplay = (id == ID_SET_SKY_ANIM_RE);            SaveSkyCfg(); SetSyncControls();
            return 0;
        }
        // 2026-11-28：弹窗开关 —— 上课/下课总开关 + 每节课两个勾
        if (id == ID_POPUP_UP || id == ID_POPUP_DN)
        {
            if (id == ID_POPUP_UP) popUpAll = !popUpAll; else popDnAll = !popDnAll;
            SavePeriodEnabled(); SetSyncControls();
            return 0;
        }
        if (id >= ID_POPGRID_BASE && id < ID_POPGRID_BASE + 11)
        {
            int i2 = id - ID_POPGRID_BASE;
            popOn[i2] = !popOn[i2];
            SavePeriodEnabled(); SetSyncControls();
            return 0;
        }
        if (id >= ID_SCHEDPOP_BASE && id < ID_SCHEDPOP_BASE + 11)
        {
            int i2 = id - ID_SCHEDPOP_BASE;
            schedPopOn[i2] = !schedPopOn[i2];
            SavePeriodEnabled(); SetSyncControls();
            return 0;
        }
        // 2026-11-25（D）：主页作息列表 —— 点一个切一套（运行时作息表，优先于老的三套内置）
        if (id >= ID_SCHED_ITEM && id < ID_SCHED_ITEM + MAX_SCHEDULES)
        {
            int n = id - ID_SCHED_ITEM;
            if (n >= 0 && n < g_schedCount && n != g_curSched)
            {
                g_curSched = n;
                SaveSchedules();
                LoadAlarmTimes();        // 换表 → 重新生成铃声
                LoadPeriodEnabled();     // 勾选位重新对应
                RefreshPeriodCombo();
                FillPeriodTimes();
                SyncCourseToSched();
                RefreshCourseUI();      // 课表页的节次名/行数/课表跟着换
                if (hMain && (islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_HOLD))
                    UpdateIslandDisplay(hMain, 1.0f, 255);
            }
            RefreshSchedList();
            return 0;
        }
        // 2026-11-25（C）：页面切换方式 —— 独立处理，别落进下面的转发块
        if (id == ID_SEC_ROLL || id == ID_SEC_JUMP)
        {
            secJump = (id == ID_SEC_JUMP);
            HKEY k;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
            {
                DWORD v = secJump ? 1 : 0;
                RegSetValueExW(k, L"SecJump", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
                RegCloseKey(k);
            }
            SetSyncControls();
            return 0;
        }
        if (id == ID_PAGE_FLIP || id == ID_PAGE_DIRECT)
        {
            pageFlipAnim = (id == ID_PAGE_FLIP);
            SaveSkyCfg(); SetSyncControls();
            return 0;
        }
        switch (id)
        {
        case ID_TBL_OLD: case ID_TBL_WINTER: case ID_TBL_W4:
        case ID_TRAY_AUDIO_ON: case ID_TRAY_HOLIDAY:
        case ID_SKY_MODE_SKY: case ID_SKY_MODE_SOLID:   // 底板模式：真正的处理在主窗口那边
        case ID_MINI_SHOW: case ID_MINI_HIDE:
        case ID_TRAY_AUTOSTART: case ID_TRAY_TEST:
        case ID_TRAY_NEXT: case ID_TRAY_STATUS:
            {
                int send = id;
                if (id == ID_MINI_SHOW) send = ns ? ID_MINI_HIDE : ID_MINI_SHOW;   // 勾选框来回切
                SendMessageW(hMain, WM_COMMAND, (WPARAM)send, 0);
                SetSyncControls();
                return 0;
            }
        }
        break;
    }
    case WM_DRAWITEM:
    {
        LPDRAWITEMSTRUCT ds = (LPDRAWITEMSTRUCT)lParam;
        int id = (int)ds->CtlID;

        // 2026-11-20：自绘下拉框 —— 收起的框和展开后的每一项都由我们画
        if (ds->CtlType == ODT_COMBOBOX)
        {
            HDC dc = ds->hDC;
            RECT rr = ds->rcItem;
            bool edit = (ds->itemState & ODS_COMBOBOXEDIT) != 0;   // 收起状态那个框
            bool sel  = (ds->itemState & ODS_SELECTED) != 0;

            wchar_t txt[128] = { 0 };
            if (ds->itemID != (UINT)-1)
                SendMessageW(ds->hwndItem, CB_GETLBTEXT, (WPARAM)ds->itemID, (LPARAM)txt);

            if (edit)
            {
                // 收起框统一交给 ComboClickFix 的 WM_PAINT 整块重画（要盖掉系统箭头），这里只刷白
                HBRUSH pb = CreateSolidBrush(RGB(255, 255, 255));
                FillRect(dc, &rr, pb);
                DeleteObject(pb);
                return TRUE;
            }
            else
            {
                HBRUSH b = CreateSolidBrush(sel ? RGB(58, 110, 200) : RGB(255, 255, 255));
                FillRect(dc, &rr, b);
                DeleteObject(b);
                if (!txt[0]) return TRUE;
                RECT tr = rr;
                tr.left += 10;
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, sel ? RGB(255, 255, 255) : RGB(58, 65, 80));
                HFONT f = GetGuiFont(15, false);
                HGDIOBJ of = SelectObject(dc, f);
                DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                SelectObject(dc, of);
            }
            return TRUE;
        }

        // 2026-11-13 左侧导航自绘：选中=深蓝底 + 白字 + 左侧金条；未选=浅灰底 + 深灰字
        if (id >= ID_NAV_BASE && id < ID_NAV_BASE + SET_PAGES)
        {
            int  idx   = id - ID_NAV_BASE;
            bool sel   = (idx == gCurPage);
            bool down  = (ds->itemState & ODS_SELECTED) != 0;
            bool focus = (ds->itemState & ODS_FOCUS) != 0;

            COLORREF pageBg = (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250);
            COLORREF bg = sel ? RGB(58, 110, 200)
                              : (down ? RGB(230, 233, 240) : RGB(243, 244, 247));
            // G1（2026-11-24）：导航列连续曲率圆角；用户反馈"描边像贴图"→ 去掉描边环，纯平涂
            // 2026-11-24 二次修："外圈黑框"——胶囊是内缩画的，外面那圈边距没人盖，
            // 系统按钮的底边/边框露出来了。先把整个按钮矩形刷成页面底色再画胶囊。
            HBRUSH hb = CreateSolidBrush(pageBg);
            FillRect(ds->hDC, &ds->rcItem, hb);
            DeleteObject(hb);
            RECT nr = ds->rcItem;
            nr.left += 4; nr.right -= 6; nr.top += 3; nr.bottom -= 3;
            DrawSquircleDC(ds->hDC, nr, 11, 4.0, pageBg, bg, bg, 0.0);

            if (sel)
            {
                RECT bar = { nr.left + 5, nr.top + 8, nr.left + 8, nr.bottom - 8 };
                DrawSquircleDC(ds->hDC, bar, 1.5, 2.0, bg, RGB(255, 205, 90), RGB(255, 205, 90), 0.0);
            }

            wchar_t txt[32] = { 0 };
            GetWindowTextW(ds->hwndItem, txt, 32);
            SetBkMode(ds->hDC, TRANSPARENT);
            SetTextColor(ds->hDC, sel ? RGB(255, 255, 255) : RGB(58, 62, 70));
            HFONT f = GetGuiFont(15, sel);
            HGDIOBJ of = SelectObject(ds->hDC, f);
            RECT tr = ds->rcItem;
            tr.left += 18;
            DrawTextW(ds->hDC, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(ds->hDC, of);
            // 原来的 DrawFocusRect 会画一圈黑色虚线框（用户："又一个黑色框"）——去掉，选中态已经够明显
            return TRUE;
        }

        // 2026-11-23：测试中心分类胶囊（选中=蓝底白字，跟自定义页同款）
        if (GetPropW(ds->hwndItem, L"tcsub"))
        {
            int i = id - ID_TC_CAT;
            bool sel = (i == g_tcCat);
            bool down = (ds->itemState & ODS_SELECTED) != 0;
            HDC dc = ds->hDC; RECT rr = ds->rcItem;
            int rad = (rr.bottom - rr.top) / 2;
            COLORREF pageBg = (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250);
            COLORREF cb = sel ? RGB(58,110,200) : (down ? RGB(230,233,240) : RGB(243,244,247));
            // G1：胶囊统一超椭圆画笔（n=2 圆端 + 抗锯齿），平涂无描边
            DrawSquircleDC(dc, rr, rad, 2.0, pageBg, cb, cb, 0.0);
            wchar_t txt[32] = {0}; GetWindowTextW(ds->hwndItem, txt, 32);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, sel ? RGB(255,255,255) : RGB(70,76,88));
            HFONT f = GetGuiFont(15, sel); HGDIOBJ of = SelectObject(dc, f);
            DrawTextW(dc, txt, -1, &rr, DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            SelectObject(dc, of);
            return TRUE;
        }

        // 2026-11-20：自定义页的胶囊子标签（选中=蓝底白字，未选=白底灰字）
        if (id >= ID_SUBTAB_BASE && id < ID_SUBTAB_BASE + SUB_PAGES)
        {
            int i = id - ID_SUBTAB_BASE;
            bool sel = (i == gSubPage);
            bool down = (ds->itemState & ODS_SELECTED) != 0;
            HDC dc = ds->hDC;
            RECT rr = ds->rcItem;
            int rad = (rr.bottom - rr.top) / 2;

            COLORREF pageBg = (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250);
            COLORREF cb = sel ? RGB(58, 110, 200) : (down ? RGB(230, 233, 240) : RGB(243, 244, 247));
            // G1：胶囊统一超椭圆画笔，平涂无描边
            DrawSquircleDC(dc, rr, rad, 2.0, pageBg, cb, cb, 0.0);

            wchar_t txt[32] = { 0 };
            GetWindowTextW(ds->hwndItem, txt, 32);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, sel ? RGB(255, 255, 255) : RGB(70, 76, 88));
            HFONT f = GetGuiFont(15, sel);
            HGDIOBJ of = SelectObject(dc, f);
            DrawTextW(dc, txt, -1, &rr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, of);
            return TRUE;
        }

        // 自绘勾选框：圆角小方块 + 白色对勾（2026-11-20）
        if (GetPropW(ds->hwndItem, L"mchk"))
        {
            HDC dc = ds->hDC;
            RECT rr = ds->rcItem;
            bool off = (ds->itemState & ODS_DISABLED) != 0;

            // 先把整块底色刷掉：按钮会先按 COLOR_BTNFACE 擦一遍背景，
            // 不刷的话文字周围会留一条灰带（2026-11-20 实测）
            HBRUSH bg = CreateSolidBrush((gCurPage == 2) ? RGB(255, 255, 255) : RGB(247, 248, 250));
            FillRect(dc, &rr, bg);
            DeleteObject(bg);

            int hgt = rr.bottom - rr.top;
            int box = hgt - 8; if (box > 20) box = 20; if (box < 12) box = 12;
            int bx = rr.left + 2, by = rr.top + (hgt - box) / 2;
            bool on = SendMessageW(ds->hwndItem, BM_GETCHECK, 0, 0) == BST_CHECKED;
            bool down = (ds->itemState & ODS_SELECTED) != 0;

            COLORREF cfb = off ? (on ? RGB(150, 168, 200) : RGB(243, 244, 247))
                              : (on ? RGB(58, 110, 200) : (down ? RGB(238, 241, 246) : RGB(255, 255, 255)));
            COLORREF cbd = off ? (on ? RGB(150, 168, 200) : RGB(226, 229, 234))
                              : (on ? RGB(58, 110, 200) : RGB(206, 211, 220));
            RECT cbr = { bx, by, bx + box, by + box };
            DrawSquircleDC(dc, cbr, 5.5, 4.0,
                           (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250), cfb, cbd, 1.0);

            if (on)
            {
                HPEN wp = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
                HGDIOBJ op2 = SelectObject(dc, wp);
                int x0 = bx + box * 22 / 100, y0 = by + box * 52 / 100;
                int x1 = bx + box * 42 / 100, y1 = by + box * 72 / 100;
                int x2 = bx + box * 78 / 100, y2 = by + box * 28 / 100;
                MoveToEx(dc, x0, y0, NULL);
                LineTo(dc, x1, y1);
                LineTo(dc, x2, y2);
                SelectObject(dc, op2);
                DeleteObject(wp);
            }

            wchar_t txt[128] = { 0 };
            GetWindowTextW(ds->hwndItem, txt, 128);
            if (txt[0])
            {
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, off ? RGB(165, 170, 180) : RGB(58, 64, 76));
                RECT tr = rr;
                tr.left = bx + box + 10;
                HFONT f = GetGuiFont(15, false);
                HGDIOBJ of = SelectObject(dc, f);
                DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                SelectObject(dc, of);
            }
            return TRUE;
        }

        // 自绘普通按钮：白底细边、按下变浅蓝、禁用变灰（2026-11-20）
        if (GetPropW(ds->hwndItem, L"mbtn"))
        {
            HDC dc = ds->hDC;
            RECT rr = ds->rcItem;
            bool down = (ds->itemState & ODS_SELECTED) != 0;
            bool off  = (ds->itemState & ODS_DISABLED) != 0;

            HBRUSH pb = CreateSolidBrush((gCurPage == 2) ? RGB(255, 255, 255) : RGB(247, 248, 250));
            FillRect(dc, &rr, pb);
            DeleteObject(pb);

            COLORREF bg = off ? RGB(246, 247, 250) : (down ? RGB(230, 235, 246) : RGB(243, 244, 247));
            // G1：按钮平涂无描边（用户反馈描边像贴图）——按下只加深填充
            DrawSquircleDC(dc, rr, 10, 4.0,
                           (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250), bg, bg, 0.0);

            // 2026-11-29（用户）：保存课表按钮的状态反馈
            //   ① 导入后待保存 → 金圈常亮；② 点了保存 → 按下(150ms) → 金环闪两下(410ms) → 熄灭
            if (id == ID_COURSE_SAVE)
            {
                if (g_saveAnimT0)
                {
                    LONGLONG k = NowMs() - g_saveAnimT0;
                    if (k < 150)
                    {
                        RECT rp = rr; InflateRect(&rp, -1, -1);
                        DrawSquircleDC(dc, rp, 9, 4.0,
                                       (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250),
                                       RGB(226, 220, 203), RGB(226, 220, 203), 0.0);
                    }
                    else if (k < 560)
                    {
                        int ph = (int)((k - 150) / 70);
                        if (ph % 2 == 0)
                        {
                            RECT rp = rr; InflateRect(&rp, -2, -2);
                            DrawSquircleRingDC(dc, rp, 8.5, 4.0, bg, RGB(255, 205, 90), 2.2);
                        }
                    }
                    else g_saveAnimT0 = 0;
                }
                else if (g_courseDirty)
                {
                    RECT rp = rr; InflateRect(&rp, -2, -2);
                    DrawSquircleRingDC(dc, rp, 8.5, 4.0, bg, RGB(255, 198, 80), 2.0);
                }
            }

            wchar_t t[64] = { 0 };
            GetWindowTextW(ds->hwndItem, t, 64);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, off ? RGB(168, 174, 184) : RGB(58, 65, 80));
            HFONT f = GetGuiFont(15, false);
            HGDIOBJ of = SelectObject(dc, f);
            DrawTextW(dc, t, -1, &rr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, of);
            return TRUE;
        }

        if (id >= ID_PAL_BASE && id < ID_PAL_BASE + 16)
        {
            int i = id - ID_PAL_BASE;
            HBRUSH b = CreateSolidBrush(kPal[i]);
            FillRect(ds->hDC, &ds->rcItem, b);
            DeleteObject(b);
            int t = sColTarget ? (int)SendMessageW(sColTarget, CB_GETCURSEL, 0, 0) : 0;
            if (t >= 0 && t < 4 && Col().c[t] == kPal[i])
            {
                HPEN pen = CreatePen(PS_SOLID, 2, RGB(20, 20, 20));
                HPEN op = (HPEN)SelectObject(ds->hDC, pen);
                HBRUSH ob = (HBRUSH)SelectObject(ds->hDC, GetStockObject(NULL_BRUSH));
                Rectangle(ds->hDC, ds->rcItem.left + 1, ds->rcItem.top + 1,
                          ds->rcItem.right - 1, ds->rcItem.bottom - 1);
                SelectObject(ds->hDC, op);
                SelectObject(ds->hDC, ob);
                DeleteObject(pen);
            }
            return TRUE;
        }
        break;
    }

    case WM_MOUSEWHEEL:
    {
        if (gCurPage == 2 && g_scMax > 0)
        {
            int d = GET_WHEEL_DELTA_WPARAM(wParam);
            ScrollApply(g_scOff - d * 70 / WHEEL_DELTA);
        }
        return 0;
    }

    case WM_HSCROLL:
    case WM_VSCROLL:
    {
        // lParam == 0 表示这是"窗口自己的滚动条"，不是滑块/音量条
        if (lParam == 0)
        {
            bool horz = (msg == WM_HSCROLL);
            int  pos  = horz ? g_scOffX : g_scOff;
            int  page = 100;
            switch (LOWORD(wParam))
            {
            case SB_LINELEFT:  pos -= 24; break;
            case SB_LINERIGHT: pos += 24; break;
            case SB_PAGELEFT:  pos -= page; break;
            case SB_PAGERIGHT: pos += page; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION: pos = (int)(short)HIWORD(wParam); break;
            }
            if (horz) ScrollApply(g_scOff, pos);
            else      ScrollApply(pos, g_scOffX);
            return 0;
        }
        HWND c = (HWND)lParam;
        if (c == sTryPos)
        {
            int v = (int)SendMessageW(c, TBM_GETPOS, 0, 0);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            if (sTryPct) { wchar_t pb[16]; swprintf_s(pb, L"%d%%", v); SetWindowTextW(sTryPct, pb); }
            return 0;
        }
        for (int bi = 0; bi < 11; bi++)
        {
            if (c == sBellUpVol[bi])
            {
                bellUpVol[bi] = (int)SendMessageW(c, TBM_GETPOS, 0, 0);
                if (bellUpVol[bi] < 0) bellUpVol[bi] = 0;
                if (bellUpVol[bi] > 100) bellUpVol[bi] = 100;
                if (sBellUpPct[bi]) { wchar_t pb[16]; swprintf_s(pb, L"%d%%", bellUpVol[bi]); SetWindowTextW(sBellUpPct[bi], pb); }
                SaveAudioCfg();
                return 0;
            }
            if (c == sBellDnVol[bi])
            {
                bellDnVol[bi] = (int)SendMessageW(c, TBM_GETPOS, 0, 0);
                if (bellDnVol[bi] < 0) bellDnVol[bi] = 0;
                if (bellDnVol[bi] > 100) bellDnVol[bi] = 100;
                if (sBellDnPct[bi]) { wchar_t pb[16]; swprintf_s(pb, L"%d%%", bellDnVol[bi]); SetWindowTextW(sBellDnPct[bi], pb); }
                SaveAudioCfg();
                return 0;
            }
        }
        if (c == sNotchA)                      // 迷你岛"静止后透明度"：立刻变给你看
        {
            int v = (int)SendMessageW(c, TBM_GETPOS, 0, 0);
            if (v < 5) v = 5;
            if (v > 100) v = 100;
            notchA = v;
            SaveSkyCfg();
            SetSyncControls();
            nv = 255 * notchA / 100;           // 不等那 10 秒，直接跳到目标值
            na = NowMs() - NOTCH_DIM_MS - 1;
            if (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD) UpdateIslandDisplay(hMain, 1.0f, 255);
            else if (islandMode == MODE_IDLE && ns) { ShowNotch(); nv = 255 * notchA / 100; }
        }
        else if (c == sSkyBr)                  // 天空亮度：**自动弹大岛**给你看着调
        {
            int v = (int)SendMessageW(c, TBM_GETPOS, 0, 0);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            skyBr = v;
            SaveSkyCfg();
            SetSyncControls();
            wchar_t pv[64];
            swprintf_s(pv, L"天空亮度 %d%%", skyBr);
            if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD) { wcscpy_s(gg, pv); UpdateIslandDisplay(hMain, 1.0f, 255); }  // 已经在显示 → 只换字
            else if (islandMode == MODE_IDLE || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD) ShowMessageIsland(pv);                   // 没显示 → 弹出来给你看
        }
        else if (c == sAnimSpd)
        {
            int v = (int)SendMessageW(c, TBM_GETPOS, 0, 0);
            if (v < 50) v = 50;
            if (v > 200) v = 200;
            g_animSpeed = v / 100.0f;
            SaveSkyCfg();
            if (sAnimSpdPct)
            {
                wchar_t b[16];
                swprintf_s(b, L"%.1fx", g_animSpeed);
                SetWindowTextW(sAnimSpdPct, b);
            }
        }
        else if (c == sVol[0] || c == sVol[1] || c == sVol[2])
        {
            int v = (int)SendMessageW(c, TBM_GETPOS, 0, 0);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            if (c == sVol[0]) bellUpVolume = v; else if (c == sVol[1]) bellDnVolume = v; else bgmV = v;
            SaveAudioCfg();
            SetSyncControls();
        }
        return 0;
    }
    case WM_TIMER:
        if (wParam == 2) { PageFadeTick(); return 0; }
        if (wParam == 31)
        {
            // 2026-11-29：保存按钮的两段动画（按下 → 金环闪两下）
            if (!g_saveAnimT0 || NowMs() - g_saveAnimT0 > 620)
            {
                g_saveAnimT0 = 0;
                KillTimer(stw, 31);
            }
            if (sSaveBtn) InvalidateRect(sSaveBtn, NULL, TRUE);
            return 0;
        }
        if (wParam == 79)
        {
            // 时间滚动期间的高频重绘：到点就停，别一直烧 CPU
            if (NowMs() >= g_rollUntil) { KillTimer(hMain, 79); return 0; }
            UpdateIslandDisplay(hMain, 1.0f, 255);
            return 0;
        }
        if (wParam == 1 && sStatus)
        {
            // 状态直接挂在导航栏底部（我：不用再点一下"状态信息"）
            SYSTEMTIME st2; GetLocalTime(&st2);
            int cur = st2.wHour * 60 + st2.wMinute;
            int nxt = -1;
            for (int k = 0; k < pc; k++)
            {
                int hh2 = 0, mm2 = 0;
                if (GetPeriodTime(k, ALARM_TYPE_CLASS_START, &hh2, &mm2))
                {
                    int v = hh2 * 60 + mm2;
                    if (v > cur && (nxt < 0 || v < nxt)) nxt = v;
                }
                if (GetPeriodTime(k, ALARM_TYPE_CLASS_END, &hh2, &mm2))
                {
                    int v = hh2 * 60 + mm2;
                    if (v > cur && (nxt < 0 || v < nxt)) nxt = v;
                }
            }
            wchar_t b2[512];
            if (nxt >= 0)
                swprintf_s(b2, L"运行中\n现在 %02d:%02d  下次 %02d:%02d\n", st2.wHour, st2.wMinute, nxt / 60, nxt % 60);
            else
                swprintf_s(b2, L"运行中\n现在 %02d:%02d\n今天没有更多提醒了\n", st2.wHour, st2.wMinute);
            std::wstring txt = b2;
            if (!g_checkMsg.empty()) txt += g_checkMsg;       // 有问题就堆在下面
            SetWindowTextW(sStatus, txt.c_str());
        }
        return 0;

    case WM_ERASEBKGND:
    {
        // 2026-11-13 换个底色：系统 COLOR_BTNFACE 那层灰像 Win95
        HDC dc = (HDC)wParam;
        RECT r; GetClientRect(hWnd, &r);
        HBRUSH bk = CreateSolidBrush(RGB(247, 248, 250));
        FillRect(dc, &r, bk);
        DeleteObject(bk);

        // 2026-11-20：自定义页的卡片底板（胶囊子标签下面那一整块）
        if (gCurPage == 2)
        {
            RECT card = { 192, 100, 964, gCardBottom };
            // G1：自定义页卡片统一超椭圆圆角
            DrawSquircleDC(dc, card, 14, 4.0,
                           (gCurPage == 2) ? RGB(255,255,255) : RGB(247,248,250),
                           RGB(255, 255, 255), RGB(228, 231, 236), 1.0);
        }
        return 1;
    }
    case WM_CTLCOLOREDIT:
    {
        // 输入框背景统一纯白（自绘外框在 EditFrameSub 里画，这里只管底色和字色）
        SetBkColor((HDC)wParam, RGB(255, 255, 255));
        SetTextColor((HDC)wParam, RGB(45, 50, 60));
        static HBRUSH sEditBg = CreateSolidBrush(RGB(255, 255, 255));
        return (LRESULT)sEditBg;
    }
    case WM_CTLCOLORSTATIC:
    {
        // 2026-11-13 跟新背景同色：之前返回 COLOR_BTNFACE，每个 Static 都带一块 Win95 灰
        // 2026-11-20：自定义页里落在卡片上的文字用白底，卡片外的标题仍用页面底色
        SetBkMode((HDC)wParam, TRANSPARENT);
        static HBRUSH sBg  = CreateSolidBrush(RGB(247, 248, 250));
        static HBRUSH sBgW = CreateSolidBrush(RGB(255, 255, 255));
        if (gCurPage == 2)
        {
            RECT rc; GetWindowRect((HWND)lParam, &rc);
            POINT p = { rc.left, rc.top };
            ScreenToClient(hWnd, &p);
            if (p.y >= 96) return (LRESULT)sBgW;
        }
        return (LRESULT)sBg;
    }
    case WM_CLOSE:
        DestroyWindow(hWnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hWnd, 1);
        stw = NULL;
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ===== 考试模式：状态 / 落地 / 密码闸门（2026-11-16）=====
static void LoadExamCfg()
{    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        DWORD v = 0, sz = sizeof(v);
        if (RegQueryValueExW(k, L"ExamMode", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) g_examOn = (v != 0);
        wchar_t buf[32] = {0};
        DWORD bs = (DWORD)sizeof(buf);
        if (RegQueryValueExW(k, L"ExamPwd", NULL, NULL, (LPBYTE)buf, &bs) == ERROR_SUCCESS)
            if (buf[0]) wcscpy_s(g_examPwd, buf);
        RegCloseKey(k);
    }
}
static void SaveExamCfg()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
    {
        DWORD v = g_examOn ? 1 : 0;
        RegSetValueExW(k, L"ExamMode", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegSetValueExW(k, L"ExamPwd", 0, REG_SZ, (LPBYTE)g_examPwd, (DWORD)((wcslen(g_examPwd) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// 下课后自动弹课表：注册表 SchedPop（默认 1）。关掉只影响"自动弹"，手动点小岛照旧。
static void LoadSchedCfg()
{
    HKEY k;
    DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        if (RegQueryValueExW(k, L"SchedPop", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) g_schedPop = (v != 0);
        RegCloseKey(k);
    }
}
static void SaveSchedCfg()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
    {
        DWORD v = g_schedPop ? 1 : 0;
        RegSetValueExW(k, L"SchedPop", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegCloseKey(k);
    }
}

// 把岛强行摆成"迷你岛定格"：不管现在是大岛/小岛/变身中，一律立刻变成迷你岛。
// 考试模式下这是唯一的形态，所以不走动画（学生看到"岛在收"没有意义）。
static void ForceNotchOnly()
{
    // 2026-11-29：停靠中（副岛占主位）→ 真刘海会画在它下面，两个钟叠一起 → 先把停靠解开
    if (SideAnim_Occupying()) { SideHide(SideAnim_OccupiedKind()); g_docked = false; }
    SideMergeCancel();
    SideHide(-1);                       // 考试模式只留时间，副岛一律清掉
    nt = true; nv = 255; na = NowMs();
    pp = false; hh = false; hintVisible = false;
    islandW = NOTCH_WIDTH; islandH = NOTCH_HEIGHT;
    islandY = NOTCH_Y; islandX = (B - islandW) / 2;
    sf = 0.0f; sf0 = 0.0f; sf1 = 0.0f;
    bigH = ISLAND_HEIGHT; bigW = NOTCH_WIDTH;
    islandMode = MODE_NOTCH_HOLD;
    hideAtMs = 0;                       // 不自动收
    ComputeCanvasSize();
    UpdateIslandDisplay(hMain, 1.0f, 255);
}

void ApplyExamMode(bool on)
{
    g_examOn = on;
    SaveExamCfg();
    if (on)
    {
        // 开考那一刻可能有铃声/音乐正在放 —— 立刻停掉，别让它响完
        BgmStop();
        mciSendStringW(L"close ilsaudio", NULL, 0, NULL);
        mciSendStringW(L"close ilstry", NULL, 0, NULL);
        ForceNotchOnly();
    }
    else    UpdateIslandDisplay(hMain, 1.0f, 255);
    if (sExam) SendMessageW(sExam, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    SetSyncControls();
}

// 密码输入框：一个独立的模态小窗（标准控件，和设置窗口一致）
static bool g_pwdDone = false;
static bool g_pwdOK = false;      // 2026-11-29：只有密码真的对才置 true（原来取消/关闭也算过闸）
static LRESULT CALLBACK PwdProc(HWND h, UINT m, WPARAM wParam, LPARAM lParam)
{
    switch (m)
    {
    case WM_CREATE:
    {
        HINSTANCE hi = GetModuleHandleW(NULL);
        HFONT f = GetGuiFont(10, false);
        HWND st = CreateWindowExW(0, L"STATIC", L"请输入考试模式的二级密码", WS_CHILD | WS_VISIBLE,
                                  18, 14, 340, 22, h, NULL, hi, NULL);
        HWND ed = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | ES_PASSWORD | ES_NUMBER | ES_AUTOHSCROLL,
                                  18, 44, 340, 28, h, (HMENU)2001, hi, NULL);
        HWND ok = CreateWindowExW(0, L"BUTTON", L"确定", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                  196, 88, 76, 30, h, (HMENU)IDOK, hi, NULL);
        HWND ca = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE,
                                  282, 88, 76, 30, h, (HMENU)IDCANCEL, hi, NULL);
        SendMessageW(st, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ed, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ok, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ca, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ed, EM_SETLIMITTEXT, 15, 0);
        SetFocus(ed);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK)
        {
            wchar_t buf[32] = {0};
            GetDlgItemTextW(h, 2001, buf, 32);
            if (wcscmp(buf, g_examPwd) == 0) { g_pwdOK = true; g_pwdDone = true; DestroyWindow(h); }
            else MessageBoxW(h, L"密码不正确。", L"考试模式", MB_OK | MB_ICONWARNING);
            return 0;
        }
        if (LOWORD(wParam) == IDCANCEL) { g_pwdOK = false; g_pwdDone = true; DestroyWindow(h); return 0; }
        break;
    case WM_CLOSE: g_pwdOK = false; g_pwdDone = true; DestroyWindow(h); return 0;
    }
    return DefWindowProcW(h, m, wParam, lParam);
}
static bool AskExamPassword(HWND owner)
{
    // 2026-11-29：防重入 —— 密码框自己跑消息循环，期间再来一次"打开设置"会再弹一个框
    //（实测：两个密码框叠着，输对了也像没反应）→ 只允许一个。
    static bool busy = false;
    if (busy) return false;
    busy = true;
    static bool regd = false;
    if (!regd)
    {
        regd = true;
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = PwdProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"MobileExamPwd";
        wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassW(&wc);
    }
    g_pwdDone = false;
    g_pwdOK = false;
    const int W = 392, H = 168;
    RECT wa = {0};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + (wa.right - wa.left - W) / 2;
    int y = wa.top + (wa.bottom - wa.top - H) / 2;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MobileExamPwd", L"考试模式 — 需要密码",
                               WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, W, H,
                               owner, NULL, GetModuleHandleW(NULL), NULL);
    if (!dlg) { busy = false; return false; }
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
    SetFocus(GetDlgItem(dlg, 2001));
    MSG msg;
    while (!g_pwdDone && GetMessageW(&msg, NULL, 0, 0))
    {
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    busy = false;
    return g_pwdOK;
}

// ===== 课表页：刷新下拉 + 回填格子（2026-11-21）=====
// ===== 清理旧版残留（2026-11-21，用户要求：默认只清主线，可选连 Turbo）=====
struct CleanItem { int isTurbo; wchar_t path[MAX_PATH]; };
static std::vector<CleanItem> g_cleanItems;
static bool g_cleanWithTurbo = false, g_cleanDone = false;
int  g_cleanDeleted = 0;

static void ScanOldVersions()
{
    g_cleanItems.clear();
    // 主线残留（V1.3 自己用的 IslandAlarm 键/自启动不动！）
    wchar_t p[MAX_PATH];
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, p);
    const wchar_t* mains[] = { L"IslandAlarm13" };
    for (auto d : mains)
    {
wchar_t full[MAX_PATH]; swprintf_s(full, L"%s\\%s", p, d);
if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) { CleanItem it; it.isTurbo=0; wcscpy_s(it.path, full); g_cleanItems.push_back(it); }
    }
    // 桌面旧主线 exe（只列明确是旧版主线的名字；V1.3 自己的 mobile-v1.3.exe 绝不列）
    wchar_t desk[MAX_PATH];
    SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desk);
    const wchar_t* oldExes[] = { L"mobile-v1.2.exe", L"mobile-v1.1.exe", L"mobile-v1.0.exe", L"islands-v1.0.exe" };
    for (auto e : oldExes)
    {
wchar_t full[MAX_PATH]; swprintf_s(full, L"%s\\MOBILE\\%s", desk, e);
if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) { CleanItem it; it.isTurbo=0; wcscpy_s(it.path, full); g_cleanItems.push_back(it); }
    }
    // Turbo 支线（只有勾选时才清）
    const wchar_t* turbos[] = { L"IslandAlarmTurbo" };
    for (auto d : turbos)
    {
wchar_t full[MAX_PATH]; swprintf_s(full, L"%s\\%s", p, d);
if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) { CleanItem it; it.isTurbo=1; wcscpy_s(it.path, full); g_cleanItems.push_back(it); }
    }
    // 注册表旧键（V1.3 自己的 IslandAlarm 和 TD 的 IslandAlarmTD 绝不列）
    {
HKEY k;
if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\IslandAlarm13", 0, KEY_READ, &k) == ERROR_SUCCESS)
{
    RegCloseKey(k);
    CleanItem it; it.isTurbo = 0;
    wcscpy_s(it.path, L"注册表: HKCU\\Software\\IslandAlarm13");
    g_cleanItems.push_back(it);
}
if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\IslandAlarmTurbo", 0, KEY_READ, &k) == ERROR_SUCCESS)
{
    RegCloseKey(k);
    CleanItem it; it.isTurbo = 1;
    wcscpy_s(it.path, L"注册表: HKCU\\Software\\IslandAlarmTurbo");
    g_cleanItems.push_back(it);
}
    }
}

static void DoClean()
{
    g_cleanDeleted = 0;
    for (auto& it : g_cleanItems)
    {
if (it.isTurbo && !g_cleanWithTurbo) continue;
if (wcsncmp(it.path, L"注册表:", 7) == 0)
{
    if (RegDeleteTreeW(HKEY_CURRENT_USER, it.path + 7) == ERROR_SUCCESS) g_cleanDeleted++;
}
else
{
    // 送回收站（不硬删）
    wchar_t from[MAX_PATH + 2] = {0}; wcscpy_s(from, MAX_PATH, it.path);   // pFrom 要双空结尾，原来越界一格
    SHFILEOPSTRUCTW fo = {0};
    fo.hwnd = stw; fo.wFunc = FO_DELETE; fo.pFrom = from;
    fo.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
    if (SHFileOperationW(&fo) == 0 && !fo.fAnyOperationsAborted) g_cleanDeleted++;
}
    }
}

static bool ShowCleanDialog(HWND owner)
{
    static bool regd = false;
    if (!regd)
    {
regd = true;
WNDCLASSW wc = {0};
wc.lpfnWndProc = CleanProc;
wc.hInstance = GetModuleHandleW(NULL);
wc.lpszClassName = L"MobileCleanOld";
wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
wc.hCursor = LoadCursor(NULL, IDC_ARROW);
RegisterClassW(&wc);
    }
    ScanOldVersions();
    g_cleanWithTurbo = false;
    g_cleanDone = false;
    const int W = 480, H = 280;
    RECT wa = {0}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + (wa.right - wa.left - W) / 2;
    int y = wa.top + (wa.bottom - wa.top - H) / 2;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MobileCleanOld", L"清理旧版残留",
                       WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, W, H,
                       owner, NULL, GetModuleHandleW(NULL), NULL);
    if (!dlg) return false;
    ShowWindow(dlg, SW_SHOW);
    MSG msg;
    while (!g_cleanDone && IsWindow(dlg))
    {
if (GetMessageW(&msg, NULL, 0, 0))
{
    TranslateMessage(&msg); DispatchMessageW(&msg);
}
    }
    bool confirmed = g_cleanDone;
    if (confirmed) DoClean();
    return confirmed;
}

// 胶囊子标签单击（2026-11-21）：BS_OWNERDRAW 按钮在这套自绘体系里第一次点击只给焦点、
// 要第二次才发 BN_CLICKED —— 用户报"选项卡要双击才打开"。照搬 CheckBoxSub 的做法：
// 自己拦 LBUTTONUP / POINTERUP，直接给父窗发 BN_CLICKED，单击必生效，触控也一起覆盖。
static LRESULT CALLBACK TabClickSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref)
{
    if (m == WM_LBUTTONUP || m == WM_POINTERUP || m == WM_TOUCH)
    {
        SendMessageW(GetParent(h), WM_COMMAND,
                     MAKEWPARAM(GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
        if (m != WM_LBUTTONUP) return 0;   // 触控消息吞掉，避免系统再发一遍
    }
    return DefSubclassProc(h, m, w, l);
}

static LRESULT CALLBACK CleanProc(HWND h, UINT m, WPARAM wParam, LPARAM lParam)
{
    switch (m)
    {
    case WM_CREATE:
    {
        HINSTANCE hi = GetModuleHandleW(NULL);
        HFONT f = GetGuiFont(10, false);
        // 清单文本
std::wstring list = L"扫描到的残留：\r\n";
for (auto& it : g_cleanItems)
{
    if (it.isTurbo) continue;   // Turbo 项默认不显示，勾选复选框后再显示
    list += L"  · "; list += it.path; list += L"\r\n";
}
if (list == L"扫描到的残留：\r\n") list += L"  （没有主线残留）\r\n";
HWND st = CreateWindowExW(0, L"EDIT", list.c_str(),
                          WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOHSCROLL | ES_AUTOVSCROLL,
                          16, 14, 440, 170, h, (HMENU)3000, hi, NULL);
SendMessageW(st, WM_SETFONT, (WPARAM)f, TRUE);
HWND cb = CreateWindowExW(0, L"BUTTON", L"同时清理 Turbo 支线（默认不勾）",
                          WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                          16, 192, 300, 24, h, (HMENU)3001, hi, NULL);
SendMessageW(cb, WM_SETFONT, (WPARAM)f, TRUE);
HWND ok = CreateWindowExW(0, L"BUTTON", L"确认清理", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                          190, 228, 120, 30, h, (HMENU)IDOK, hi, NULL);
HWND ca = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE,
                          320, 228, 100, 30, h, (HMENU)IDCANCEL, hi, NULL);
SendMessageW(ok, WM_SETFONT, (WPARAM)f, TRUE);
SendMessageW(ca, WM_SETFONT, (WPARAM)f, TRUE);
return 0;
    }
    case WM_COMMAND:
if (LOWORD(wParam) == 3001)
{
    g_cleanWithTurbo = (SendMessageW(GetDlgItem(h, 3001), BM_GETCHECK, 0, 0) == BST_CHECKED);
    // 重新生成清单文本
    std::wstring list = L"扫描到的残留：\r\n";
    for (auto& it : g_cleanItems)
    {
        if (it.isTurbo && !g_cleanWithTurbo) continue;
        list += it.isTurbo ? L"  [Turbo] " : L"  ";
        list += it.path; list += L"\r\n";
    }
    if (list == L"扫描到的残留：\r\n") list += L"  （没有可清理项）\r\n";
    SetWindowTextW(GetDlgItem(h, 3000), list.c_str());
    return 0;
}
if (LOWORD(wParam) == IDOK) { g_cleanDone = true; DestroyWindow(h); return 0; }
if (LOWORD(wParam) == IDCANCEL) { g_cleanDone = false; DestroyWindow(h); return 0; }
break;
    case WM_CLOSE: g_cleanDone = false; DestroyWindow(h); return 0;
    }
    return DefWindowProcW(h, m, wParam, lParam);
}

// 改名对话框（课表/作息表共用）
static int  g_renameKind = 0;   // 0=课表 1=作息表
static bool g_renameDone = false;
static wchar_t g_renameBuf[MAX_NAME_CHARS] = {0};

static LRESULT CALLBACK RenameProc(HWND h, UINT m, WPARAM wParam, LPARAM lParam)
{
    switch (m)
    {
    case WM_CREATE:
    {
        HINSTANCE hi = GetModuleHandleW(NULL);
        HFONT f = GetGuiFont(10, false);
        HWND st = CreateWindowExW(0, L"STATIC", L"请输入新名字：", WS_CHILD | WS_VISIBLE,
                                  18, 14, 340, 22, h, NULL, hi, NULL);
        HWND ed = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", g_renameBuf,
                                  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                  18, 44, 340, 28, h, (HMENU)2002, hi, NULL);
        HWND ok = CreateWindowExW(0, L"BUTTON", L"确定", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                  196, 88, 76, 30, h, (HMENU)IDOK, hi, NULL);
        HWND ca = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE,
                                  282, 88, 76, 30, h, (HMENU)IDCANCEL, hi, NULL);
        SendMessageW(st, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ed, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ok, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ca, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(ed, EM_SETLIMITTEXT, MAX_NAME_CHARS - 1, 0);
        SetFocus(ed);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK)
        {
            GetDlgItemTextW(h, 2002, g_renameBuf, MAX_NAME_CHARS);
            if (g_renameBuf[0]) { g_renameDone = true; DestroyWindow(h); }
            return 0;
        }
        if (LOWORD(wParam) == IDCANCEL) { g_renameDone = false; DestroyWindow(h); return 0; }
        break;
    case WM_CLOSE: g_renameDone = false; DestroyWindow(h); return 0;
    }
    return DefWindowProcW(h, m, wParam, lParam);
}

bool AskRename(HWND owner, int kind, const wchar_t* current, wchar_t* out)
{
    static bool regd = false;
    if (!regd)
    {
        regd = true;
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = RenameProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"MobileRename";
        wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassW(&wc);
    }
    g_renameKind = kind;
    wcscpy_s(g_renameBuf, current ? current : L"");
    g_renameDone = false;
    const int W = 392, H = 148;
    RECT wa = {0}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + (wa.right - wa.left - W) / 2;
    int y = wa.top + (wa.bottom - wa.top - H) / 2;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MobileRename", L"改名",
                               WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, W, H,
                               owner, NULL, GetModuleHandleW(NULL), NULL);
    if (!dlg) return false;
    ShowWindow(dlg, SW_SHOW);
    MSG msg;
    while (!g_renameDone && IsWindow(dlg))
    {
        if (GetMessageW(&msg, NULL, 0, 0))
        {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { g_renameDone = false; DestroyWindow(dlg); break; }
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    if (g_renameDone && out) wcscpy_s(out, MAX_NAME_CHARS, g_renameBuf);
    return g_renameDone;
}

// 2026-11-25（D）：主页作息列表 —— 按 g_sched 动态显示，点哪个切哪套
void RefreshSchedList()
{
    for (int i = 0; i < MAX_SCHEDULES; i++)
    {
        if (!sSchedItem[i]) continue;
        if (i < g_schedCount)
        {
            SetWindowTextW(sSchedItem[i], g_sched[i].name);
            // 2026-11-29 修"别的界面会蹦出主页的选项"：这里原来无条件 SW_SHOW，
            // 而 SetSyncControls 几乎每次点击都会调用 → 不管在哪页都把主页单选显示出来。
            // 现在只在本页显示（页码 0），别的页一律藏。
            ShowWindow(sSchedItem[i], (gCurPage == 0) ? SW_SHOW : SW_HIDE);
            SendMessageW(sSchedItem[i], BM_SETCHECK, (i == g_curSched) ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        else ShowWindow(sSchedItem[i], SW_HIDE);
    }
    // 说明文字贴着"最后一项下面"，别留在 16 项的滚动区底部看不见
    if (sSchedHint)
        SetWindowPos(sSchedHint, NULL, sSchedHintX, sSchedHintY0 + g_schedCount * 34 + 6,
                     0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

// 课表页：刷新下拉 + 回填格子（2026-11-21）
// 2026-11-30：格子按"当前作息节数"显示/隐藏，换作息不留空行（用户报的预留行/按钮错位）
static void SyncCourseToSched()
{
    if (g_curSched < 0 || g_curSched >= g_schedCount) return;
    int sid = g_sched[g_curSched].id;
    for (int i = 0; i < g_courseCount; i++)
        if (g_course[i].used && g_course[i].host == sid) { g_curCourse = i; return; }
}

static void ApplyCourseRows()
{
    if (!stw) return;
    int rows = (g_curSched >= 0 && g_curSched < g_schedCount) ? g_sched[g_curSched].count : 11;
    if (rows < 1) rows = 1;
    if (rows > MAX_SLOTS) rows = MAX_SLOTS;
    for (int r = 0; r < MAX_SLOTS; r++)
    {
        bool on = (r < rows) && (gCurPage == 2 && gSubPage == 5);   // 只有课表子页才亮，别洒到主页上
        if (sRowLab[r])
        {
            SetWindowTextW(sRowLab[r], SlotName(r));   // 换作息后节次名也跟着换（冬季 9 节没有午自习）
            ShowWindow(sRowLab[r], on ? SW_SHOW : SW_HIDE);
        }
        for (int d = 0; d < 5; d++)
            if (sCell[d][r]) ShowWindow(sCell[d][r], on ? SW_SHOW : SW_HIDE);
    }
}

void RefreshCourseUI()
{    if (!stw) return;
    ApplyCourseRows();
    if (sCourseCombo)
    {
        SendMessageW(sCourseCombo, CB_RESETCONTENT, 0, 0);
        for (int i = 0; i < g_courseCount; i++)
            if (g_course[i].used) SendMessageW(sCourseCombo, CB_ADDSTRING, 0, (LPARAM)g_course[i].name);
        SendMessageW(sCourseCombo, CB_SETCURSEL, g_curCourse, 0);
    }
    if (sSchedCombo)
    {
        SendMessageW(sSchedCombo, CB_RESETCONTENT, 0, 0);
        for (int i = 0; i < g_schedCount; i++)
            if (g_sched[i].used) SendMessageW(sSchedCombo, CB_ADDSTRING, 0, (LPARAM)g_sched[i].name);
        SendMessageW(sSchedCombo, CB_SETCURSEL, g_curSched, 0);
    }
    if (g_courseHint)
    {
        if (CourseExpired())                    SetWindowTextW(g_courseHint, L"课表已过有效期，当前显示「无课表」");
        else if (g_curCourse >= 0 && g_curCourse < g_courseCount && g_course[g_curCourse].host < 0)
            SetWindowTextW(g_courseHint, L"此课表未绑定作息表，暂不启用 —— 请在右侧选一套作息");
        else SetWindowTextW(g_courseHint, L"");
    }
    // 回填格子
    int rows = (g_curSched >= 0 && g_curSched < g_schedCount) ? g_sched[g_curSched].count : 11;
    if (rows < 1) rows = 1; if (rows > MAX_SLOTS) rows = MAX_SLOTS;
    if (g_curCourse >= 0 && g_curCourse < g_courseCount)
    {
        CourseDef& c = g_course[g_curCourse];
        for (int r = 0; r < rows; r++)
            for (int d = 0; d < 5; d++)
                if (sCell[d][r]) SetWindowTextW(sCell[d][r], (r < c.count) ? c.cell[d][r] : L"");
    }
    InvalidateRect(stw, NULL, TRUE);
    RefreshSchedList();      // 2026-11-25（D）：作息新建/改名/删除后主页列表同步
}

// ============================================================================
// 2026-11-29：课表 Excel 快捷导入
//   xlsx 就是 zip —— zlib 解包 → sharedStrings + worksheets/sheetN.xml
//   **不认文件名 / sheet 名**，只认内容：表头行必须出现"星期一..星期五"，A 列是节次标签。
//   只填格子、不保存 —— 用户看完点「保存课表」才落盘（这就是二次确认）。
// ============================================================================
static std::wstring U8ToW(const std::string& s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static bool ZipReadEntry(const BYTE* z, size_t nz, const char* want, std::vector<BYTE>& out)
{
    if (nz < 22) return false;
    size_t e = nz - 22;
    while (e > 0)
    {
        if (z[e] == 0x50 && z[e+1] == 0x4b && z[e+2] == 0x05 && z[e+3] == 0x06) break;
        e--;
    }
    if (e == 0) return false;
    unsigned cnt = *(const unsigned short*)(z + e + 10);
    unsigned cdoff = *(const unsigned*)(z + e + 16);
    if (cdoff >= nz) return false;
    size_t p = cdoff;
    size_t wl = strlen(want);
    for (unsigned i = 0; i < cnt; i++)
    {
        if (p + 46 > nz) return false;
        if (!(z[p] == 0x50 && z[p+1] == 0x4b && z[p+2] == 0x01 && z[p+3] == 0x02)) return false;
        unsigned method = *(const unsigned short*)(z + p + 10);
        unsigned csize  = *(const unsigned*)(z + p + 20);
        unsigned usize  = *(const unsigned*)(z + p + 24);
        unsigned nlen   = *(const unsigned short*)(z + p + 28);
        unsigned elen   = *(const unsigned short*)(z + p + 30);
        unsigned clen   = *(const unsigned short*)(z + p + 32);
        unsigned lhoff  = *(const unsigned*)(z + p + 42);
        if (nlen == wl && (size_t)p + 46 + nlen <= nz && !memcmp(z + p + 46, want, nlen) && (size_t)lhoff + 30 <= nz)
        {
            unsigned lnlen = *(const unsigned short*)(z + lhoff + 26);
            unsigned lelen = *(const unsigned short*)(z + lhoff + 28);
            size_t d = (size_t)lhoff + 30 + lnlen + lelen;
            if (d + csize > nz) return false;
            if (method == 0) { out.assign(z + d, z + d + csize); return true; }
            if (method == 8)
            {
                out.resize(usize ? usize : (size_t)csize * 8);
                z_stream s; memset(&s, 0, sizeof(s));
                if (inflateInit2(&s, -15) != Z_OK) return false;
                s.next_in = (Bytef*)(z + d); s.avail_in = csize;
                s.next_out = out.data(); s.avail_out = (uInt)out.size();
                int rc = inflate(&s, Z_FINISH);
                size_t got = out.size() - s.avail_out;
                inflateEnd(&s);
                out.resize(got);
                return got > 0 && (rc == Z_STREAM_END || rc == Z_OK);
            }
            return false;
        }
        p += 46 + nlen + elen + clen;
    }
    return false;
}

static void XlParseShared(const std::vector<BYTE>& x, std::vector<std::wstring>& ss)
{
    std::string s((const char*)x.data(), x.size());
    size_t p = 0;
    while ((p = s.find("<si", p)) != std::string::npos)
    {
        size_t e = s.find("</si>", p);
        if (e == std::string::npos) break;
        std::wstring acc;
        size_t q = p;
        // <t> 或 <t xml:space="preserve">，两种都认
        while (q < e && (q = s.find("<t", q)) != std::string::npos)
        {
            size_t gt = s.find('>', q);
            if (gt == std::string::npos || gt > e) break;
            size_t v1 = s.find("</t>", gt);
            if (v1 == std::string::npos || v1 > e) break;
            acc += U8ToW(s.substr(gt + 1, v1 - gt - 1));
            q = v1 + 4;
        }
        ss.push_back(acc);
        p = e + 5;
    }
}

struct XCell { int r, c; std::wstring t; };
static void XlParseSheet(const std::vector<BYTE>& x, const std::vector<std::wstring>& ss, std::vector<XCell>& cs)
{
    std::string s((const char*)x.data(), x.size());
    size_t p = 0;
    int scanned = 0;
    while ((p = s.find("<c ", p)) != std::string::npos)
    {
        size_t te = s.find('>', p);
        if (te == std::string::npos) break;
        std::string tag = s.substr(p, te - p);
        int row = 0, col = 0;
        size_t rq = tag.find("r=\"");
        if (rq != std::string::npos)
        {
            size_t q = rq + 3;
            while (q < tag.size() && isalpha((unsigned char)tag[q])) { col = col * 26 + (toupper(tag[q]) - 'A' + 1); q++; }
            while (q < tag.size() && isdigit((unsigned char)tag[q])) { row = row * 10 + (tag[q] - '0'); q++; }
        }
        size_t ce = s.find("</c>", te);
        if (ce == std::string::npos) ce = te;
        bool isS = tag.find("t=\"s\"") != std::string::npos;
        bool isInline = tag.find("inlineStr") != std::string::npos;
        std::wstring txt;
        if (isInline)
        {
            // openpyxl / 部分 WPS 写法：<c t="inlineStr"><is><t>文字</t></is></c>
            // 注意：<t 必须在当前单元格范围内（原来写了个 te+4000<s.size() 的蠢判断，
            // 文件一过 4KB 后面的单元格全被跳过 —— 害得第 4 行以后都不导入）
            size_t t0 = s.find("<t", te);
            if (t0 != std::string::npos && t0 < ce)
            {
                size_t gt = s.find('>', t0);
                size_t t1 = (gt != std::string::npos) ? s.find("</t>", gt) : std::string::npos;
                if (gt != std::string::npos && t1 != std::string::npos) txt = U8ToW(s.substr(gt + 1, t1 - gt - 1));
            }
        }
        else
        {
            size_t v0 = s.find("<v>", te);
            if (v0 != std::string::npos && v0 < ce)
            {
                size_t v1 = s.find("</v>", v0);
                if (v1 != std::string::npos && v1 < ce + 200)
                {
                    std::string v = s.substr(v0 + 3, v1 - v0 - 3);
                    if (isS) { int idx = atoi(v.c_str()); if (idx >= 0 && idx < (int)ss.size()) txt = ss[idx]; }
                    else txt = U8ToW(v);
                }
            }
        }
        if (row > 0 && col > 0 && !txt.empty()) cs.push_back({ row, col, txt });
        p = te;
    }
}

static bool IsDayName(const std::wstring& t, int* dayOut)
{
    const wchar_t* nums = L"一二三四五六日";
    for (int i = 0; i < 7; i++)
    {
        if (t.find(nums[i]) == std::wstring::npos) continue;
        if (t.find(L"星期") != std::wstring::npos || t.find(L"周") != std::wstring::npos)
        { *dayOut = i; return true; }
    }
    return false;
}

// 找第 n 个时间段对应的 slot：先按阿拉伯数字，再按中文数字（"第五时间段"），
// 最后按"第…时间段/节"的先后顺序取第 n 个 —— 原来的"直接 return n"会撞上午自习（踩过）
static int XlFindSlotByNum(int n)
{
    if (g_curSched < 0 || g_curSched >= g_schedCount || n <= 0) return -1;
    ScheduleDef& sc = g_sched[g_curSched];
    wchar_t key[16]; swprintf_s(key, L"第%d", n);
    for (int i = 0; i < sc.count; i++) if (wcsstr(sc.slot[i].name, key)) return i;
    static const wchar_t* cn[] = { L"", L"一", L"二", L"三", L"四", L"五", L"六", L"七", L"八", L"九", L"十",
                                   L"十一", L"十二", L"十三", L"十四", L"十五" };
    if (n <= 15)
    {
        wchar_t k2[24]; swprintf_s(k2, L"第%s", cn[n]);
        for (int i = 0; i < sc.count; i++) if (wcsstr(sc.slot[i].name, k2)) return i;
    }
    int seen = 0;
    for (int i = 0; i < sc.count; i++)
        if (wcsstr(sc.slot[i].name, L"时间段") || wcsstr(sc.slot[i].name, L"节"))
        { if (seen + 1 == n) return i; seen++; }
    return -1;
}

// 节次标签 → 当前作息的节次下标（按名字匹配，认不出就返回 -1 让用户自己看报告）
static int XlMapPeriod(const std::wstring& lab)
{
    if (g_curSched < 0 || g_curSched >= g_schedCount) return -1;
    ScheduleDef& sc = g_sched[g_curSched];
    std::wstring u;
    for (wchar_t ch : lab) if (ch != L' ' && ch != L'\t' && ch != L'\x3000') u += ch;
    if (u.empty()) return -1;
    size_t p = u.find(L"第");
    if (p != std::wstring::npos)
    {
        int n = 0; size_t q = p + 1;
        while (q < u.size() && u[q] >= L'0' && u[q] <= L'9') { n = n * 10 + (u[q] - L'0'); q++; }
        // 2026-11-29：学校真表大多写"第一节"不是"第1节" —— 阿拉伯数字解析不出来时，
        // 再把"第"后面那个中文数字反查成序号（支持 一~九、十、十一~十五）
        if (n == 0 && p + 1 < u.size())
        {
            // 注意：中文数字的码位不连续（一=4E00 二=4E8C 三=4E09…），必须查表不能加偏移，
            // 也不能用"一..九"区间判断 —— 二/四/五/六/八 都在区间外。
            static const wchar_t* cw[] = { L"一", L"二", L"三", L"四", L"五", L"六", L"七", L"八", L"九" };
            auto cd = [&](size_t idx) -> int
            {
                if (idx >= u.size()) return 0;
                for (int k2 = 0; k2 < 9; k2++) if (u[idx] == cw[k2][0]) return k2 + 1;
                return 0;
            };
            wchar_t c1 = u[p + 1];
            int d1 = cd(p + 1);
            if (c1 == L'十')      n = 10 + cd(p + 2);
            else if (c1 == L'廿') n = 20 + cd(p + 2);
            else if (d1)
            {
                if (p + 2 < u.size() && u[p + 2] == L'十') n = d1 * 10 + cd(p + 3);
                else n = d1;
            }
        }
        if (n > 0)
        {
            int r = XlFindSlotByNum(n);
            if (r >= 0) return r;
        }
    }
    if (u.find(L"早读") != std::wstring::npos)
        for (int i = 0; i < sc.count; i++) if (wcsstr(sc.slot[i].name, L"早读")) return i;
    if (u.find(L"午自") != std::wstring::npos || u.find(L"午休") != std::wstring::npos)
        for (int i = 0; i < sc.count; i++) if (wcsstr(sc.slot[i].name, L"午自")) return i;
    if (u.find(L"课服") != std::wstring::npos || u.find(L"课后") != std::wstring::npos)
    {
        // "课后服务1/2" 和 "课后服务一/二" 都要认（模板用的是中文数字）
        int nth = (u.find(L'2') != std::wstring::npos || u.find(L'二') != std::wstring::npos) ? 1 : 0;
        int seen = 0;
        for (int i = 0; i < sc.count; i++)
            if (wcsstr(sc.slot[i].name, L"课服") || wcsstr(sc.slot[i].name, L"课后"))
            { if (seen == nth) return i; seen++; }
        // 兜底：课服1→第8节、课服2→第9节（用户 2026-11-29 指定）
        int r = XlFindSlotByNum(nth == 0 ? 8 : 9);
        if (r >= 0) return r;
        return -1;
    }
    if (u.find(L"体训") != std::wstring::npos)
    {
        for (int i = 0; i < sc.count; i++) if (wcsstr(sc.slot[i].name, L"体训")) return i;
        return sc.count - 1;                                           // 兜底：最后一节
    }
    return -1;
}

static void ImportCourseFromXlsx(const wchar_t* path)
{
    FILE* f = _wfopen(path, L"rb");
    if (!f) { MessageBoxW(stw, L"打开文件失败。", L"导入课表", MB_ICONWARNING); return; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    std::vector<BYTE> zip((size_t)(sz > 0 ? sz : 0));
    bool rok = (sz > 0) && fread(zip.data(), 1, (size_t)sz, f) == (size_t)sz;
    fclose(f);
    if (!rok) { MessageBoxW(stw, L"读文件失败。", L"导入课表", MB_ICONWARNING); return; }

    std::vector<BYTE> sx, sheet;
    ZipReadEntry(zip.data(), zip.size(), "xl/sharedStrings.xml", sx);
    for (int i = 1; i <= 8 && sheet.empty(); i++)
    {
        char nm[64]; sprintf_s(nm, "xl/worksheets/sheet%d.xml", i);
        ZipReadEntry(zip.data(), zip.size(), nm, sheet);
    }
    if (sheet.empty())
    { MessageBoxW(stw, L"这个文件里没找到工作表（不是有效的 .xlsx？）", L"导入课表", MB_ICONWARNING); return; }

    std::vector<std::wstring> ss;
    if (!sx.empty()) XlParseShared(sx, ss);
    std::vector<XCell> cs;
    XlParseSheet(sheet, ss, cs);

    // 表头行：同一行出现 ≥3 个"星期X/周X"
    int headRow = 0;
    int dayCol[5] = { 0, 0, 0, 0, 0 };
    for (int r = 1; r <= 40 && !headRow; r++)
    {
        int tmp[7] = { 0 }; int hit = 0;
        for (size_t i = 0; i < cs.size(); i++)
        {
            if (cs[i].r != r) continue;
            int d = 0;
            if (IsDayName(cs[i].t, &d)) { tmp[d] = cs[i].c; hit++; }
        }
        if (hit >= 3)
        {
            headRow = r;
            for (int d = 0; d < 5; d++) dayCol[d] = tmp[d];
        }
    }
    if (!headRow)
    {
        MessageBoxW(stw, L"没认出课表版式：表头行必须能看到「星期一 ~ 星期五」。\n\n请用课表模板（第 2 行是星期）。", L"导入课表", MB_ICONWARNING);
        return;
    }

    int rows = (g_curSched >= 0 && g_curSched < g_schedCount) ? g_sched[g_curSched].count : 11;
    if (rows < 1) rows = 1; if (rows > MAX_SLOTS) rows = MAX_SLOTS;
    // 2026-11-29：先整张表清空再按 Excel 填 —— 表里没有的行 = 这节没课，
    // 不能留着上一次的旧科目（新旧混一张表比全空还难受）
    for (int r = 0; r < rows; r++)
        for (int d = 0; d < 5; d++)
            if (sCell[d][r]) SetWindowTextW(sCell[d][r], L"");
    std::wstring rep;
    int okN = 0, skipN = 0, unknownN = 0;
    int slotUsed[32] = { 0 };
    std::wstring slotFirst[32];
    for (size_t i = 0; i < cs.size(); i++)
    {
        if (cs[i].c != 1 || cs[i].r <= headRow) continue;   // 只认 A 列标签行
        std::wstring dayTxt[5];
        bool any = false;
        for (int d = 0; d < 5; d++)
        {
            if (dayCol[d] <= 0) continue;
            for (size_t j = 0; j < cs.size(); j++)
                if (cs[j].r == cs[i].r && cs[j].c == dayCol[d]) { dayTxt[d] = cs[j].t; if (!cs[j].t.empty()) any = true; break; }
        }
        if (!any) { skipN++; continue; }                     // 整行合并（眼保健操/大课间/午休…）
        int pi = XlMapPeriod(cs[i].t);
        if (pi < 0 || pi >= rows) { unknownN++; if (rep.size() < 1000) rep += L"  未识别：" + cs[i].t + L"\n"; continue; }
        if (pi < 32)
        {
            if (slotUsed[pi])
                rep += L"  ⚠ 冲突：" + slotFirst[pi] + L" 和 " + cs[i].t + L" 都映射到「" + g_sched[g_curSched].slot[pi].name + L"」（后者覆盖前者）\n";
            else { slotUsed[pi] = 1; slotFirst[pi] = cs[i].t; }
        }
        for (int d = 0; d < 5; d++)
            if (dayCol[d] > 0 && sCell[d][pi]) SetWindowTextW(sCell[d][pi], dayTxt[d].c_str());
        okN++;
        if (rep.size() < 1000) rep += L"  " + cs[i].t + L" → " + g_sched[g_curSched].slot[pi].name + L"\n";
    }

    wchar_t head[512];
    swprintf_s(head, L"识别到表头（第 %d 行）：星期一 ~ 星期五\n导入 %d 行，跳过 %d 行（整行合并的），未识别 %d 行。\n\n已填入表格，但【还没有保存】。\n请检查格子，确认无误后点「保存课表」。\n\n", headRow, okN, skipN, unknownN);
    std::wstring msg = head + rep;
    MessageBoxW(stw, msg.c_str(), L"导入课表（未保存）", MB_ICONINFORMATION);
    if (okN > 0)
    {
        g_courseDirty = true;
        if (sSaveBtn) InvalidateRect(sSaveBtn, NULL, TRUE);
    }
}

// ============================================================================
// 测试中心（2026-11-23）—— 用户能看到的每一种形态，这里都能单独点出来看
// 独立窗口：左侧 6 类导航，右侧按钮网格。点一下 = 定格展示（不自动轮播，方便逐个检查）。
// ============================================================================
void ShowPrivacyIsland(int kind);   // 实现在后面，这里先声明
void TriggerAlarmManual(AlarmType type);
void HolidayEggKey(wchar_t* key, size_t sz);

static HWND g_tcBtn[80] = {0};       // 测试项按钮（旧独立窗口用）
static HWND g_tcCatBtn[6] = {0};     // 分类按钮（旧独立窗口用）
// 2026-11-23 内嵌到"更多"页：按钮句柄 + 切分类显隐
static HWND sTcCat[TC_CAT_COUNT] = {0};
static HWND sTcItem[TC_CAT_COUNT][16] = {0};
struct TcItem { const wchar_t* label; int cmd; };

// 六大类，每类一组按钮
static const wchar_t* TC_CATS[] = {
    L"岛形态", L"多岛组合", L"天气", L"天空时段", L"节日彩蛋", L"其它状态"
};

static const TcItem TC_ITEMS[TC_CAT_COUNT][16] = {
    // 0 岛形态
    {
        {L"迷你岛（时间）", 0}, {L"收起迷你岛", 1}, {L"小岛（倒计时）", 2},
        {L"下课了（大岛）", 3}, {L"上课了（大岛）", 4}, {L"课表岛", 5},
        {L"播放器岛", 6}, {L"关闭播放器", 7}, {L"提醒音（只响）", 8},
        {L"一次性倒计时", 9}, {L"清除所有岛", 10}, {NULL, -1}
    },
    // 1 多岛组合
    {
        {L"仅主岛（倒计时）", 20}, {L"主岛 + 右侧时间", 21}, {L"主岛 + 左侧时间", 22},
        {L"主岛 + 双侧时间", 23}, {L"主岛 + 右侧封面", 24}, {L"主岛 + 左侧封面", 25},
        {L"主岛 + 双侧封面", 26}, {L"封面 + 时间组合", 27}, {L"收起全部副岛", 28}, {NULL, -1}
    },
    // 2 天气
    {
        {L"晴", 40}, {L"多云", 41}, {L"阴", 42}, {L"雾", 43},
        {L"雨", 44}, {L"雪", 45}, {L"自动（联网）", 46}, {L"纯色底板", 47},
        {L"天气底板", 48}, {NULL, -1}
    },
    // 3 天空时段
    {
        {L"黎明前（-0.2）", 60}, {L"日出（0.0）", 61}, {L"上午（0.25）", 62},
        {L"正午（0.5）", 63}, {L"下午（0.75）", 64}, {L"日落（1.0）", 65},
        {L"夜幕（1.2）", 65 + 1}, {L"恢复真实时间", 67}, {L"重播天空动画", 68}, {NULL, -1}
    },
    // 4 节日彩蛋
    {
        {L"中秋彩蛋", 80}, {L"国庆彩蛋", 81}, {L"关闭节日皮肤", 82}, {L"恢复节日皮肤", 83},
        {L"节日状态信息", 84}, {NULL, -1}
    },
    // 5 其它状态
    {
        {L"下次提醒时间", 70}, {L"消息：开机自启开", 71}, {L"消息：开机自启关", 72},
        {L"隐私：麦克风", 73}, {L"隐私：摄像头", 74}, {L"隐私：两个都占", 75},
        {L"运行状态信息", 76}, {L"全套自动测试", 77}, {NULL, -1}
    },
};
static const int TC_ITEM_COUNT[TC_CAT_COUNT] = { 11, 9, 9, 9, 5, 8 };
static void TcApplyCat(int cat)
{
    g_tcCat = cat;
    // 切分类 = 销毁旧的测试按钮 + 按当前类重建。
    // 试过"全建好再 ShowWindow 显隐"，但 OWNERDRAW 按钮在这套窗口里显隐不生效，
    // 所有分类的按钮叠在同一坐标、最后建的盖在最上面（实测岛形态页显示其它状态内容）。
    for (int c = 0; c < TC_CAT_COUNT; c++)
        for (int i = 0; i < 16; i++)
        {
            if (sTcItem[c][i]) { DestroyWindow(sTcItem[c][i]); sTcItem[c][i] = NULL; }
        }
    if (stw)
    {
        for (int i = 0; i < TC_ITEM_COUNT[cat]; i++)
        {
            const TcItem& it = TC_ITEMS[cat][i];
            if (!it.label) break;
            int col = i % 3, row = i / 3;
            sTcItem[cat][i] = SetBtn(it.label, 206 + col * 200, 266 + row * 40, 192, 34, ID_TC_BASE + it.cmd);
        }
        // 2026-11-23 修"主页冒出测试按钮"：窗口 Show 之后才在这里建按钮，
        // SetCtl 生下来就带 WS_VISIBLE —— 而开门时 PageApply(0) 已经跑完，
        // 没人再藏它们，11 个"岛形态"按钮就顶在主页上（切过一次页才被 PageApply 接管）。
        // 所以建完立刻对齐当前页：不在「更多」页(5)就马上藏掉。
        if (gCurPage != 5)
            for (int i = 0; i < TC_ITEM_COUNT[cat]; i++)
                if (sTcItem[cat][i]) ShowWindow(sTcItem[cat][i], SW_HIDE);
    }
    for (int c = 0; c < TC_CAT_COUNT; c++)
    {
        if (sTcCat[c]) SendMessageW(sTcCat[c], BM_SETCHECK,
            (c == cat) ? BST_CHECKED : BST_UNCHECKED, 0);
        if (sTcCat[c]) InvalidateRect(sTcCat[c], NULL, TRUE);
    }
}

// 一个测试项：显示名 + 命令号（命令号即 ID_TC_BASE 偏移）

// 让某个岛形态"定格展示"前，先把会打架的状态清干净
static void TcClear()
{
    if (ply) { BgmStop(); ply = false; bgmPause = false; plyPauseAt = 0; }
    SideMergeCancel();
    SideHide(-1);
    SideAnim_Release();
    g_cdManual = false;
    privKind = 0;
    g_tauForce = -999.0;              // 时段测试自己会设；其它测试恢复真实时间
}

// 造一个手动倒计时主岛（非课间也能出）
static void TcManualCountdown(const wchar_t* label)
{
    g_cdManual = true;
    wcscpy_s(g_cdLabel, label ? label : L"测试倒计时");
    rr = NowMs() + 5 * 60 * 1000;
    ShowMiniIsland();
}

// 结束测试（2026-11-25）：一键回到正常状态
static void TcEndTest()
{
    g_cdManual = false;          // 手动倒计时清掉，不然它还会在后台"活着"
    TcRun(10);                   // 全收：岛/副岛/播放器 → MODE_IDLE
    if (ns) ShowNotch();         // 平时常驻的迷你岛恢复（HUD 打开时也能重新看到）
}

// 执行一个测试项
static void TcRun(int cmd)
{
#ifdef PERF_LOG
    { char d[32]; sprintf_s(d, "cmd=%d", cmd); PerfLogW("cmd", 0, d); }
#endif
    // 天气/天空/底板/节日这类"设置型"不改岛状态，其余先清场
    bool setupOnly = (cmd >= 40 && cmd <= 48) || (cmd >= 60 && cmd <= 68) ||
                     (cmd >= 80 && cmd <= 84) || cmd == 76;
    if (!setupOnly) TcClear();

    // 每次点测试都先把上一轮的节日强制恢复成"读注册表"（-1），
    // 免得点过"中秋彩蛋"后，后面所有岛都一直挂着 ● 白点。
    // 注意：下面 case 80/81 会再把它设成 1/2。
    if (cmd != 80 && cmd != 81) g_holidayForce = -1;

    switch (cmd)
    {
    // ---- 岛形态 ----
    case 0:  ShowNotch(); break;
    case 1:  HideNotch(); break;
    case 2:  TcManualCountdown(L"测试倒计时"); break;
    case 3:  TriggerAlarmManual(ALARM_TYPE_CLASS_END); break;
    case 4:  TriggerAlarmManual(ALARM_TYPE_CLASS_START); break;
    case 5:  ShowScheduleIsland(); break;
    case 6:  if (!bgmPlay) BgmPlay(); ShowPlayerIsland(); break;
    case 7:  ClosePlayer(); break;
    case 8:  AudioPlayAsync(ALARM_TYPE_CLASS_START); break;
    case 9:  TcManualCountdown(L"一次性"); break;
    case 10: HideNotch(); SideHide(-1); SideAnim_Release();
             if (ply) { BgmStop(); ply=false; bgmPause=false; }
             islandMode = MODE_IDLE; pp = false; bb = false; nt = false; hh = false;
             if (hMain) UpdateIslandDisplay(hMain, 1.0f, 255); break;

    // ---- 多岛组合 ----
    case 20: TcManualCountdown(L"主岛"); break;
    case 21: TcManualCountdown(L"主岛"); SideShowAt(SIDE_TIME, 0); break;
    case 22: TcManualCountdown(L"主岛"); SideShowAt(SIDE_TIME, 1); break;
    case 23: TcManualCountdown(L"主岛"); SideShow(SIDE_TIME, NULL); SideShow(SIDE_TIME, NULL); break;
    case 24: TcManualCountdown(L"主岛"); SideShowAt(SIDE_PLAYER, 0); break;
    case 25: TcManualCountdown(L"主岛"); SideShowAt(SIDE_PLAYER, 1); break;
    case 26: TcManualCountdown(L"主岛"); SideShow(SIDE_PLAYER, NULL); SideShow(SIDE_PLAYER, NULL); break;
    case 27: TcManualCountdown(L"主岛"); SideShow(SIDE_TIME, NULL); SideShow(SIDE_PLAYER, NULL); break;
    case 28: SideHide(-1); SideAnim_Release(); break;

    // ---- 天气 ----
    case 40: case 41: case 42: case 43: case 44: case 45:
        wxForce = cmd - 40 + 1; wxKind = cmd - 40; wxNextTry = 0;
        SaveWxCfg();
        skyT0 = NowMs(); skyClear = false;   // 重播天空，让新天气立刻画出来
        break;
    case 46: wxForce = 0; wxKind = 0; wxNextTry = 0; SaveWxCfg();
             skyT0 = NowMs(); skyClear = false; break;
    case 47: skyEn = 0; SaveSkyCfg(); break;
    case 48: skyEn = 1; SaveSkyCfg(); skyT0 = NowMs(); skyClear = false; break;

    // ---- 天空时段 ----
    case 60: g_tauForce = -0.20; break;
    case 61: g_tauForce = 0.0; break;
    case 62: g_tauForce = 0.25; break;
    case 63: g_tauForce = 0.50; break;
    case 64: g_tauForce = 0.75; break;
    case 65: g_tauForce = 1.0; break;
    case 66: g_tauForce = 1.20; break;
    case 67: g_tauForce = -999.0; break;
    // 2026-11-23 修"点了重播天空后，之后每改一个测试项都卡"：
    // 原来这里把 skyReplay（用户设置项"每次弹岛都重播"）永久设成 true，
    // 之后每次弹岛都重播 6.5 秒天空、主循环 24ms 全画布重绘 → 一秒一帧。
    // 现在只做一次性重播，不动用户设置。
    case 68: skyT0 = NowMs(); skyClear = false; break;

    // ---- 节日彩蛋 ----
    case 80: case 81:
    {
        // 2026-11-23 修"迷你岛一直在显示中秋白点"：
        // 原来这里写注册表 HolidayForce=1/2，测完关窗口也没清 —— 用户机器从此天天当节日。
        // 现在只改内存，关测试中心时统一恢复，绝不动注册表。
        g_holidayForce = (cmd == 80) ? 1 : 2;         // 只在内存里生效
        holidayEnabled = true;
        holidayPending = true;                        // 直接排彩蛋，不等真实"最后一节课下课"
        break;
    }
    case 82: holidayEnabled = false; SaveHolidayCfg(); break;
    case 83: holidayEnabled = true;  SaveHolidayCfg(); break;
    case 84: ShowMessageIsland(HolidayToday() ? HolidayGreet() : L"今天不是节日"); break;

    // ---- 其它状态 ----
    case 70: ShowNextAlarmTime(); break;
    case 71: ShowMessageIsland(L"开机自启动已开启"); break;
    case 72: ShowMessageIsland(L"开机自启动已关闭"); break;
    case 73: ShowPrivacyIsland(1); break;
    case 74: ShowPrivacyIsland(2); break;
    case 75: ShowPrivacyIsland(3); break;
    case 76: SendMessageW(hMain, WM_COMMAND, ID_TRAY_STATUS, 0); break;
    case 77: SelfTestStart(0); break;
    }
    // 设置型测试（天气/时段/底板）：清掉上一轮残留的岛，重新弹一个干净的，保证效果看得清
    if (setupOnly)
    {
        SideHide(-1); SideAnim_Release();
        if (ply) { BgmStop(); ply = false; bgmPause = false; }
        nt = false; pp = false; bb = false; g_cdManual = false;
        TcManualCountdown(L"天气预览");
    }
    if (hMain) UpdateIslandDisplay(hMain, 1.0f, 255);
}

// 重排测试项按钮（切换分类时）
void ShowSettingsWindow(HWND owner)
{
    // 考试模式：进设置先过密码闸门（只有"还没开窗"时才拦，已经开着的直接前置）
    // 2026-11-29（用户）：密码过了 = 解锁成功，顺手把考试模式关掉——不然进来还得再手动取消一次
    if (!stw && g_examOn)
    {
        if (!AskExamPassword(owner)) return;
        ApplyExamMode(false);
    }
    if (stw) { ShowWindow(stw, SW_RESTORE); SetForegroundWindow(stw); return; }
    static bool reg = false;
    if (!reg)
    {
        reg = true;
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = SetProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"MobileSetWnd";
        wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hIcon = AppIcon();
                RegisterClassW(&wc);
    }
    // 窗口尺寸：**两栏** 860×500。原来是单栏 560×896 —— 又高又窄，
    // 1366×768、4:3 这类屏幕（加上标题栏和非 100% 缩放）底部会被顶出屏幕，按钮点不到。
    // 现在左右分栏：左边放"作息 + 提醒"，右边放"主题 + 迷你岛 + 其他"，高度砍掉一半。
    // 2026-10-27 GUI 改版：一屏两栏改成"左侧导航 + 右侧分页"。
    // 原来 860×500 塞下所有功能，再加东西就没地方了。
    const int CW = 980, CH = 640;
    const int NAV_W = 190;                 // 左侧导航宽度（约 1/5）
    sNavW = NAV_W;                         // 渐变覆盖层要知道内容区从哪开始
    const int CX = NAV_W + 16;             // 右侧内容区左边
    RECT r = {0, 0, CW, CH};
    // 2026-11-13 用户提的方案：加系统滚动条。触控拖动系统自己管，不用我们接 WM_POINTER
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_HSCROLL | WS_VSCROLL
             | WS_CLIPCHILDREN;   // 2026-11-14：不裁子控件的话，父窗口擦背景会把所有控件盖掉再重画 —— 滚动时那一下"全没了"就是它
    AdjustWindowRect(&r, st, FALSE);
    int w = r.right - r.left, h = r.bottom - r.top;
    // 居中的同时**夹进工作区**：屏幕矮的时候（比如 768）也要保证整窗可见，
    // 否则标题栏会跑到屏幕外面去。
    RECT wa = {0,0,0,0};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + (wa.right - wa.left - w) / 2;
    int y = wa.top  + (wa.bottom - wa.top - h) / 2;
    if (y < wa.top) y = wa.top;
    if (y + h > wa.bottom) y = wa.bottom - h;
    if (x < wa.left) x = wa.left;
    // 关键：不加 WS_EX_TOOLWINDOW、也不给 owner → 它会像正常程序一样出现在任务栏
    for (int i2 = 0; i2 < SET_PAGES; i2++) gPageCtl[i2].clear();
    gCurPage = 0;
    stw = CreateWindowExW(0, L"MobileSetWnd", L"mobile 设置", st,
                          x, y, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!stw) return;


    // ===== 左侧导航 + 右侧内容（分页）=====
    static const wchar_t* kNav[SET_PAGES] = { L"主页", L"时间提醒", L"自定义", L"主题", L"迷你岛", L"更多" };

    gSetPage = -1;   // 导航和状态栏不属于任何页
    SetCtl(L"STATIC", L"mobile 设置", SS_LEFT, 18, 14, 150, 26, -1);
    for (int i2 = 0; i2 < SET_PAGES; i2++)
        sNav[i2] = SetCtl(L"BUTTON", kNav[i2], BS_OWNERDRAW,
                          12, 54 + i2 * 44, NAV_W - 24, 38, ID_NAV_BASE + i2);
    sStatus = SetCtl(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 12, CH - 96, NAV_W - 24, 84, -1);

    // ---------- 页 0：作息表 ----------
    gSetPage = 0;
    // ===== 考试模式（要求"一定放最上面"）=====
    sExam = SetCheck(L"考试模式（只保留迷你岛，屏蔽其他所有岛）", CX, 6, 640, 30, ID_SET_EXAM);
    SetCtl(L"STATIC", L"开启后只显示迷你岛时间，其余岛一律不弹；实时天气关闭、底板固定纯色。关闭需从托盘重新进设置并输入密码。",
           SS_LEFT, CX + 4, 38, 760, 20, -1);
    SetCtl(L"STATIC", L"选择一套作息", SS_LEFT, CX, 82, 320, 24, -1);
    // 2026-11-25（D）：主页作息列表改成动态 —— 有几套显示几套（16 个槽位），
    // 别的页新建/改名/删除后由 RefreshSchedList() 同步；点一个直接切过去。
    for (int i = 0; i < MAX_SCHEDULES; i++)
        sSchedItem[i] = SetRadio(L"", CX + 8, 126 + i * 34, 380, 26, ID_SCHED_ITEM + i, i == 0);
    sSchedHintX = CX; sSchedHintY0 = 126;
    sSchedHint = SetCtl(L"STATIC", L"换作息后，倒计时和铃声都按新的时间表走。多套作息在「课表」页新建 / 改名 / 删除，时间来「时间提醒」页改。",
                        SS_LEFT, CX, 126 + MAX_SCHEDULES * 34 + 6, 760, 44, -1);
    RefreshSchedList();

    // ---------- 页 1：时间提醒 ----------
    gSetPage = 1;
    SetCtl(L"STATIC", L"时间提醒", SS_LEFT, CX, 18, 320, 24, -1);
    sAudioOn = SetCheck(L"播放提示音（关掉下面全部灰掉）", CX, 54, 420, 26, ID_TRAY_AUDIO_ON);

    sBgmOn = SetCheck(L"放学播放《回家》", CX, 92, 220, 26, ID_SET_BGM_ON);
    SetCtl(L"STATIC", L"音量", SS_LEFT, CX + 234, 96, 40, 20, -1);
    sVol[2]    = SetSlider(CX + 278, 88, 200, 30, -1);
    sVolPct[2] = SetCtl(L"STATIC", L"0%", SS_LEFT, CX + 484, 96, 44, 20, -1);
    SetBtn(L"试听", CX + 534, 88, 60, 28, ID_SET_PREV2);

    // 独立试听：拖进度条定位 → 点试听从那个位置放。它不读也不写任何铃音配置。
    SetCtl(L"STATIC", L"试听", SS_LEFT, CX, 138, 50, 22, -1);
    sTryPos = SetSlider(CX + 54, 132, 470, 30, -1);
    sTryPct = SetCtl(L"STATIC", L"0%", SS_LEFT, CX + 532, 138, 46, 20, -1);
    SetBtn(L"试听", CX + 584, 132, 76, 30, ID_SET_TRY);
    SetCtl(L"STATIC", L"（从选中的位置开始放，跟上面的铃音设置无关）", SS_LEFT, CX + 54, 160, 500, 20, -1);

    // 三列：到点弹岛 / 上课铃 / 下课铃（都按节次独立）
    SetCtl(L"STATIC", L"到点弹岛", SS_LEFT, CX + 30, 202, 90, 20, -1);
    SetCtl(L"STATIC", L"上课铃",   SS_LEFT, CX + 146, 202, 60, 20, -1);
    SetCtl(L"STATIC", L"下课铃",   SS_LEFT, CX + 392, 202, 60, 20, -1);
    SetCtl(L"STATIC", L"弹窗",     SS_LEFT, CX + 636, 202, 40, 20, -1);
    SetCtl(L"STATIC", L"课表",     SS_LEFT, CX + 672, 202, 40, 20, -1);
    // 2026-11-28：上课/下课 弹窗总开关（跟"播放提示音"同一行右侧）
    sPopUpAll = SetCheck(L"上课弹窗总开关", CX + 430, 54, 170, 26, ID_POPUP_UP);
    sPopDnAll = SetCheck(L"下课弹窗总开关", CX + 608, 54, 170, 26, ID_POPUP_DN);
    for (int i2 = 0; i2 < 11; i2++)
    {
        // trackbar 给矮了（<24px）画不出来，行高给到 32
        int ry = 224 + i2 * 32;
        sPeriod[i2]  = SetCheck(L"", CX + 8, ry + 3, 130, 26, ID_PERIOD_BASE + i2);
        sBellUp[i2]  = SetCheck(L"", CX + 146, ry + 3, 24, 26, ID_BELLUP_BASE + i2);
        sBellUpVol[i2] = SetSlider(CX + 174, ry, 160, 26, ID_BELLUP_VOL_BASE + i2);
        sBellUpPct[i2] = SetCtl(L"STATIC", L"0%", SS_LEFT, CX + 340, ry + 5, 46, 20, -1);
        sBellDn[i2]  = SetCheck(L"", CX + 392, ry + 3, 24, 26, ID_BELLDN_BASE + i2);
        sBellDnVol[i2] = SetSlider(CX + 420, ry, 160, 26, ID_BELLDN_VOL_BASE + i2);
        sBellDnPct[i2] = SetCtl(L"STATIC", L"0%", SS_LEFT, CX + 586, ry + 5, 46, 20, -1);
        sPopChk[i2]      = SetCheck(L"", CX + 640, ry + 3, 24, 26, ID_POPGRID_BASE + i2);
        sSchedPopChk[i2] = SetCheck(L"", CX + 676, ry + 3, 24, 26, ID_SCHEDPOP_BASE + i2);
    }

    // ---------- 页 2：自定义（2026-11-20 改成「胶囊子标签 + 卡片」）----------
    gSetPage = 2;
    SetCtl(L"STATIC", L"自定义", SS_LEFT, CX, 18, 320, 24, -1);

    // 胶囊子标签：自绘（见 WM_DRAWITEM），本身不属于任何一组
    {
        static const wchar_t* subName[SUB_PAGES] = { L"提醒文字", L"时间段", L"自定义提醒", L"外观", L"其他", L"课表" };
        for (int i = 0; i < SUB_PAGES; i++)
        {
            gSubPage = -1;
            sSubTab[i] = SetCtl(L"BUTTON", subName[i], BS_OWNERDRAW,
                                CX + i * 114, 50, 104, 32, ID_SUBTAB_BASE + i);
            if (sSubTab[i]) SetWindowSubclass(sSubTab[i], TabClickSub, 6, 0);   // 单击即切（不再要双击）
        }
    }

    // ---- 组 0：提醒文字 ----
    gSubPage = 0;
    SetCtl(L"STATIC", L"提醒文字", SS_LEFT, CX + 16, 112, 240, 26, -1);
    SetCtl(L"STATIC", L"上课提醒", SS_LEFT, CX + 16, 154, 76, 22, -1);
    sMsgStartEdit = SetEdit(L"", ES_AUTOHSCROLL, CX + 100, 148, 300, 30, ID_MSG_START_EDIT);
    if (sMsgStartEdit) SendMessageW(sMsgStartEdit, EM_SETLIMITTEXT, 30, 0);
    SetCtl(L"STATIC", L"下课提醒", SS_LEFT, CX + 16, 200, 76, 22, -1);
    sMsgEndEdit = SetEdit(L"", ES_AUTOHSCROLL, CX + 100, 194, 300, 30, ID_MSG_END_EDIT);
    if (sMsgEndEdit) SendMessageW(sMsgEndEdit, EM_SETLIMITTEXT, 30, 0);
    SetBtn(L"保存文字", CX + 100, 242, 120, 34, ID_MSG_SAVE);
    SetBtn(L"恢复默认", CX + 232, 242, 120, 34, ID_MSG_RESET);
    SetCtl(L"STATIC", L"改完点保存，下次弹岛就用新文字。", SS_LEFT, CX + 16, 294, 460, 22, -1);

    // ---- 组 1：时间段（选一段，改它的开始/结束时间）----
    gSubPage = 1;
    SetCtl(L"STATIC", L"时间段", SS_LEFT, CX + 16, 112, 240, 26, -1);
    SetCtl(L"STATIC", L"选择时间段", SS_LEFT, CX + 16, 154, 90, 22, -1);
    sPerCombo = SetCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                       CX + 16, 180, 190, 240, ID_PERIOD_COMBO);
    SetCtl(L"STATIC", L"开始", SS_LEFT, CX + 222, 186, 40, 22, -1);
    sPerStart = SetEdit(L"", ES_AUTOHSCROLL, CX + 264, 180, 80, 28, ID_PERIOD_START);
    SetCtl(L"STATIC", L"结束", SS_LEFT, CX + 356, 186, 40, 22, -1);
    sPerEnd = SetEdit(L"", ES_AUTOHSCROLL, CX + 398, 180, 80, 28, ID_PERIOD_END);
    SetBtn(L"应用到该段",   CX + 16, 226, 106, 30, ID_PERIOD_APPLY);
    SetBtn(L"恢复该段默认", CX + 130, 226, 116, 30, ID_PERIOD_RESET);
    SetBtn(L"删除该段",     CX + 254, 226, 96, 30, ID_PERIOD_DEL);
    SetBtn(L"恢复所有段",   CX + 358, 226, 104, 30, ID_PERIOD_ALL);
    SetCtl(L"STATIC", L"格式 HH:MM；至少保留一个时间段。", SS_LEFT, CX + 16, 268, 460, 22, -1);

    // ---- 组 2：自定义提醒（单点）：不用成对，每天或只响一次 ----
    gSubPage = 2;
    SetCtl(L"STATIC", L"自定义提醒（单点）", SS_LEFT, CX + 16, 112, 240, 26, -1);
    sShotTime = SetEdit(L"19:30", ES_AUTOHSCROLL, CX + 16, 150, 80, 28, ID_SHOT_TIME);
    sShotText = SetEdit(L"", ES_AUTOHSCROLL, CX + 104, 150, 210, 28, ID_SHOT_TEXT);
    if (sShotText) SendMessageW(sShotText, EM_SETLIMITTEXT, 30, 0);
    sShotKind = SetCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                       CX + 322, 148, 100, 120, ID_SHOT_KIND);
    if (sShotKind)
    {
        SendMessageW(sShotKind, CB_ADDSTRING, 0, (LPARAM)L"每天");
        SendMessageW(sShotKind, CB_ADDSTRING, 0, (LPARAM)L"只响一次");
        SendMessageW(sShotKind, CB_SETCURSEL, 0, 0);
        MakeComboTouchFriendly(sShotKind);
    }
    SetBtn(L"添加", CX + 430, 148, 76, 30, ID_SHOT_ADD);

    sShotList = SetCtl(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
                       CX + 16, 190, 430, 140, ID_SHOT_LIST);
    if (sShotList) SetWindowSubclass(sShotList, ListScrollSub, 2, 0);   // 触摸拖动滚动
    SetBtn(L"删除选中", CX + 456, 190, 100, 30, ID_SHOT_DEL);
    SetCtl(L"STATIC", L"列表里滚轮可翻。", SS_LEFT, CX + 456, 228, 220, 40, -1);

    // ---- 组 3：文字颜色（16 色固定调色板）----
    gSubPage = 3;
    SetCtl(L"STATIC", L"外观 · 文字颜色", SS_LEFT, CX + 16, 112, 240, 26, -1);
    sColOn = SetCheck(L"启用自定义颜色（关掉＝强制金色）", CX + 16, 148, 420, 26, ID_COL_ON);
    sColTarget = SetCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                        CX + 16, 186, 160, 160, ID_COL_TARGET);
    if (sColTarget)
    {
        static const wchar_t* tg[4] = { L"迷你岛时间", L"大岛时间", L"大岛上方小字", L"倒计时" };
        for (int i = 0; i < 4; i++) SendMessageW(sColTarget, CB_ADDSTRING, 0, (LPARAM)tg[i]);
        SendMessageW(sColTarget, CB_SETCURSEL, 0, 0);
        MakeComboTouchFriendly(sColTarget);
    }
    for (int i = 0; i < 16; i++)
    {
        // 色块：owner-draw 按钮，在 WM_DRAWITEM 里刷颜色
        sPal[i] = SetCtl(L"BUTTON", L"", BS_OWNERDRAW | WS_BORDER,
                         CX + 192 + i * 26, 184, 24, 24, ID_PAL_BASE + i);
    }
    SetBtn(L"恢复默认色", CX + 16, 224, 110, 30, ID_COL_RESET);
    SetBtn(L"全部恢复", CX + 134, 224, 100, 30, ID_COL_RESET_ALL);

    // ---- 组 4：其他（一次性倒计时 / 考试密码 / 课表开关）----
    gSubPage = 4;
    SetCtl(L"STATIC", L"其他", SS_LEFT, CX + 16, 112, 240, 26, -1);

    SetCtl(L"STATIC", L"一次性倒计时", SS_LEFT, CX + 16, 152, 96, 22, -1);
    sCdMin = SetEdit(L"15", ES_NUMBER | ES_AUTOHSCROLL, CX + 116, 146, 60, 28, ID_CD_MIN);
    SetCtl(L"STATIC", L"分钟", SS_LEFT, CX + 182, 152, 40, 20, -1);
    sCdLabel = SetEdit(L"倒计时", ES_AUTOHSCROLL, CX + 222, 146, 120, 28, ID_CD_LABEL);
    if (sCdLabel) SendMessageW(sCdLabel, EM_SETLIMITTEXT, 20, 0);
    SetBtn(L"开始", CX + 350, 144, 80, 30, ID_CD_START);

    SetCtl(L"STATIC", L"考试模式密码", SS_LEFT, CX + 16, 198, 96, 22, -1);
    sExamPwdEdit = SetEdit(L"", ES_PASSWORD | ES_NUMBER | ES_AUTOHSCROLL,
                           CX + 120, 192, 150, 28, ID_SET_EXAM_PWD);
    if (sExamPwdEdit) SendMessageW(sExamPwdEdit, EM_SETLIMITTEXT, 15, 0);
    SetBtn(L"保存密码", CX + 282, 190, 96, 30, ID_SET_EXAM_PWD_SAVE);
    SetCtl(L"STATIC", L"默认 426426；改完点保存，下次进设置就用新密码。", SS_LEFT, CX + 16, 228, 620, 22, -1);

    sSchedPop = SetCheck(L"下课后自动弹课表（关掉＝只有点小岛才看）", CX + 16, 258, 520, 26, ID_SET_SCHED_POP);

    // ---- 组 5：课表（2026-11-21，用户可自己填科目 / 增删改作息表）----
    gSubPage = 5;
    SetCtl(L"STATIC", L"课表", SS_LEFT, CX + 16, 112, 240, 26, -1);
    SetCtl(L"STATIC", L"课表:", SS_LEFT, CX + 16, 146, 40, 22, -1);
    sCourseCombo = SetCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                          CX + 60, 142, 150, 160, ID_COURSE_COMBO);
    MakeComboTouchFriendly(sCourseCombo);
    SetBtn(L"新建", CX + 218, 142, 60, 28, ID_COURSE_NEW);
    SetBtn(L"删除", CX + 282, 142, 60, 28, ID_COURSE_DEL);
    SetBtn(L"改名", CX + 346, 142, 60, 28, ID_COURSE_RENAME);

    SetCtl(L"STATIC", L"作息:", SS_LEFT, CX + 400, 146, 40, 22, -1);
    sSchedCombo = SetCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                         CX + 444, 142, 150, 160, ID_SCHED_COMBO);
    MakeComboTouchFriendly(sSchedCombo);
    // 作息操作按钮放第二行（第一行右侧空间不够，原来排到窗口外被裁掉了）
    SetBtn(L"＋作息",   CX + 400, 178, 80, 28, ID_SCHED_NEW);
    SetBtn(L"删除作息", CX + 486, 178, 88, 28, ID_SCHED_DEL);
    SetBtn(L"改名",     CX + 580, 178, 60, 28, ID_SCHED_RENAME);
    SetBtn(L"恢复内置", CX + 646, 178, 96, 28, ID_SCHED_RESTORE);

    sSaveBtn = SetBtn(L"保存课表", CX + 16, 178, 100, 28, ID_COURSE_SAVE);
    SetBtn(L"恢复默认课表", CX + 124, 178, 120, 28, ID_COURSE_RESET);
    SetBtn(L"导入 Excel…", CX + 252, 178, 112, 28, ID_COURSE_IMPORT);   // 2026-11-29：模板导入
    g_courseHint = SetCtl(L"STATIC", L"", SS_LEFT, CX + 270, 114, 260, 22, -1);   // 挪到"课表"标题行，别再压在按钮上

    // 表头
    static const wchar_t* days[5] = { L"周一", L"周二", L"周三", L"周四", L"周五" };
    for (int d = 0; d < 5; d++)
        SetCtl(L"STATIC", days[d], SS_CENTER, CX + 110 + d * 132, 210, 120, 22, -1);
    SetCtl(L"STATIC", L"节次", SS_LEFT, CX + 16, 210, 88, 22, -1);

    // 课表格子：22 行全建好，按当前作息节数显示/隐藏（换作息不再残留空行）。EDIT 上限 30 字。
    for (int r = 0; r < MAX_SLOTS; r++)
    {
        sRowLab[r] = SetCtl(L"STATIC", SlotName(r), SS_LEFT, CX + 16, 236 + r * 26, 88, 24, -1);
        for (int d = 0; d < 5; d++)
        {
            sCell[d][r] = SetEdit(L"", ES_AUTOHSCROLL, CX + 110 + d * 132, 234 + r * 26, 120, 24,
                                  ID_CELL_BASE + r * 5 + d);
            if (sCell[d][r]) SendMessageW(sCell[d][r], EM_SETLIMITTEXT, 30, 0);
        }
    }

    gSubPage = 0;
    ApplySubPage(0);
    ApplyCourseRows();
    RefreshCourseUI();     // 填下拉 + 回填格子

    // ---------- 页 3：主题 ----------
    gSetPage = 3;
    SetCtl(L"STATIC", L"主题", SS_LEFT, CX, 18, 320, 24, -1);
    // 2026-11-14：原来这里放的是「浅色 / 深色」，有天空背景之后改成「底板模式」：
    //   天气模式 = 现在这套（底板跟着日出日落/天气走）
    //   纯色模式 = 老深色主题那块底色（深灰），不做任何背景渲染
    sSkyMode[0] = SetRadio(L"天气模式", CX, 56, 120, 26, ID_SKY_MODE_SKY, true);
    sSkyMode[1] = SetRadio(L"纯色模式", CX + 130, 56, 120, 26, ID_SKY_MODE_SOLID);
    sHoliday    = SetCheck(L"特殊节日提醒", CX, 94, 240, 26, ID_TRAY_HOLIDAY);

    SetCtl(L"STATIC", L"天空亮度", SS_LEFT, CX, 138, 70, 20, -1);
    sSkyBr    = SetSlider(CX + 78, 130, 240, 30, -1);
    sSkyBrPct = SetCtl(L"STATIC", L"0%", SS_LEFT, CX + 324, 138, 44, 20, -1);

    SetCtl(L"STATIC", L"天空动画", SS_LEFT, CX, 174, 70, 20, -1);
    sSkyRe = SetRadio(L"每次重播一遍", CX + 78, 170, 130, 24, ID_SET_SKY_ANIM_RE, true);
    sSkyGo = SetRadio(L"直接接着变",   CX + 212, 170, 130, 24, ID_SET_SKY_ANIM_GO);

    SetCtl(L"STATIC", L"动画速度", SS_LEFT, CX, 208, 70, 20, -1);
    sAnimSpd    = SetSlider(CX + 78, 200, 240, 30, ID_ANIM_SPD);
    sAnimSpdPct = SetCtl(L"STATIC", L"1.0x", SS_LEFT, CX + 324, 208, 44, 20, -1);

    // 2026-11-25（C）：页面切换方式（翻页渐隐 / 直接切换），用户自选
    SetCtl(L"STATIC", L"页面切换", SS_LEFT, CX, 242, 70, 20, -1);
    sPageFlip[0] = SetRadio(L"翻页渐隐", CX + 78, 238, 120, 24, ID_PAGE_FLIP, true);
    sPageFlip[1] = SetRadio(L"直接切换", CX + 212, 238, 120, 24, ID_PAGE_DIRECT);

    // 2026-12-05：秒针动画（滚动 / 跳秒）—— 全局
    SetCtl(L"STATIC", L"秒针动画", SS_LEFT, CX, 276, 70, 20, -1);
    sSecRoll  = SetRadio(L"滚动", CX + 78, 272, 100, 24, ID_SEC_ROLL, true);
    sSecJumpR = SetRadio(L"跳秒", CX + 190, 272, 100, 24, ID_SEC_JUMP);
    if (sAnimSpd)
    {
        SendMessageW(sAnimSpd, TBM_SETRANGE, TRUE, MAKELPARAM(50, 200));
        SendMessageW(sAnimSpd, TBM_SETPOS,   TRUE, (LPARAM)(int)(g_animSpeed * 100.0f + 0.5f));
    }

    // ---------- 页 4：迷你岛 ----------
    gSetPage = 4;
    SetCtl(L"STATIC", L"迷你岛", SS_LEFT, CX, 18, 320, 24, -1);
    sMini = SetCheck(L"显示迷你岛（顶边时间）", CX, 56, 360, 26, ID_MINI_SHOW);
    SetCtl(L"STATIC", L"静止后透明度", SS_LEFT, CX, 100, 90, 20, -1);
    sNotchA    = SetSlider(CX + 98, 92, 240, 30, -1);
    sNotchAPct = SetCtl(L"STATIC", L"0%", SS_LEFT, CX + 344, 100, 44, 20, -1);

    // ---------- 页 5：更多 ----------
    // 2026-11-23 用户：只保留 下次提醒时间/开机自启动/关闭/调试HUD/清理旧版残留，
    // 单项测试删掉，测试中心直接嵌在本页下半部分（跟自定义页同款胶囊子标签），不再是独立窗口。
    gSetPage = 5;
    SetCtl(L"STATIC", L"更多", SS_LEFT, CX, 18, 320, 24, -1);
    SetBtn(L"下次提醒时间", CX, 52, 180, 32, ID_TRAY_NEXT);
    SetBtn(L"开机自启动",   CX + 196, 52, 180, 32, ID_TRAY_AUTOSTART);
    SetBtn(L"关闭",         CX, 92, 180, 32, ID_SET_CLOSE);

    // 调试 HUD + 清理旧版残留（各占一行，别互相盖住）
    sHud = SetCheck(L"调试 HUD（岛下方显示状态，仅排查问题时用）", CX, 130, 736, 26, ID_SET_HUD);
    SetBtn(L"清理旧版残留", CX, 162, 160, 28, ID_CLEAN_OLD);
    sCleanInfo = SetCtl(L"STATIC", L"", SS_LEFT, CX + 176, 166, 560, 24, -1);

    // ---- 测试中心（内嵌）：6 个分类胶囊 + 每类的按钮网格 ----
    SetCtl(L"STATIC", L"测试中心（点一个看一个）", SS_LEFT, CX, 200, 260, 24, -1);
    SetBtn(L"结束测试", CX + 270, 196, 120, 28, ID_TC_END);   // 一键回正常状态（2026-11-25 用户要求）
    for (int c = 0; c < TC_CAT_COUNT; c++)
    {
        sTcCat[c] = SetBtn(TC_CATS[c], CX + c * 122, 228, 116, 28, ID_TC_CAT + c);
        SetPropW(sTcCat[c], L"tcsub", (HANDLE)1);      // 用自定义页那种胶囊自绘
    }
    // 测试按钮由 TcApplyCat() 按当前分类动态建（全部建好再显隐会叠一起，见该函数注释）

    // 滑块的量程（注意：这几行是**循环外**的独立语句，缩进别写成循环体里）
    for (int i = 0; i < 3; i++)
        if (sVol[i]) SendMessageW(sVol[i], TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    if (sTryPos) SendMessageW(sTryPos, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    if (sSkyBr)  SendMessageW(sSkyBr,  TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    if (sNotchA) SendMessageW(sNotchA, TBM_SETRANGE, TRUE, MAKELPARAM(5, 100));
    for (int i2 = 0; i2 < 11; i2++)
    {
        if (sBellUpVol[i2]) SendMessageW(sBellUpVol[i2], TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        if (sBellDnVol[i2]) SendMessageW(sBellDnVol[i2], TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    }

    // 时间段下拉：把当前作息的名字填进去，默认选第一段
    RefreshPeriodCombo();
    MakeComboTouchFriendly(sPerCombo);
    ScrollCollect();          // 记下自定义页控件的原始位置，供滚动用
    InstallScrollDrag();      // 给 STATIC 装触摸拖动（子类化）

    RunSelfCheck();
    PageApply(0);
    SetSyncControls();
    FillPeriodTimes();
    RefreshShotList();
    SetTimer(stw, 1, 1000, NULL);      // 状态栏每秒刷新
    ShowWindow(stw, SW_SHOW);
    UpdateWindow(stw);
    // 测试中心分类显隐必须等窗口 Show 之后再设 —— 创建期 ShowWindow(HIDE) 对子控件不生效，
    // 会所有分类的按钮叠一起（实测：岛形态页却显示其它状态的按钮）。
    TcApplyCat(0);
    SetForegroundWindow(stw);
}

void ShowTrayMenu(HWND hWnd)
{
    HMENU hMenu = CreatePopupMenu();
    // 原先这些二级菜单项整个搬进了图形设置窗口（我要求"像应用那样有窗口画面"）
    // 托盘只留"打开设置"和"退出"两项
    AppendMenu(hMenu, MF_STRING, ID_TRAY_SETTINGS, L"设置…");
    AppendMenu(hMenu, MF_SEPARATOR, 0, NULL);
    // 2026-11-29：考试模式下退出也要密码（原来这里两下就把程序关了，比密码闸门还快）
    AppendMenu(hMenu, MF_STRING, ID_TRAY_EXIT, g_examOn ? L"退出（需密码）" : L"退出");
    SetForegroundWindow(hWnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, ii.x, ii.y, 0, hWnd, NULL);
    DestroyMenu(hMenu);
}

void ShowMessageIsland(const wchar_t* text, int extraW, const wchar_t* small, bool sched)
{
    if (g_examOn) return;           // 考试模式：消息岛一律不许弹
    SideMergeCancel();
    // 2026-11-29：占用主位的副岛先收掉（不然它会被画在新岛上面，像个多出来的钟）
    if (SideAnim_Occupying())
    {
        int occK = SideAnim_OccupiedKind();
        if (occK != SA_NONE) SideHide(occK);
        g_docked = false;
    }
    // 2026-11-13：schedMode 改成由调用方传进来。
    // 原来只有 ShowScheduleIsland 里 `schedMode = true`，**没有任何一处置回 false** ——
    // 注释写着"ShowMessageIsland 里会重置"，其实根本没写。
    // 后果：弹过一次课表岛之后，后面所有消息岛（上课了/下课了/隐私提示）全变成靠左排版。
    schedMode = sched;
    KillTimer(hMain,1); KillTimer(hMain,2); KillTimer(hMain,3); KillTimer(hMain,4);
    // 2026-11-12 我要求：点迷你岛时"像迷你岛弹成大岛"那样平滑长大，不要先收掉再弹出来。
    // 所以这里不再 HideMiniIsland()，而是记下 fromMini，后面走 MODE_TO_BIG。
    // 2026-11-20（E1）：**小岛也得算进来** —— 原来只认 NOTCH（迷你岛），
    // 于是点击课间倒计时小岛时走了"从零弹出"那条路：小岛先消失、再从迷你岛的默认位置长出来。
    // 用户原话："我想要的是直接按照小岛的位置变大就行了。"
    bool fromMini = (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD ||
                     islandMode == MODE_MINI_IN  || islandMode == MODE_MINI_HOLD);
    hh = true;
    wcscpy_s(gg, text);
    if (small) wcscpy_s(infoCustom, small); else infoCustom[0] = 0;
    vv = 0.0f; hintVisible = false; ww = 0;
    skyAlarm = false;                      // 消息类一律不套天空（我只允许上课/下课/倒计时三处）
    if (extraW <= 0) privKind = 0;         // 普通消息：把左边的图标位让出来
    // ⚠️ 大岛永远是"普通圆角"。sf 是迷你岛的吸顶形状因子（1=上两角收成直角），
    // 迷你岛状态退出后会留着 1 —— 不清掉的话，紧接着弹出来的大岛**上两角是直角**，
    // 看着就是"上半截和迷你岛一样，没有圆角"。
    sf = 0.0f; sf0 = 0.0f; sf1 = 0.0f;
    // extraW：左边要放图标时多留出来的宽度（隐私提示用），普通消息传 0
    FitBigWidth(NULL, gg, NULL, extraW);
    L = true;
    // 大岛已经挂在屏幕上了（典型场景：连着点「开机自启动」）→ 只把字换掉，
    // 别再从头弹跳一遍 —— 我明确要求"直接变字体就行了"。
    if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD)
    {
        if (islandMode == MODE_BIG_HOLD) { islandW = bigW; islandX = (B - islandW) / 2; islandY = ISLAND_FINAL_Y; }
        hideAtMs = NowMs() + DISPLAY_DURATION_MS;      // 换字之后重新计 5 秒
        UpdateIslandDisplay(hMain, 1.0f, 255);
        return;
    }
    if (fromMini)
    {
        // 从迷你岛"当前尺寸"接着长，接缝处不跳变
        ae = islandW; an = islandH; ao = islandY;
        gw = bigW; gh = ISLAND_HEIGHT; gy = ISLAND_FINAL_Y; gJ = MODE_BIG_HOLD;
        animStep = 0; P = 0; oo = 0;
        vv0 = 1.0f; vt = 0.0f; vv = 1.0f;
        skyT0 = NowMs(); skyClear = false;
        islandMode = MODE_TO_BIG;
    }
    else
    {
        animStep = 0; P = 0;
        skyT0 = NowMs();                 // 天空动画从这里开始演"日出 → 现在"
        skyClear = false;                // 消息岛是"从无到有"，没有夜色要收
        islandMode = MODE_BIG_IN;
    }

    PrepareBackdropBeforeShow();
    R = NowMs(); // 交主循环 60fps 调度
}

// ===== 课表岛（2026-11-12）=====
// 点迷你岛 / 刚下课 时调用：查"下节课"的科目，用两行 + 靠左的排版弹出来
void ShowScheduleIsland()
{
    gTabsWant = true;
    int nh = 0, nm = 0, np = -1;
#ifdef P2_TEST
    nh = 21; nm = 5; np = 0;                  // 测试用：假装下一节是 21:05
    bool gotNext = true;
#else
    bool gotNext = NextClassStart(&nh, &nm, &np, true);   // 课表：忽略响铃勾选
#endif
    if (gotNext)
    {
        SYSTEMTIME st; GetLocalTime(&st);
        int wd = st.wDayOfWeek;             // 0=周日
        if (wd == 0) wd = 7;
        const wchar_t* sub = SchedSubject(wd, np);   // np 0 基，直接查
        wchar_t big[64];
        if (sub) swprintf_s(big, L"%s", sub);
        else if (np >= 0 && np < (int)(sizeof(ffA)/sizeof(ffA[0])))
                 swprintf_s(big, L"%s  %02d:%02d", SlotName(np), nh, nm);
        else     swprintf_s(big, L"%02d:%02d", nh, nm);
        // P2：如果「下课了」还挂在屏幕上，就**原地换字**——
        // 底板、尺寸、圆角、天空一律不动，只把大字交叉渐变过去。
        // 宽度不够（课表比"下课了/时间"更宽）才退回 ShowMessageIsland 走放大动画。
        if (!g_examOn && islandMode == MODE_BIG_HOLD && !ply && bigH == ISLAND_HEIGHT && !holidayPending)
        {
            // 只**量**宽度，不碰 bigW/画布 —— 之前借 FitBigWidth 会顺手改画布，岛会横跳 4px
            int needW = 0;
            {
                HDC dc = GetDC(NULL);
                HGDIOBJ oldF = SelectObject(dc, GetCachedFont((int)(ISLAND_HEIGHT * 0.62), true));
                SIZE s1 = { 0, 0 }, s2 = { 0, 0 };
                GetTextExtentPoint32W(dc, big, (int)wcslen(big), &s1);
                SelectObject(dc, GetCachedFont((int)(ISLAND_HEIGHT * 0.20), false));
                const wchar_t* lb2 = L"下节课是";
                GetTextExtentPoint32W(dc, lb2, (int)wcslen(lb2), &s2);
                SelectObject(dc, oldF);
                ReleaseDC(NULL, dc);
                needW = (s1.cx > s2.cx ? s1.cx : s2.cx) + 120;
                int lo2 = B * 22 / 100, hi2 = B * 92 / 100;
                if (needW < lo2) needW = lo2;
                if (needW > hi2) needW = hi2;
            }
            if (needW <= islandW + 2)
            {
                if (hh) wcscpy_s(g_prevBig, gg);            // 旧大字是消息
                else                                              // 旧大字是时间
                {
                    SYSTEMTIME st; GetLocalTime(&st);
                    swprintf_s(g_prevBig, L"%02d:%02d", st.wHour, st.wMinute);
                }
                wcscpy_s(gg, big);
                wcscpy_s(infoCustom, L"下节课是");
                schedMode = true;
                hh = true;
                g_swapT0 = NowMs();
                g_rollUntil = NowMs() + 320;                 // 借用时间滚动那条 16ms 重绘定时器
                SetTimer(hMain, 79, 16, NULL);
                hideAtMs = NowMs() + DISPLAY_DURATION_MS;    // 换字后重新给满 5 秒
                UpdateIslandDisplay(hMain, 1.0f, 255);
                return;
            }
        }
        ShowMessageIsland(big, 0, L"下节课是", true);
        // 靠左排版由 ShowMessageIsland 的 sched 参数负责（以前在这里补一句 schedMode=true，
        // 但因为没人置回 false，弹过一次就永远靠左了）
        UpdateIslandDisplay(hMain, 1.0f, 255);
    }
    else
    {
        ShowMessageIsland(L"今天没课了", 0, L"接下来");
    }
}

// ===== 麦克风 / 摄像头被占用 → 弹岛提示（2026-10-13 加）=====
// 数据源是 Windows 自己那份"隐私设备使用记录"（就是系统托盘里"摄像头正在使用"
// 那个小图标的同一份数据）：
//   HKCU\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore
//        \<microphone|webcam>\<NonPackaged|Packaged>\<应用>
//            LastUsedTimeStart / LastUsedTimeStop   （FILETIME）
// 判据：start != 0 且 stop == 0 → 正在占用。
// ⚠️ 这个键是系统管的，**只读，绝不往里写**。
static ULONGLONG ReadTimeVal(HKEY k, const wchar_t* name)
{
    BYTE buf[16] = {0};
    DWORD sz = sizeof(buf), type = 0;
    if (RegQueryValueExW(k, name, NULL, &type, buf, &sz) != ERROR_SUCCESS) return 0;
    if (type == REG_BINARY && sz >= 8) { ULONGLONG v = 0; memcpy(&v, buf, 8); return v; }
    if (type == REG_DWORD  && sz >= 4) { DWORD v = 0;    memcpy(&v, buf, 4); return v; }
    return 0;
}

bool PrivacyDeviceInUse(const wchar_t* dev)
{
    const wchar_t* CATS[2] = { L"NonPackaged", L"Packaged" };
    FILETIME ftNow; GetSystemTimeAsFileTime(&ftNow);
    ULONGLONG now = 0; memcpy(&now, &ftNow, 8);
    const ULONGLONG FRESH = 12ULL * 3600ULL * 10000000ULL;      // 只认 12 小时内的起点
    for (int c = 0; c < 2; c++)
    {
        wchar_t path[512];
        swprintf_s(path, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager"
                         L"\\ConsentStore\\%ls\\%ls", dev, CATS[c]);
        HKEY hk;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &hk) != ERROR_SUCCESS) continue;
        DWORD sub = 0;
        RegQueryInfoKeyW(hk, NULL, NULL, NULL, &sub, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
        bool hit = false;
        for (DWORD i = 0; i < sub && !hit; i++)
        {
            wchar_t name[512]; DWORD cch = 512;
            if (RegEnumKeyExW(hk, i, name, &cch, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) continue;
            HKEY sk;
            if (RegOpenKeyExW(hk, name, 0, KEY_READ, &sk) != ERROR_SUCCESS) continue;
            ULONGLONG st = ReadTimeVal(sk, L"LastUsedTimeStart");
            ULONGLONG sp = ReadTimeVal(sk, L"LastUsedTimeStop");
            RegCloseKey(sk);
            // start 非 0 且 stop 是 0 → 正在用。
            // 再加一条"起点得够近"：程序崩掉会把 stop 永远留在 0，
            // 这种历史残留不该开机就报警。
            if (st != 0 && sp == 0 && st <= now && now - st <= FRESH) hit = true;
        }
        RegCloseKey(hk);
        if (hit) return true;
    }
    return false;
}

// 弹出这条提示。privKind 必须先设好 —— ShowMessageIsland 按它决定左边要多留多宽。
void ShowPrivacyIsland(int kind)
{
    privKind = kind;
    const wchar_t* txt = (kind == 3) ? L"麦克风、摄像头被使用中"
                       : (kind == 2) ? L"摄像头被使用中"
                                     : L"麦克风被使用中";
    int extra = PRIV_PAD_L + PRIV_ICON_W + PRIV_GAP;
    if (kind == 3) extra += PRIV_ICON_W + 10;         // 两个图标并排，再多留一个
    ShowMessageIsland(txt, extra);
}

// 每秒看一眼：谁"从不使用变成正在使用"就弹一次；岛正忙就先挂起来，等空出来再弹。
void PrivacyTick()
{
    static int  lastMic = 0, lastCam = 0;
    static bool inited = false;
    int mic = PrivacyDeviceInUse(L"microphone") ? 1 : 0;
    int cam = PrivacyDeviceInUse(L"webcam")     ? 1 : 0;
    if (!inited) { inited = true; lastMic = mic; lastCam = cam; return; }   // 开机第一次只记状态
    int want = (mic && cam) ? 3 : (mic ? 1 : (cam ? 2 : 0));
    bool changed = (mic != lastMic) || (cam != lastCam);
    lastMic = mic; lastCam = cam;
    if (!want) return;                              // 都松开了：岛上那条自己会收回，不用管
    if (!changed && want == privKind) return;       // 没变化也没换设备 → 别重复弹
    if (islandMode == MODE_IDLE || islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD) { privWait = false; ShowPrivacyIsland(want); }
    else { privWait = true; privWant = want; }      // 大岛/变身正忙 → 挂起来
}

// ===== 节日彩蛋弹窗：只挂在"今天最后一节课下课"（放学）那一刻 =====
// 我明确要求：不要一开机就弹，也不要"明天就是…"，就在最后一节课下课后弹一次「中秋快乐」。
// 判断"这节课是不是最后一场下课"：今天所有打钩的时段里，再没有比它更晚的下课了。
bool IsLastClassEndOfDay(int curMin)
{
    for (int i = 0; i < pc; i++)
    {
        if (!PeriodEnabled(i)) continue;                 // 没打钩的时段不算
        int h = 0, m = 0;
        if (!GetPeriodTime(i, ALARM_TYPE_CLASS_END, &h, &m)) continue;
        if (h * 60 + m > curMin) return false;           // 后面还有更晚的下课 → 这不是最后一节
    }
    return true;
}

void HolidayEggKey(wchar_t* key, size_t sz)
{
    SYSTEMTIME st; GetLocalTime(&st);
    swprintf_s(key, sz, L"HolidayEggShown_%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
}
// 同一天只弹一次（不管当天启动过几次程序）
bool HolidayEggShownToday()
{
    wchar_t key[64] = {0};
    HolidayEggKey(key, 64);
    HKEY hKey;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    DWORD v = 0, sz = sizeof(v);
    bool shown = (RegQueryValueEx(hKey, key, NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return shown;
}
void MarkHolidayEggShown()
{
    wchar_t key[64] = {0};
    HolidayEggKey(key, 64);
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD v = 1;
        RegSetValueEx(hKey, key, 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegCloseKey(hKey);
    }
}

void LoadNotchCfg()
{
    HKEY hKey;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        DWORD v = 1, sz = sizeof(v);      // 默认 1 = 冬季作息
        if (RegQueryValueEx(hKey, L"NotchShow", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) ns = (v != 0);
        RegCloseKey(hKey);
    }
}
void SaveHolidayCfg()
{
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD v = holidayEnabled ? 1 : 0;
        RegSetValueEx(hKey, L"HolidaySkin", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegCloseKey(hKey);
    }
}
void SaveNotchCfg()
{
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD v = ns ? 1 : 0;
        RegSetValueEx(hKey, L"NotchShow", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegCloseKey(hKey);
    }
}

// ===== 迷你岛（贴屏幕顶边的"刘海"小时钟，1.1.13 加）=====
// 它接手了以前"常驻小岛显示时间"的活；小岛现在只管课间倒计时。
// 触控环境（希沃白板）也走同一套：长按 = 收起，托盘二级菜单里可开关。
void ShowNotch()
{
#ifdef B3_LOG
    { FILE* f = fopen("D:/aab/b3.log", "a"); if (f) { fprintf(f, "ShowNotch in mode=%d\n", islandMode); fclose(f); } }
#endif
    if (!ns) return;
    // 2026-11-29：停靠中下滑会弹出真刘海，正好叠在停靠的副岛上（两个钟）→ 先解开停靠
    if (SideAnim_Occupying()) { SideHide(SideAnim_OccupiedKind()); g_docked = false; }
    if (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD)
    {
        int t0 = SideTimeSlot();
        if (t0 >= 0) SideAnim_HideSlot(t0);   // 迷你岛自己就是钟，旁边不能再挂一个
        return;
    }
    if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD || islandMode == MODE_BIG_OUT || islandMode == MODE_TO_MINI || islandMode == MODE_TO_BIG || islandMode == MODE_HOLIDAY) return;   // 大岛/变身优先，不抢
    if (islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD)                      // 小岛（倒计时）正显示 → 直接变身成迷你岛，不先收再弹
    {
        if (SideMergeToNotch(600))
        {
            islandMode = MODE_MINI_OUT; P = 0; R = NowMs();    // 倒计时向上收，实时时间滑进迷你岛位
            return;
        }
        pp = false;                                // 迷你岛只显示时间，绝不去显示倒计时
        hh = false;                                // 同上：常驻岛不是消息，别把时间吞了
        nt = false; ae = islandW; an = islandH; ao = islandY;
        gw = sp ? SUPER_WIDTH : NOTCH_WIDTH;
        gh = sp ? SUPER_HEIGHT : NOTCH_HEIGHT;
        gy = sp ? SUPER_Y : NOTCH_Y;
        gJ = 12;
        bigH = ISLAND_HEIGHT; bigW = gw; ComputeCanvasSize();
        oo = 0; vv0 = 1.0f; vt = 1.0f; sf0 = sf; sf1 = 0.0f;   // 两端都是圆角，形状不用变
        islandMode = MODE_TO_MINI;
        PrepareBackdropBeforeShow();
        R = NowMs();
        return;
    }
    pp = false;                                // 迷你岛只显示时间，绝不去显示倒计时
    hh = false;                                // 同上：常驻岛不是消息，别把时间吞了
    if (SideMergeToNotch(600)) return;   // 空屏但还挂着实时时间副岛 → 让它滑进迷你岛位
    nt = true; nv = 255; na = NowMs();
    islandW = sp ? SUPER_WIDTH : NOTCH_WIDTH;
    islandH = sp ? SUPER_HEIGHT : NOTCH_HEIGHT;
    islandY = sp ? SUPER_Y : NOTCH_Y;
    islandX = (B - islandW) / 2;
    animStep = 0; vv = 1.0f; ai = -1;
    // 必须把 g / bigH 也拉回迷你岛那一档并重算画布 ——
    // 否则从 AI 岛（g=640）过来时画布还是 656 宽，迷你岛窗口会有 500 多像素的空区（回归过）
    bigH = ISLAND_HEIGHT; bigW = islandW; ComputeCanvasSize();
    islandMode = MODE_NOTCH_IN;                                   // 从屏幕边缘上方"落"下来
    if (sp) SetTimer(hMain, 42, 100, NULL); else KillTimer(hMain, 42);
    PrepareBackdropBeforeShow();
    R = NowMs();
}
void HideNotch()
{
    if (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD) { islandMode = MODE_NOTCH_OUT; P = 0; R = NowMs(); }
}
// 2026-12-05：超级岛 ↔ 迷你岛（双击切换）。只在常驻形态下成立；播放器/考试模式不切。
void ToggleSuperForm()
{
    if (g_examOn) return;
    if (ply || (islandMode == MODE_BIG_HOLD && bigH == PLAYER_H)) return;
    if (!(islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD)) return;

    ae = islandW; an = islandH; ao = islandY;
    spMix0 = spMix;
    sp = !sp;
    spMixT = sp ? 1.0f : 0.0f;
    if (sp) { gw = SUPER_WIDTH;  gh = SUPER_HEIGHT; gy = SUPER_Y; }
    else    { gw = NOTCH_WIDTH;  gh = NOTCH_HEIGHT; gy = NOTCH_Y; }
    gJ = MODE_NOTCH_HOLD;
    oo = 0; vv0 = 1.0f; vt = 1.0f; sf0 = 0.0f; sf1 = 0.0f;
    islandMode = sp ? MODE_TO_BIG : MODE_TO_MINI;
    na = NowMs(); nv = 255;
    if (sp) SetTimer(hMain, 42, 100, NULL); else KillTimer(hMain, 42);
    PrepareBackdropBeforeShow();
    R = NowMs();
}
// 迷你岛常驻期间的心跳：到秒就重绘（分钟跳变），静止够久就把整块降成半透明
// 外部音乐检测：有歌就开始显示播放器岛，停了就收回。
// 只在"没在放《回家》"时管，免得和放学那段抢。
void NotchHoldTick()
{
    hh = false;          // 兜底：迷你岛只显示时间
    int nowSec = (int)(NowMs() / 1000);
#ifdef PERF_LOG
    bool minTick = (nowSec != ai);
#endif
    if (nowSec != ai) { ai = nowSec; }
    int dimA = 255 * notchA / 100;                       // 我可调（设置里那条"静止后透明度"）
    // 考试模式：除了时间走字，别的什么都不许变 —— 不做"变淡"
    int target = g_examOn ? 255 : ((NowMs() - na > NOTCH_DIM_MS) ? dimA : 255);
    if (nv != target)
    {
        int d = target - nv, step = 10;
        if (d > step) nv += step;
        else if (d < -step) nv -= step;
        else nv = target;
    }
    // ===== 自愈（2026-10-13 加）=====
    // 迷你岛是这个程序的"常驻形态"，一挂就是几个小时。它是置顶分层窗口，时间长了有三种翻车法：
    //   ① 后面又冒出别的置顶窗口（全屏视频、白板的置顶工具条、任务管理器"置于顶层"）把它压住；
    //   ② 系统省电/切分辨率/远程桌面上来之后，窗口内容被丢掉；
    //   ③ 窗口本身被谁 ShowWindow(SW_HIDE) 了。
    // 原来只在"秒数变了"的时候重画，一旦被压住/丢掉就永远回不来 —— 我报的"开着开着迷你岛没了"就是它。
    // 现在每秒：确认还显示着 → 确认还在最上层（**只在真被盖住时才动手**）→ 重画一帧。
    // ⚠️ 不能每秒无条件 SetWindowPos(HWND_TOPMOST)：那会一直把别的置顶窗口往下压，
    //    实测会把同机的设置窗口都顶不下去（踩过）。只在被盖住时才重新顶。
    if (!IsWindowVisible(hMain)) ShowWindow(hMain, SW_SHOWNOACTIVATE);
    POINT c = { islandX + islandW / 2, islandY + islandH / 2 };              // 岛正中心（屏幕坐标）
    if (WindowFromPoint(c) != hMain)
        SetWindowPos(hMain, HWND_TOPMOST, cnv, 0, cw, ch, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
#ifdef PERF_LOG
    LONGLONG _pfNotch = PerfUs();
#endif
    UpdateIslandDisplay(hMain, 1.0f, 255);
#ifdef PERF_LOG
    PerfLogW("notch", PerfUs() - _pfNotch, minTick ? "minute" : "tick");
#endif
}

// 定时触发唯一入口：两条触发链都走这里，本分钟只放行一次。
// 以前各判各的，谁后到谁就再弹一次 —— 那个"弹一次又弹一次"的 fuck bug 就是它
// 当前这一分钟对应第几节课（按 type 查该节的上课/下课时间）；找不到返回 -1
static int CurBellPeriod(AlarmType type)
{
    SYSTEMTIME st; GetLocalTime(&st);
    int cur = st.wHour * 60 + st.wMinute;
    for (int i = 0; i < pc; i++)
    {
        int hh = 0, mm = 0;
        if (!GetPeriodTime(i, type, &hh, &mm)) continue;
        if (hh * 60 + mm == cur) return i;
    }
    return -1;
}

// 到点这一下到底响不响：总开关 → 该节课的对应铃开关
static int BellVolume(AlarmType type, int period)
{
    if (!fuck) return -1;
    // P3：以前"定位不到这一节"就退回全局音量 —— 那等于绕过勾选框。
    // 现在：优先用闹钟自带的那一节；实在没有才按时间反查；都对不上就**不响**。
    int i = (period >= 0 && period < 11) ? period : CurBellPeriod(type);
#ifdef P0_LOG
    {
        SYSTEMTIME st0; GetLocalTime(&st0);
        FILE* f = fopen("D:/aab/p0.log", "a");
        if (f) { fprintf(f, "[bell] %02d:%02d type=%d period=%d use=%d bellDn=%d bellUp=%d", st0.wHour, st0.wMinute, (int)type, period, i, (i >= 0 && i < 11) ? (bellDn[i] ? 1 : 0) : -1, (i >= 0 && i < 11) ? (bellUp[i] ? 1 : 0) : -1); fputc(10, f); fclose(f); }
    }
#endif
    if (i < 0 || i >= 11) return -1;      // 定位不到就不响（不再回退全局音量）
    bool on = (type == ALARM_TYPE_CLASS_START) ? bellUp[i] : bellDn[i];
    if (!on) return -1;
    return (type == ALARM_TYPE_CLASS_START) ? bellUpVol[i] : bellDnVol[i];
}

void TriggerAlarmByTimer(AlarmType type, int period)
{
    if (gSelfTest) return;      // 自检跑着的时候别让真实闹钟插进来（会把播放器那步顶掉）
    SYSTEMTIME st; GetLocalTime(&st);
    int curMin = st.wHour * 60 + st.wMinute;
    if (N == curMin) return;      // 本分钟已经弹过了，吞掉
    N = curMin;
    // 2026-10-13 我改回去了：放学（今天最后一节课下课）**照常敲下课铃**，
    // 《回家》挪到固定 19:30 单独播（见 case 10 里的 BGM_HOUR/BGM_MIN）。
    int bv = BellVolume(type, period);
    if (bv > 0)
        AudioPlayAsyncVol(type, bv);    // 后台放音：别让 MCI 的启动耗时挡住岛的动画
    // bv<=0：这一节这个铃关掉了（或音量 0），画面照常弹
    // 2026-11-28（用户新功能）：弹窗开关 —— 上课/下课总开关 + 每节课的"弹上下课弹窗"。
    // 只影响弹岛；铃已经在上面响过了。
    int pe = (period >= 0 && period < 11) ? period : CurBellPeriod(type);
    bool pop = (type == ALARM_TYPE_CLASS_START) ? popUpAll : popDnAll;
    if (!pop) return;
    if (pe >= 0 && pe < 11 && !popOn[pe]) return;
    TriggerAlarm(type);          // 铃关了也照常弹岛（"到点弹岛"是独立开关）
}

void TriggerAlarmManual(AlarmType type);   // 实现在下面

// ===== 立即测试：完整回归 =====
// 点一次「立即测试」，按顺序把全部可自动化的功能跑一遍（约 30 秒）：
//   迷你岛 收/展 两轮 → 下课了 / 上课了 → 课间小岛倒计时 → 静置看变淡
//   → 再弹大岛 → 开 AI 岛（大岛原样下移）→ 三条消息岛堆叠
//   → 关 AI 岛（淡出 + 原岛滑回）→ 播放器 → 收回
// 用 100ms 的定时器推，tsWait 是"这一拍之后还要等多少拍"。
//
// 测不到的（要外部条件）：节日彩蛋（要改注册表）、麦克风/摄像头占用提示（要真有人占用）、
// 设置窗口、AI 真实对话（要联网 + Key）。
static int tsStep = -1;      // -1 = 没在测试
static int tsWait = 0;
// ⚠️ 别用"拍数"算时间：SetTimer(o, 14, 100) 实际并不保证 100ms 一拍（实测快不少），
//    按拍数推会把后面的步骤提前执行 —— 自检里播放器"刚出来就被下一步关掉"就是这么来的。
//    统一改成绝对时间戳。
static LONGLONG tsNext = 0;

static void TsButton(bool running)
{
    if (!stw) return;
    HWND b = GetDlgItem(stw, ID_TRAY_TEST);
    if (!b) return;
    SetWindowTextW(b, running ? L"测试中…" : L"测试中心…");
    EnableWindow(b, running ? FALSE : TRUE);
}

static void SelfTestEnd()
{
    tsStep = -1;
    tsWait = 0;
    gSelfTest = false;
    KillTimer(hMain, 14);
    TsButton(false);
    // 2026-11-21 修"多岛测试完不回收"：测试结束时把所有副岛和展开状态都收掉
    SideAnim_Release();
    SideHide(-1);
}

void SelfTestStart(int which)
{
    // 2026-11-21：点新测试要能打断旧测试（原来 tsStep>=0 直接 return，
    // 导致上一个测试没跑完时点"音乐多岛"没反应）。先干净地收掉旧状态。
    if (tsStep >= 0) { SelfTestEnd(); SideHide(-1); }
    if (which < 0 || which >= TS_COUNT) which = 0;
    tsBegin = tsItems[which].b;
    tsEnd   = tsItems[which].e;
    tsStep  = tsBegin;
    tsWait  = 0;
    gSelfTest = true;
    TsButton(true);
    SetTimer(hMain, 14, 100, NULL);
}

void SelfTestTick()
{
    if (tsStep < 0) return;
    // ⚠️ 先看 tsNext 到没到点，再判结束 —— 否则最后一步刚执行完（比如课表只显示 4 秒），
    //    下一拍 100ms 就冲进 SelfTestEnd()，岛还没看完就被收掉了（2026-11-21 踩过）。
    if (tsNext != 0 && NowMs() < tsNext) return;
    tsNext = 0;
    if (tsStep > tsEnd) { SelfTestEnd(); return; }

    switch (tsStep)
    {
    case 0:  HideNotch();                            tsNext = NowMs() + 14 * 100; break;   // 迷你岛：收
    case 1:  ShowNotch();                            tsNext = NowMs() + 14 * 100; break;   // 迷你岛：展
    case 2:  HideNotch();                            tsNext = NowMs() + 14 * 100; break;   // 再收
    case 3:  ShowNotch();                            tsNext = NowMs() + 14 * 100; break;   // 再展
    case 4:  TriggerAlarmManual(ALARM_TYPE_CLASS_END);   tsNext = NowMs() + 24 * 100; break;  // 大岛：下课了
    case 5:  TriggerAlarmManual(ALARM_TYPE_CLASS_START); tsNext = NowMs() + 24 * 100; break;  // 大岛：上课了
    case 6:  ShowMiniIsland();                       tsNext = NowMs() + 20 * 100; break;   // 课间小岛倒计时
    case 7:  tsNext = NowMs() + 60 * 100; tsStep++; return;                                // 静置 6 秒 → 看变淡
    case 8:  TriggerAlarmManual(ALARM_TYPE_CLASS_END);   tsNext = NowMs() + 24 * 100; break;  // 再弹个大岛（下一步要它下移）
    case 9:  case 10: case 11: case 12: case 13:
        tsNext = NowMs() + 2 * 100; break;           // AI 岛/多岛已删，这几步空转
    case 14:
        // 2026-11-21：原来是手写"定格成播放器、不走变身"——用户报"测试时岛直接变、没有过渡"。
        // 改走 ShowPlayerIsland()：它从当前岛（大岛/小岛倒计时/迷你岛）的尺寸和位置接着长成播放器，
        // islandMode=MODE_TO_BIG 有完整过渡动画，不再是凭空定格 / 从默认位置重弹。
        ShowPlayerIsland();
        tsNext = NowMs() + 68 * 100; break;
    case 15: ClosePlayer();                          tsNext = NowMs() + 6 * 100;  break;   // 收回
    case 16: ShowScheduleIsland();                   tsNext = NowMs() + 40 * 100; break;   // C4：课表
    case 17: AudioPlayAsync(ALARM_TYPE_CLASS_START); tsNext = NowMs() + 20 * 100; break;   // C4：只响铃，不弹岛
    case 18:                                    // F1 多岛（最常用场景）：主岛=倒计时，实时时间变副岛
        g_cdManual = true; wcscpy_s(g_cdLabel, L"多岛测试");   // 强制手动倒计时（非课间也能造出倒计时主岛）
        rr = NowMs() + 5 * 60 * 1000;
        ShowMiniIsland();                       // 主岛 = 倒计时小岛
        // 实时时间副岛：左 + 右各一个（"两边被压缩"，主岛居中显示倒计时）
        SideShow(SIDE_TIME, NULL);              // 副岛 = 实时时间
        SideShow(SIDE_TIME, NULL);              // 副岛 = 实时时间
        tsNext = NowMs() + 30 * 100; break;     // 停 30 秒让用户看
    case 19: SideShow(SIDE_PLAYER, NULL); tsNext = NowMs() + 25 * 100; break;   // （保留）副岛加播放器
    case 20:
        // （保留）副岛展开成独立大岛
        SideAnim_Occupy(1, (B - PLAYER_W) / 2, ISLAND_FINAL_Y, PLAYER_W, PLAYER_H);
        tsNext = NowMs() + 35 * 100; break;
    case 21:
        SideAnim_Release(); tsNext = NowMs() + 10 * 100; break;   // （保留）缩回
    case 22: SideHide(-1); tsNext = NowMs() + 8 * 100; break;     // 全收起
    case 23:                                    // 音乐多岛：只把音乐岛单挂在副岛，不自动展开
        g_cdManual = true; wcscpy_s(g_cdLabel, L"多岛测试");
        rr = NowMs() + 5 * 60 * 1000;
        ShowMiniIsland();                       // 主岛 = 倒计时小岛
        SideShow(SIDE_PLAYER, NULL);            // 副岛 = 音乐封面（用户自己点开看）
        tsNext = NowMs() + 30 * 100; break;
    case 24: SideHide(-1); tsNext = NowMs() + 8 * 100; break;     // 音乐多岛收起
    default: SelfTestEnd(); return;
    }
    tsStep++;
}

// 手动触发（托盘「立即测试」/ Ctrl+Alt+hideAtMs）：绕开"每分钟只放行一次"，并把 N 还回去
void TriggerAlarmManual(AlarmType type)
{
    int keep = N;
    AudioPlayAsync(type);
    TriggerAlarm(type);
    N = keep;
}

void TriggerAlarm(AlarmType type)
{
    if (g_examOn) return;           // 考试模式：铃声照响（在调用方），但岛不弹
    SideMergeCancel();
    // 2026-11-29：停靠中的副岛（占着主位）遇到闹钟 → 先把副岛收了。
    // 否则大岛弹出来时，占用的副岛会被画在大岛左上角，收回时迷你岛又叠在同一个位置 —— 两个钟。
    if (g_docked || SideAnim_Occupying())
    {
        // 只收占用中的那个副岛，别把另一槽的播放器副岛一起收了（音乐还在响、界面没暂停键）
        int occK = SideAnim_OccupiedKind();
        if (occK != SA_NONE) SideHide(occK);
        g_docked = false;
    }
    // 闹钟类一律配天空 —— 包括「立即测试」：它就是"预览真实闹钟长什么样"的入口，
    // 不给的话测试时看到的是纯色底板，和实际弹出来的效果对不上
    //（我 2026-10-16 看冒烟时说"弹到一半动画消失、变成纯黑背景"就是这个）。
    // 不配天空的只有"消息类"（状态信息/下次提醒时间/开机自启动/隐私提示），它们在 ShowMessageIsland 里清掉。
    skyAlarm = true;
    KillTimer(hMain,1); KillTimer(hMain,2); KillTimer(hMain,3); KillTimer(hMain,4);
    animStep=0; P=0;
    hintVisible = false; ww = 0;                     // 收起"长按关闭"提示
    ja = 0; holidayPending = false; holidayStep = 0; ta = 255;   // 清掉上一轮的衔接窗口与"两段式"状态

    // 这一轮是不是"今天最后一节课下课"（放学）。下面两处都要用，先算一次
    bool lastEnd = false;
    if (type == ALARM_TYPE_CLASS_END)
    {
        SYSTEMTIME st; GetLocalTime(&st);
        lastEnd = IsLastClassEndOfDay(st.wHour * 60 + st.wMinute);
    }
    // 播放器还开着（《回家》在放）又来了别的提醒 → 先把它收掉，别跟这一轮的大岛抢画面
    if (ply && !lastEnd) { BgmStop(); ply = false; bgmPause = false; plyPauseAt = 0; }
    // 普通闹钟一律回到标准高度；播放器那个更高的长方形由 ShowPlayerIsland 单独设
    bigH = ISLAND_HEIGHT;

    // 2026-11-13：闹钟弹的是"时间岛"，顶行该显示 AlarmLabel（上课了/下课了），不是别处留下的小标题。
    // infoCustom 是 ShowMessageIsland 的第二个参数（课表岛用它传"下节课是"），
    // 但闹钟这条路以前完全不碰它 —— 于是弹过一次课表岛之后，后面每次「上课了」顶行都还挂着"下节课是"。
    // schedMode 同理（它会带左对齐），一起清。
    infoCustom[0] = 0;
    schedMode = false;

    // 特殊日期（中秋/国庆，含前一天）：正好是放学的时侯，
    // 先照常显示「下课了」+ 时间；等它显示完，再让文字淡出、换上「国庆节快乐」
    // （走 islandMode= MODE_HOLIDAY 两段式，见 AnimTick）—— 所以这里只登记"待会儿要接祝福"，不打断正常下课流程
    if (lastEnd && HolidayToday() && !HolidayEggShownToday())
    {
        MarkHolidayEggShown();
        holidayPending = true;
    }
    // 放学不再放《回家》了：音乐改成固定 19:30 播（case 10 里触发），放学这一下只打铃。
    bool wasMini = (islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD);
    sf0 = 0.0f;                                 // 迷你岛也改圆角了，sf 恒 0（不再有"上两角直角"这套）
    sf1 = 0.0f;
    if (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD) nt = false;        // 迷你岛 → 交给变身接管，形状切回普通圆角
    if (type == ALARM_TYPE_CLASS_END)
    {
        // 下课：倒计时"立刻"开始跑（不管大岛是否还在显示），大岛走完再变身小岛
        LONGLONG tgt = 0;
        if (NextBreakTarget(&tgt)) { pp = true; rr = tgt; bb = true; }
        else                       { pp = false; bb = false; }

        // 2026-11-13 用户要的三段流程：
        //   ① 「下课了」按勾选显示（这段就是当前这段代码，勾选没开根本不会进来）
        //   ② 3 秒后弹课表「下节课是 XXX」—— **每节课都弹，不管这节课勾没勾**
        //   ③ 课表 5 秒后自动收回，回到小岛倒计时
        // 注意第 ② 步不受 g_segOn / PeriodEnabled 影响，只要真下课了就弹。
        // 2026-11-20（V1.3）：**最后一节课不排这个弹窗**。当天已经没课了，
        //   弹出来只能是「今天没课了」；用户明确说放学那下不要弹（手动点小岛才提示）。
        //   另外这里还受「自定义 → 下课后自动弹课表」开关控制（g_schedPop，默认开）。
        int nxH = 0, nxM = 0, nxP = -1;
        // 2026-11-28：再加两道 —— 该节课勾了"弹课程表" + 下课总开关开着
        int sp2 = CurBellPeriod(ALARM_TYPE_CLASS_END);
        bool spOn = (sp2 >= 0 && sp2 < 11) ? schedPopOn[sp2] : false;
        g_schedPopupAt = (g_schedPop && spOn && popDnAll && NextClassStart(&nxH, &nxM, &nxP, true)) ? (NowMs() + 3000) : 0;
    }
    else if (type == ALARM_TYPE_CLASS_START)
    {
        // 上课：课间结束，常驻小岛要收掉 —— 若此刻正显示，交给下面的变身统一接管，避免先缩回再弹出
        pp = false; bb = false;
    }
    ai = -1;
    hh = false;                              // 真闹钟显示时间，不显示上一条消息
    M=type; L=true;
    {   // 大岛宽度随文字自适应：量"事件标签"和"时间"里更宽的那个（节日多量一个后缀的宽度）
        wchar_t lb[32] = {0}, tm[24] = {0};
        AlarmLabel(type, lb);
        SYSTEMTIME st; GetLocalTime(&st);
        swprintf_s(tm, L"%02d:%02d", st.wHour, st.wMinute);
        FitBigWidth(lb, tm, HolidayToday() ? L"00●" : NULL);
    }
    // ⚠️ 天空动画的计时起点必须放在这个分叉**之前**：从迷你岛/小岛过来时走的是 islandMode= MODE_TO_BIG 那条路，
    // 只在 islandMode= MODE_BIG_IN 那条分支里设的话，动画永远不启动（天空会定格在"现在"那一帧 —— 踩过）。
    // 从"已经挂在屏幕上的小岛/迷你岛"变成大岛时：按我设置决定是重播一遍动画，
    // 还是接着上一帧直接变过去（不重播的话就不动 skyT0，天空是连续的）。
    // 重播时多走一段"收回"：先把此刻的夜色/天气可见地收回去，再演日出 → 现在。
    if (skyReplay || !wasMini)
    {
        skyT0 = NowMs();
        skyClear = (skyReplay && wasMini);
    }
    else
    {
        // TODO（2026-11-20 记一笔，还没修）：这里的本意是"接着上一帧直接变过去"，
        // 但 SkyTauAnim 仍然按 skyT0 从日出起演，而夜间一遍动画要 6.5 秒 > 大岛只停 5 秒，
        // 结果 20:37 弹出来的大岛还是白天、星星整段看不到（已实测截图确认）。
        // 试过把 skyT0 往前挪一整段动画，日志显示这条路没生效（tau 仍从 0.80 一路爬），
        // 没定位清楚之前不改行为，先留在待办里。
        skyClear = false;
    }
    if (wasMini)
    {
        ae = islandW; an = islandH; ao = islandY;              // 从小岛/迷你岛"当前"尺寸接着长，接缝处不跳变
        gw = bigW; gh = ISLAND_HEIGHT; gy = ISLAND_FINAL_Y; gJ = 3;
        oo = 0; vv0 = 1.0f; vt = 0.0f; vv = 1.0f; islandMode = MODE_TO_BIG;
    }
    else
    {
        vv0 = 0.0f; vt = 0.0f; vv = 0.0f;    // 大岛文字从实心开始
        sf = 0.0f; sf0 = 0.0f; sf1 = 0.0f;   // 从零弹出的大岛＝普通圆角（别漏成迷你岛的直角）
        islandMode = MODE_BIG_IN;
    }
    {   // 记录本分钟已触发，避免"定时线程"与"每分钟兜底检查"重复弹出两次
        SYSTEMTIME st; GetLocalTime(&st);
        N = st.wHour*60 + st.wMinute;
    }

    PrepareBackdropBeforeShow();
    R = NowMs(); // 交主循环 60fps 调度
}

// 2026-11-14 修"手指点迷你岛没反应"：
//   点击判定原来只写在 WM_LBUTTONUP 里。触控走的是 WM_POINTERUP / WM_TOUCH 的 UP 分支，
//   那两处只把 xx/hintVisible 清掉就走人 —— 手指按下去、松开，什么都不会发生（鼠标却正常）。
//   现在抽成一个函数，鼠标 / 指针 / 触摸三条路都调它。
static void TapBody(POINT up);

// 2026-12-05 双击判定：普通常驻形态下，第一击先挂 250ms 定时器（41），第二击取消并切超级岛。
// 60ms 内的第二击当"指针+鼠标重复消息"丢掉（部分触控屏会一次点击发两条）。
static bool    g_tapPending = false;
static POINT   g_tapPt = {0, 0};
static LONGLONG g_tapMs = 0;

static void TryTapIsland(POINT up)
{
    if (abs((int)up.x - (int)g_tapDownPt.x) > 12 || abs((int)up.y - (int)g_tapDownPt.y) > 12) return;

    bool simple = (islandMode == MODE_NOTCH_HOLD || islandMode == MODE_MINI_HOLD);
    if (simple && SideAnim_Occupying()) simple = false;
    if (simple && SideAnim_HitTest(up.x, up.y) >= 0) simple = false;

    if (!simple) { TapBody(up); return; }

    LONGLONG now = NowMs();
    bool same = (abs((int)up.x - (int)g_tapPt.x) < 24 && abs((int)up.y - (int)g_tapPt.y) < 24);
    LONGLONG gap = now - g_tapMs;
    if (g_tapPending && same)
    {
        if (gap < 60) return;                    // 同一次点击的重复消息
        if (gap < 250)                           // 双击 → 切形态
        {
            g_tapPending = false;
            KillTimer(hMain, 41);
            ToggleSuperForm();
            return;
        }
    }
    g_tapPending = true; g_tapPt = up; g_tapMs = now;
    SetTimer(hMain, 41, 250, NULL);
}

static void TapBody(POINT up)
{
    // 拖过就别当点击（触控拖动、长按滑出去都算）
    // 注意：抬起点必须由调用方传进来。以前想用 GetCursorPos()，但触控的合成消息不会移动光标，
    // 拿到的还是上次鼠标的位置，判定就会误判成"拖过 12px"。
    if (abs((int)up.x - (int)g_tapDownPt.x) > 12 || abs((int)up.y - (int)g_tapDownPt.y) > 12) return;

    // 去重：同一根手指在部分机器上会同时投递 pointer 和合成鼠标消息，
    // 不去重会连弹两次（课表岛刚出来又被第二次点击顶掉）。
    static LONGLONG lastTap = 0;
    LONGLONG now = NowMs();
    if (now - lastTap < 250) return;
    lastTap = now;

    // 手动倒计时：右侧的停止键
    if (g_cdManual && (islandMode == MODE_MINI_HOLD || islandMode == MODE_MINI_IN))
    {
        RECT sr = { islandX + islandW - 40, islandY + islandH / 2 - 14, islandX + islandW - 12, islandY + islandH / 2 + 14 };
        if (up.x >= sr.left && up.x <= sr.right && up.y >= sr.top && up.y <= sr.bottom)
        {
            g_cdManual = false;
            gCdStartPending = false;
            HideMiniIsland();
            return;
        }
    }

    // 播放器大岛：点空白处（播放键已在 DOWN 时被拦走）→ 收缩成副岛，不停止音乐
    // 占用中时跳过这里：那是放大的副岛，走下面的 Release 分支缩回去
    if (!SideAnim_Occupying() && ply && islandMode == MODE_BIG_HOLD && bigH == PLAYER_H)
    {
        SideShow(SIDE_PLAYER, NULL);      // 副岛保留播放器内容（音乐照常放，收缩不是停止）
        // 主岛收回（不是 ClosePlayer，那个会停音乐）
        P = 0; islandMode = MODE_BIG_OUT; R = NowMs();
        return;
    }

    // 多岛：先判是否点中副岛（DLL 命中检测）
    int hit = SideAnim_HitTest(up.x, up.y);
    if (hit >= 0 && hit < 2 && !SideAnim_Occupying())
    {
        int kind = SideAnim_Kind(hit);
        if (kind == SA_TIME) return;                    // 时间副岛：点了没反应（用户定的特例）
        if (kind == SA_PLAYER)
        {
            // 音乐副岛 → 直接切成【真正的播放器大岛】（走 ShowPlayerIsland 自带变身动画）。
            // 用户："要跟正常音乐岛一样" —— 那段完整版式（封面左/歌名+状态两行/播放键/呼吸球）
            // 只有在真播放器岛里才有；在 DLL 里重画永远对不上，所以直接切过去。
            SideAnim_Hide(-1);
            if (!bgmPlay) BgmPlay();                    // 真岛只置 ply 标志，不负责真正播放
            ShowPlayerIsland();                         // 内部会 CoverLoad + 完整版式
            return;
        }
        // 消息副岛：DLL 里展开成独立大岛
        int tw = bigW, th = ISLAND_HEIGHT;
        SideAnim_Occupy(hit, (B - tw) / 2, ISLAND_FINAL_Y, tw, th);
        return;
    }
    // 展开的副岛：点它 → 缩回副位（迷你岛全程不受影响）
    // 播放器展开态：点在底部 1/4（字幕/开关区）→ 切播放/暂停，不缩回
    if (SideAnim_Occupying())
    {
        // G4：停靠的实时时间迷你岛（倒计时已收回）→ 点击召唤倒计时：
        // 副岛线性滑回副位（迷你岛被"击倒"让位），倒计时原地展开。
        // 2026-11-25 修"召唤后副岛不见了"：用 ReleaseKeep —— 普通 Release 滑回后会销毁副岛，
        // 副岛必须留着当倒计时旁边的实时时间。
        if (SideAnim_OccupiedKind() == SA_TIME)
        {
            SideAnim_ReleaseKeep();
            g_docked = false;              // 召唤回来：兜底恢复接管
            ShowMiniIsland();
            return;
        }
        if (SideAnim_OccupiedKind() == SA_PLAYER && bgmPlay)
        {
            int rr[2][4], cc = 0; SideAnim_GetRects(rr, &cc);
            for (int i = 0; i < cc; i++)
            {
                // 右侧开关圆钮区（跟绘制位置一致：最后一列，宽=岛高-20）
                int d = rr[i][3] - 20; if (d > 52) d = 52;
                int bx = rr[i][0] + rr[i][2] - d - 8;
                if (up.x >= bx && up.x <= bx + d &&
                    up.y >= rr[i][1] && up.y < rr[i][1] + rr[i][3])
                {
                    BgmToggle();
                    return;
                }
            }
        }
        SideAnim_Release();
        return;
    }

    // 只在"常驻迷你岛 / 课间小岛"上算点击；大岛有自己的处理，倒计时岛不响应
    bool want = (islandMode == MODE_NOTCH_HOLD || islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD);
    if (!want) return;

    int nh = 0, nm = 0, np = -1;
    gTabsWant = true;   // 单击岛打开课表（或“今天没课了”）→ 都带选项卡
    if (NextClassStart(&nh, &nm, &np, true)) ShowScheduleIsland();
    else ShowMessageIsland(L"今天没课了", 0, L"接下来");
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_NCHITTEST:
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };   // 屏幕坐标
        if (IslandHitTest(pt)) return HTCLIENT;
        // 副岛也要能点（DLL 命中检测）
        if (SideAnim_HitTest(pt.x, pt.y) >= 0) return HTCLIENT;
        return HTTRANSPARENT;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        BeginPaint(hWnd, &ps);
        EndPaint(hWnd, &ps);
    }
    break;

    // 鼠标按在岛上：显示提示 + 开始长按计时
    case WM_LBUTTONDOWN:
    {
        POINT cp; GetCursorPos(&cp);
        g_tapDownPt = cp;

        if (PlayerButtonHit(cp)) return 0;         // 点在播放/暂停键上 → 只切播放状态，别起长按
        if (!xx) { xx = true; yy = NowMs(); hintVisible = true; SetTimer(hWnd, 12, 100, NULL); }
        SetCapture(hWnd);
        return 0;
    }
    case WM_LBUTTONUP:
        xx = false; hintVisible = false;
        if (GetCapture() == hWnd) ReleaseCapture();
        { POINT up; GetCursorPos(&up); TryTapIsland(up); }   // 鼠标和触控共用同一个点击判定
        return 0;
    case WM_CAPTURECHANGED:
        if (xx) { xx = false; hintVisible = false; }
        return 0;

    // 触控（指针模型）：Windows 会把触摸派发为 WM_POINTER
    case WM_POINTERDOWN:
    {   // WM_POINTER 的 GET_X/Y_LPARAM 给的就是屏幕坐标，正好直接拿去命中
        POINT cp = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        g_touchPt = cp;
        g_tapDownPt = cp;
        g_touchDown = true;
        if (PlayerButtonHit(cp)) return 0;
        if (!xx) { xx = true; yy = NowMs(); hintVisible = true; SetTimer(hWnd, 12, 100, NULL); }
        return 0;
    }
    case WM_POINTERUPDATE:              // 手指移动：只更新坐标，手势/拖动由 PollGesture 读
        g_touchPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        g_touchDown = true;
        return 0;
    case WM_POINTERUP:
        g_touchDown = false;
        {
            POINT up = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            if (xx) { xx = false; hintVisible = false; TryTapIsland(up); }
        }
        return 0;
    case WM_POINTERCAPTURECHANGED:      // 被系统收走（不是正常抬起）→ 不算点击
        g_touchDown = false;
        if (xx) { xx = false; hintVisible = false; }
        return 0;

    // 触控（WM_TOUCH 模型，RegisterTouchWindow 之后走这条）
    case WM_TOUCH:
    {
        UINT nTouch = LOWORD(wParam);
        TOUCHINPUT ti[8];
        if (nTouch > 0 && nTouch <= 8 && GetTouchInputInfo((HTOUCHINPUT)lParam, nTouch, ti, sizeof(TOUCHINPUT)))
        {
            for (UINT k = 0; k < nTouch; k++)
            {
                // TOUCHINPUT 的坐标单位是 1/100 像素、且是屏幕坐标
                POINT cp = { (LONG)(ti[k].x / 100), (LONG)(ti[k].y / 100) };
                if (ti[k].dwFlags & TOUCHEVENTF_DOWN)
                {
                    g_tapDownPt = cp;
                    g_touchPt = cp; g_touchDown = true;      // 触控按下：记下来给 PollGesture 用
                    if (PlayerButtonHit(cp)) continue;
                    if (!xx) { xx = true; yy = NowMs(); hintVisible = true; SetTimer(hWnd, 12, 100, NULL); }
                }
                if (ti[k].dwFlags & TOUCHEVENTF_MOVE)        // ★ 手指移动：这条以前根本没处理，所以拖不动
                {
                    g_touchPt = cp; g_touchDown = true;
                }
                if (ti[k].dwFlags & TOUCHEVENTF_UP)
                {
                    g_touchDown = false;
                    if (xx) { xx = false; hintVisible = false; TryTapIsland(cp); }
                }
            }
            CloseTouchInputHandle((HTOUCHINPUT)lParam);
        }
        return 0;
    }

    case WM_ALARM_TRIGGER:
        TriggerAlarmByTimer((AlarmType)wParam, (int)lParam);
        break;

    case WM_HOTKEY:
        if (wParam == HOTKEY_ID_DEBUG)
            TriggerAlarmManual(ALARM_TYPE_SINGLE);      // 快捷键同样是"手动"，也绕开每分钟去重
        else if (wParam == HOTKEY_ID_SETTINGS)
            ShowSettingsWindow(hMain);                      // Ctrl+Alt+hideAtMs：打开设置（以前注册了却没接上）
        else if (wParam == HOTKEY_ID_PLAYER)            // Ctrl+Alt+P：测试键 —— 直接弹出播放器样式的大岛
        {
            BgmPlay();
            ShowPlayerIsland();
        }
        break;

    case WM_TRAYICON:
        if (lParam == WM_RBUTTONUP)
        {
            GetCursorPos(&ii);
            ShowTrayMenu(hWnd);
        }
        break;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        // 2026-11-23：「立即测试」不再直接跑全套，改成打开【测试中心】窗口，
        // 用户能看到的每种形态都单列一个按钮，点一个看一个。全套测试挪进测试中心"其它状态"页。
        case ID_TRAY_TEST: SelfTestStart(0); break;   // 已无独立测试中心入口，兼容旧的转发消息
        {
            int sid = LOWORD(wParam) - ID_SELFTEST_BASE;
            if (sid >= 0 && sid < TS_COUNT) { SelfTestStart(sid); return 0; }
        }
        case ID_SET_LOWPERF:
        {
            bool on = false;
            if (sLowPerf) on = (SendMessageW(sLowPerf, BM_GETCHECK, 0, 0) == BST_CHECKED);
            gFrameMs = on ? 33 : 16;
            SavePerfCfg();
            return 0;
        }
        case ID_TRAY_NEXT: ShowNextAlarmTime(); break;
        case ID_TRAY_AUTOSTART: ToggleAutoStart(); break;
        case ID_TRAY_SETTINGS:
            ShowSettingsWindow(hWnd);
            break;
        case ID_TBL_OLD:
        case ID_TBL_WINTER:
        case ID_TBL_W4:
        {
            int w = LOWORD(wParam);
            tbl = (w == ID_TBL_OLD) ? 0 : (w == ID_TBL_WINTER ? 1 : 2);
            // ⚠️ 2026-11-21 修：原来写死 `tbl==0 ? 11 : 9`，把「初四冬季」(tbl=2) 也当成 9 节。
            // 结果切到初四冬季后 pc=9，LoadAlarmTimes 只生成前 9 个闹钟，后两节（课后服务）直接没了；
            // 节次下标和 ffC（11 节）也对不上。跟 LoadTimeTable() 的口径统一。
            pc = (tbl == 0) ? 11 : (tbl == 2 ? 10 : 9);
            ff = (tbl == 0) ? ffA : (tbl == 1 ? ffB : ffC);
            SaveTimeTable();
            LoadAlarmTimes();          // 换表 → 重新载入时间
            LoadPeriodEnabled();       // 勾选位跟着新表重新对应
            if (islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_HOLD) UpdateIslandDisplay(hWnd, 1.0f, 255);
            break;
        }
        case ID_TRAY_HOLIDAY:
            holidayEnabled = !holidayEnabled;
            SaveHolidayCfg();
            if (islandMode == MODE_BIG_HOLD || islandMode == MODE_NOTCH_HOLD) UpdateIslandDisplay(hWnd, 1.0f, 255);   // 立刻换色/去掉节日色
            break;
        case ID_SKY_MODE_SKY:                  // 底板：天气模式
        case ID_SKY_MODE_SOLID:                // 底板：纯色模式
            skyEn = (LOWORD(wParam) == ID_SKY_MODE_SKY);
            SaveSkyCfg();
            SetSyncControls();                 // 纯色模式下把亮度/动画那几个控件灰掉
            if (islandMode == MODE_BIG_HOLD || islandMode == MODE_MINI_IN || islandMode == MODE_MINI_HOLD || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD)
                UpdateIslandDisplay(hWnd, 1.0f, 255);
            break;
        case ID_TRAY_STATUS:
        {
            wchar_t buf[512];
            swprintf_s(buf,
                L"运行状态\n\n"
                L"系统版本：Windows build %lu\n"
                L"屏幕：%d × %d（DPI 感知：%ls）\n"
                L"底板：纯色（深色=黑灰 / 浅色=浅白，不做任何背景渲染）\n"
                L"圆角：分层窗口逐像素 alpha（形状覆盖率 + 1.5px 羽化）\n"
                L"动画：大岛弹出 与 大→小变身 同速率（62 帧，实测约 1.2s）/ 小岛 46 帧约 0.9s / 收回约 0.6s\n"
                L"常驻小岛：%ls（宽 %d 高 %d）\n"
                L"提醒音：%ls（上课铃 %d%% / 下课铃 %d%%）\n"
                L"音频文件：%ls\n"
                L"下滑手势：%ls\n"
                L"节日彩蛋：%ls\n"
                L"画布：%d × %d（已含过冲余量）\n"
                L"岛尺寸：%d × %d",
                (unsigned long)osBuild,
                B, scrH, Q ? L"已启用" : L"未启用",
                (islandMode == MODE_MINI_HOLD || islandMode == MODE_MINI_IN) ? L"正在显示" : ((islandMode == MODE_TO_MINI || islandMode == MODE_TO_BIG) ? L"变身中" : (bb ? L"待显示" : L"未显示")),
                MINI_WIDTH, MINI_HEIGHT,
                fuck ? L"开" : L"关", bellUpVolume, bellDnVolume,
                nn[0] ? nn : L"未找到 alin.mp3",
                L"轮询",
                (HolidayToday() == 0) ? L"今天不是节日" : HolidayGreet(),
                cw, ch,
                bigW, ISLAND_HEIGHT);
            MessageBox(hWnd, buf, L"mobile 状态信息", MB_OK | MB_ICONINFORMATION);
        }
        break;
        case ID_MINI_SHOW:                     // 展开迷你岛（实时时间从此归它）
            ns = true; SaveNotchCfg();
            ShowNotch();
            break;

        case ID_MINI_HIDE:                     // 收起迷你岛（关掉，别让它马上又自己回来）
            ns = false; SaveNotchCfg();
            HideNotch();
            break;
        case ID_TRAY_AUDIO_ON:
            fuck = !fuck;
            SaveAudioCfg();
            if (!fuck) AudioStop();
            break;
        // 独立音量面板（全自绘那个小窗）2026-10-13 我要求删掉，入口一并撤了。
        case ID_TRAY_UNINSTALL: DoUninstall(false); break;
        case ID_TRAY_EXIT:
            // 2026-11-29：考试模式锁着时，退出必须先过密码（不然学生右键→退出两下就破了）
            if (g_examOn && !AskExamPassword(hWnd)) break;
            DestroyWindow(hWnd);
            break;
        default:
        {
            int periodIdx = LOWORD(wParam) - ID_PERIOD_BASE;
            if (periodIdx >= 0 && periodIdx < pc)
            {
                SetPeriodEnabled(periodIdx, !PeriodEnabled(periodIdx));
                SavePeriodEnabled();
                SetTimer(hWnd, ID_TIMER_RESHOW_MENU, 20, NULL);
            }
        }
        break;
        }
        break;

    case WM_TIMER:
        switch (wParam)
        {
        case 14:
            SelfTestTick();          // 立即测试的推进（100ms）
            break;

        case 40:                     // 托盘图标补挂（开机时 Explorer 还没就绪）
            KillTimer(hMain, 40);
            CreateTrayIcon(hMain);
    SetTimer(hMain, 44, 200, NULL);   // 选项卡条跟随课表岛
            break;

        case 41:                     // 单击延迟执行（双击会把它取消）
            KillTimer(hMain, 41);
            if (g_tapPending) { g_tapPending = false; TapBody(g_tapPt); }
            break;

        case 44:
            UpdateSchedTabs();
            break;

        case 42:                     // 超级岛：秒变了就重画（翻页动画由主循环 16ms 接管）
        {
            static int lastSec = -1;
            SYSTEMTIME st2; GetLocalTime(&st2);
            if (st2.wSecond != lastSec)
            {
                lastSec = st2.wSecond;
                if (sp && hMain && (islandMode == MODE_NOTCH_HOLD || islandMode == MODE_NOTCH_IN ||
                                    islandMode == MODE_TO_BIG || islandMode == MODE_TO_MINI))
                    UpdateIslandDisplay(hMain, 1.0f, 255);
            }
            break;
        }

        case 22:
        {
            KillTimer(hMain, 22);
            FILE* lf = fopen("islandX:/aab/l.log", "w");
            if (lf) { fprintf(lf, "BEFORE l=%d j=%d cc=%d V=%p X=%p\n", ch, cw, cc, (void*)V, (void*)X); fclose(lf); }
            ch += 200;
            UpdateIslandDisplay(hMain, 1.0f, 255);
            lf = fopen("islandX:/aab/l.log", "a");
            if (lf) { fprintf(lf, "AFTER  l=%d j=%d cc=%d V=%p X=%p\n", ch, cw, cc, (void*)V, (void*)X); fclose(lf); }
            break;
        }

        case 23:
            KillTimer(hMain, 23);
            ShowMessageIsland(L"距上课 03:00");
            break;

        case 777:
            KillTimer(hWnd,777); TriggerAlarm(ALARM_TYPE_CLASS_START); break;

        // 动画由主循环 60fps 调度

        case 10:
        {
            SYSTEMTIME st; GetLocalTime(&st);
            for (const auto& alarm : jj)
            {
                // 2026-11-23 用户报"上午不弹课表、下午全弹"：
                // 根因就是这行 enabled 判断——a.enabled 被 LoadPeriodEnabled 用时段勾选写过，
                // 没勾的上午时段直接 continue，连 TriggerAlarm 都不进 → g_schedPopupAt 不设 → 不弹课表。
                // 修：课表闹钟(上课/下课)【不看勾选】，到点就弹岛+排课表；
                //    响不响铃由 bellUp/bellDn 在 BellVolume 里独立决定，两码事。
                //    只有非课表的闹钟(SINGLE 等)才按 enabled 过滤。
                bool isClass = (alarm.type == ALARM_TYPE_CLASS_START || alarm.type == ALARM_TYPE_CLASS_END);
                if (!isClass && !alarm.enabled) continue;
                if (alarm.hour==st.wHour && alarm.minute==st.wMinute)
                {
                    TriggerAlarmByTimer(alarm.type, alarm.period);
                    break;
                }
            }

            // 自定义提醒（单点）：每天 / 一次性
            {
                int curMin2 = st.wHour * 60 + st.wMinute;
                if (g_lastShotMin != curMin2)
                {
                    for (auto& sh : g_shots)
                    {
                        if (!sh.daily && sh.used) continue;
                        if (sh.hour != st.wHour || sh.minute != st.wMinute) continue;
                        wcscpy_s(g_customText, sh.text);
                        // ⚠️ 不能走 TriggerAlarmByTimer：它开头有 `if (N == curMin) return`，
                        //    那是给"作息表闹钟"防同一分钟重复弹的。自定义提醒有自己的
                        //    g_lastShotMin 去重，复用那条会被 N 挡掉、还设不上 g_lastShotMin
                        //    （2026-11-04 卡了一小时）。
                        AudioPlayAsync(ALARM_TYPE_CLASS_START);   // 有声音才叫提醒
                        TriggerAlarm(ALARM_TYPE_SINGLE);
                        if (!sh.daily) { sh.used = true; SaveShots(); }
                        g_lastShotMin = curMin2;
                        break;
                    }
                }
            }

            int nowMin = st.wHour * 60 + st.wMinute;

            SelfTestTick();       // 自测推进（100ms 定时器为主，这里只是兜底）
            // ⓪ 麦克风 / 摄像头被占用提示 —— 2026-10-22 我决定**关闭**。
            // 原因：Windows 那份隐私记录只覆盖 UWP / 走系统相机栈的应用；
            //      希沃这类 Win32 + DirectShow 程序根本不写那个键，所以永远检测不到，
            //      反而在"别的软件正常用摄像头"时给出误导性的提示。与其误导，不如不要。
            //      （函数和图标都留在这儿，将来要做 DirectShow 正向探测时能接回来。）
            (void)0;

            // ① 《回家》固定 19:30 播（我 2026-10-13 从"放学那一下"挪过来的）。
            //    和下课铃完全解耦：放学照常打铃，音乐到点自己响。
            //    nb 每分钟都跟着走，所以第二天同一时刻还会再触发（只比"小时:分"会漏掉第二天）。
            if (nb != nowMin)
            {
                nb = nowMin;
                int bh = BgmHour(), bm = BgmMinute();
                if (bh >= 0 && st.wHour == bh && st.wMinute == bm && bgmOn && !bgmPlay)
                {
                    BgmPlay();
                    if (bgmPlay) ShowPlayerIsland();   // 音乐真起来了才弹播放器岛
                }
            }

            // ② 全局上课倒计时：只要"这会儿在课间"，就该有小岛显示倒计时，**不看这一节有没有打钩**
            //    （打钩只管铃声）。原来只有"打了钩的下课闹钟"才会顺手把小岛叫出来，
            //    于是没打钩的课间彻底没有倒计时 —— 我报的就是这个。
            //    islandMode==MODE_IDLE 是空屏、11/12 是迷你岛挂着，这两种情况都该让位给倒计时小岛；
            //    大岛/变身(j1/3/4/5/9/10)优先，不抢。
            if (islandMode == MODE_IDLE || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD)
            {
                LONGLONG t0 = 0;
                if (BreakInfoActive(&t0))
                {
                    // 2026-11-29 修"停靠还是停不住"：停靠时 bb 会被 MINI_OUT 收尾清成 false，
                    // 光看 bb 挡不住这条兜底 → 加 g_docked，停靠期间不许把倒计时弹回来
                    if (!bb && !g_docked) { pp = true; rr = t0; bb = true; ShowMiniIsland(); }
                    else if (pp && rr != t0) { rr = t0; ai = -1; }
                }
                else if (g_docked)
                {
                    // 2026-11-29：停靠只在本课间有效 —— 课间一结束就自动解除。
                    // 否则遇到下一节"弹窗关着"（走不到 TriggerAlarm），停靠会一直挂着，
                    // 之后所有课间都不再弹倒计时。
                    // 用原地收（SideHide）而不是 Release 滑回：滑行 720ms 期间真刘海已经落下，
                    // 画面上会短暂出现两个钟。
                    int occK = SideAnim_OccupiedKind();
                    if (occK != SA_NONE) SideHide(occK);
                    g_docked = false;
                    ShowNotch();
                }
            }
        }
        break;

        case 12:
            GestureTick();
            UpdateSchedTabs();
            break;

        case ID_TIMER_RESHOW_MENU:
            KillTimer(hWnd, ID_TIMER_RESHOW_MENU);
            ShowTrayMenu(hWnd);
            break;
        }
        break;

    // 《回家》放完（MCI 的 notify 回调）：自动把播放器岛收掉。
    // 只有 SUCCESSFUL 才算"自然放完" —— 我们自己 close 时来的是 ABORTED，不能当成放完处理。
    case MM_MCINOTIFY:
        if (wParam == MCI_NOTIFY_SUCCESSFUL && ply)
        {
            BgmStop();
            bgmPause = false; plyPauseAt = 0;
            // ply 先留着 —— 收回这段还要保持"播放器内容"，不然会闪一下普通闹钟的字；
            // 真正的清理在 islandMode= MODE_BIG_OUT 收回动画走完那一步
            if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_HOLD) { P = 0; islandMode = MODE_BIG_OUT; }
            R = NowMs();
        }
        return 0;

    case WM_CLOSE:
        // 2026-11-29：考试模式下关窗也要密码（Alt+F4 / 任务栏关闭 等路径）
        if (g_examOn && !AskExamPassword(hWnd)) return 0;
        DestroyWindow(hWnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hWnd,10);
        RemoveTrayIcon(hWnd);
        UnregisterHotKey(hWnd,HOTKEY_ID_DEBUG);
        UnregisterHotKey(hWnd,HOTKEY_ID_SETTINGS);
        UnregisterHotKey(hWnd,HOTKEY_ID_PLAYER);
        CoverFree();                       // 封面缓存
        CleanupCachedResources();
        PostQuitMessage(0);
        break;

    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }
    return 0;
}

// 从 Run 值里取出 exe 路径（"C:\...\x.exe" --arg → C:\...\x.exe）
static bool RunCmdToPath(const wchar_t* cmd, wchar_t* out, int cap)
{
    if (out && cap > 1) out[0] = 0;
    if (!cmd || !out || cap < 2) return false;
    const wchar_t* p = cmd;
    while (*p == L' ') p++;
    int n = 0;
    if (*p == L'"')
    {
        p++;
        while (*p && *p != L'"' && n < cap - 1) out[n++] = *p++;
    }
    else
    {
        while (*p && *p != L' ' && n < cap - 1) out[n++] = *p++;
    }
    out[n] = 0;
    return n > 0;
}

static bool ReadRunValue(const wchar_t* name, wchar_t* buf, int capChars)
{
    if (!buf || capChars < 8) return false;
    buf[0] = 0;
    HKEY k;
    bool ok = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        DWORD sz = (DWORD)(capChars * sizeof(wchar_t));
        ok = (RegQueryValueExW(k, name, NULL, NULL, (LPBYTE)buf, &sz) == ERROR_SUCCESS);
        RegCloseKey(k);
    }
    return ok;
}

// 任务管理器「启动」里有没有把这项禁掉：0=没记录 1=启用 2=被禁用（首字节奇数）
static int StartupApprovedState(const wchar_t* name)
{
    HKEY k;
    DWORD v[3] = { 0 }, sz = sizeof(v), t = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                      0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    LONG r = RegQueryValueExW(k, name, NULL, &t, (LPBYTE)v, &sz);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || sz < 4) return 0;
    return (((BYTE*)v)[0] & 1) ? 2 : 1;
}

static void StartupApprovedEnable(const wchar_t* name)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                        0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    BYTE b[12] = { 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    RegSetValueExW(k, name, 0, REG_BINARY, b, sizeof(b));
    RegCloseKey(k);
}

void ToggleAutoStart()
{
    // 2026-11-11：原来是 "IslandAlarm"，和 V1.2 主线共用同一个值 —— 两边互相覆盖，V1.3 沿用
    // （安装目录也是同一个，所以路径不会错；Turbo 用 IslandAlarmTurbo，互不干扰）。
    const wchar_t* szValueName = L"IslandAlarm";
    const wchar_t* szSubKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

    wchar_t self[MAX_PATH * 2] = { 0 };
    GetModuleFileNameW(NULL, self, MAX_PATH * 2);

    // 2026-12-02：登记"安装目录那份"最稳。原来登记的是"正在跑的这个 exe"，
    // 用户从桌面/ U 盘那份点开启 → 自启动指向桌面，文件夹一删/盘一拔就再也起不来。
    wchar_t target[MAX_PATH * 2] = { 0 };
    wcscpy_s(target, self);
    {
        wchar_t dir[MAX_PATH] = { 0 };
        if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, dir)))
        {
            wcscat_s(dir, L"\\IslandAlarm\\islands.exe");
            if (_wcsicmp(self, dir) != 0 && GetFileAttributesW(dir) != INVALID_FILE_ATTRIBUTES)
                wcscpy_s(target, dir);
        }
    }

    wchar_t cur[MAX_PATH * 2] = { 0 }, curPath[MAX_PATH * 2] = { 0 };
    bool has = ReadRunValue(szValueName, cur, MAX_PATH * 2);
    bool same = has && RunCmdToPath(cur, curPath, MAX_PATH * 2) && _wcsicmp(curPath, target) == 0;

    if (same)
    {
        HKEY hKey;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, szSubKey, 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS)
        { RegDeleteValue(hKey, szValueName); RegCloseKey(hKey); }
        ShowMessageIsland(L"开机自启动已关闭");
        return;
    }

    // 没登记过，或者登记的是别的路径（桌面旧副本 / 老版本）→ 直接覆盖成 target。
    // 原来的逻辑只看"有没有值"，指着别处的项会被误判成"已开启"，点一下反而把它删了。
    wchar_t szCommand[MAX_PATH * 2 + 4];
    swprintf_s(szCommand, L"\"%ls\"", target);
    HKEY hKey;
    bool wrote = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, szSubKey, 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS)
    {
        wrote = (RegSetValueExW(hKey, szValueName, 0, REG_SZ, (LPBYTE)szCommand,
                                (DWORD)((wcslen(szCommand) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
        RegCloseKey(hKey);
    }
    if (!wrote) { ShowMessageIsland(L"开机自启动写入失败"); return; }

    if (StartupApprovedState(szValueName) == 2)
    {
        StartupApprovedEnable(szValueName);
        MessageBoxW(NULL, L"开机自启动已开启。\n\n这一项原来在「任务管理器 → 启动」里被禁用了，已帮你重新启用。",
                    L"mobile", MB_OK | MB_ICONINFORMATION);
    }
    else if (_wcsicmp(target, self) != 0)
        ShowMessageIsland(L"开机自启动已开启（指向安装目录）");
    else
        ShowMessageIsland(L"开机自启动已开启");
}

// 开机/启动时自检：安装目录那份发现自启动项指向别处（旧桌面副本、旧版本路径）→ 改回自己。
// 只允许安装目录的 exe 改，便携版不碰别人的设置。
static void RepairAutoStart()
{
    wchar_t self[MAX_PATH * 2] = { 0 };
    GetModuleFileNameW(NULL, self, MAX_PATH * 2);
    wchar_t dir[MAX_PATH] = { 0 };
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, dir))) return;
    wcscat_s(dir, L"\\IslandAlarm\\islands.exe");
    if (_wcsicmp(self, dir) != 0) return;

    wchar_t cur[MAX_PATH * 2] = { 0 }, curPath[MAX_PATH * 2] = { 0 };
    if (!ReadRunValue(L"IslandAlarm", cur, MAX_PATH * 2)) return;
    if (!RunCmdToPath(cur, curPath, MAX_PATH * 2)) return;
    if (_wcsicmp(curPath, self) == 0) return;

    wchar_t cmd[MAX_PATH * 2 + 4];
    swprintf_s(cmd, L"\"%ls\"", self);
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &k) == ERROR_SUCCESS)
    {
        RegSetValueExW(k, L"IslandAlarm", 0, REG_SZ, (LPBYTE)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

void Cleanup()
{
    if (kk) SetEvent(kk);
    if (mm) WaitForSingleObject(mm, 5000);
    if (ll) CloseHandle(ll);
    if (kk) CloseHandle(kk);
    if (mm) CloseHandle(mm);
    timeEndPeriod(1);
}



// ===== 崩溃取证（2026-11-23）：电表翻页版出现过两次静默死亡（无 WER 记录、无法复现），
// 装个未处理异常过滤器 —— 再死就留尸检报告 D:/aab/crash.log（异常码+地址）。
// 定位后此过滤器可留可拆，代价为零。
static LONG WINAPI AppCrashFilter(EXCEPTION_POINTERS* ep)
{
    HANDLE f = CreateFileW(L"D:/aab/crash.log", FILE_APPEND_DATA, FILE_SHARE_READ,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE)
    {
        SYSTEMTIME st; GetLocalTime(&st);
        char line[256];
        int n = sprintf_s(line, sizeof(line),
            "%04d-%02d-%02d %02d:%02d:%02d code=0x%08X addr=%p mode=%d\n",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
            (unsigned)ep->ExceptionRecord->ExceptionCode,
            ep->ExceptionRecord->ExceptionAddress, islandMode);
        DWORD w = 0;
        WriteFile(f, line, (DWORD)n, &w, NULL);
        CloseHandle(f);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}


// ===== 2026-12-05 P2-a：课表岛下面的选项卡条 + 独立课表 GUI =====
static HWND gTabWnd = NULL, gTTWnd = NULL;
static int  gTabMode = 0;          // 0=选项卡 1=倒计时编辑器
static int  gCdSec = 300;
static int TabH() { return gTabMode ? 190 : 32; }
static void TabResize(HWND h) { RECT r; GetClientRect(h, &r); int th = TabH(); SetWindowRgn(h, CreateRoundRectRgn(0, 0, r.right + 1, th + 1, 33, 33), TRUE); SetWindowPos(h, NULL, 0, 0, r.right, th, SWP_NOMOVE | SWP_NOZORDER); }
static void TabBtnRect(int idx, int w, RECT* r)
{
    int bw = (w - 24) / 4, bh = 28;
    int row = idx / 4, col = idx % 4;
    r->left = 12 + col * bw; r->right = r->left + bw - 6;
    r->top = 76 + row * 34;  r->bottom = r->top + bh;
}
static bool gTabOn = false;

static void TTPaint(HWND h, HDC dc)
{
    RECT r; GetClientRect(h, &r);
    HBRUSH bg = CreateSolidBrush(RGB(18, 18, 22));
    FillRect(dc, &r, bg); DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    HFONT f = CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
    HFONT fs = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, RGB(242, 205, 120));
    int sc = (g_curSched >= 0 && g_curSched < g_schedCount) ? g_curSched : 0;
    wchar_t title[160];
    swprintf_s(title, L"课表 · %ls", g_sched[sc].name);
    RECT tr = { 24, 14, r.right - 24, 52 };
    DrawTextW(dc, title, -1, &tr, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

    int cnt = g_sched[sc].count; if (cnt > MAX_SLOTS) cnt = MAX_SLOTS;
    int c0 = 24, wName = 140, wTime = 130, wDay = 132;
    int y0 = 96, rh = 46;
    SYSTEMTIME st; GetLocalTime(&st);
    int nowMin = st.wHour * 60 + st.wMinute;
    const wchar_t* dn[5] = { L"周一", L"周二", L"周三", L"周四", L"周五" };
    SelectObject(dc, fs);
    SetTextColor(dc, RGB(150, 150, 160));
    for (int d = 0; d < 5; d++)
    {
        RECT hr = { c0 + wName + wTime + d * wDay, y0 - 30, c0 + wName + wTime + (d + 1) * wDay, y0 - 4 };
        DrawTextW(dc, dn[d], -1, &hr, DT_CENTER | DT_SINGLELINE);
    }
    RECT h1 = { c0, y0 - 30, c0 + wName, y0 - 4 }, h2 = { c0 + wName, y0 - 30, c0 + wName + wTime, y0 - 4 };
    DrawTextW(dc, L"节次", -1, &h1, DT_CENTER | DT_SINGLELINE);
    DrawTextW(dc, L"时间", -1, &h2, DT_CENTER | DT_SINGLELINE);

    int cc = (g_curCourse >= 0 && g_curCourse < g_courseCount) ? g_curCourse : 0;
    for (int i = 0; i < cnt; i++)
    {
        int yy = y0 + i * rh;
        if (yy + rh > r.bottom - 8) break;
        bool cur = (nowMin >= g_sched[sc].slot[i].start && nowMin < g_sched[sc].slot[i].end);
        if (cur)
        {
            RECT hl = { c0 - 8, yy, r.right - 16, yy + rh - 2 };
            HBRUSH hb = CreateSolidBrush(RGB(58, 46, 20));
            FillRect(dc, &hl, hb); DeleteObject(hb);
        }
        SetTextColor(dc, cur ? RGB(255, 210, 120) : RGB(232, 232, 238));
        RECT rn = { c0, yy, c0 + wName, yy + rh };
        DrawTextW(dc, g_sched[sc].slot[i].name, -1, &rn, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        wchar_t tm[32];
        swprintf_s(tm, L"%02d:%02d-%02d:%02d", g_sched[sc].slot[i].start / 60, g_sched[sc].slot[i].start % 60,
                   g_sched[sc].slot[i].end / 60, g_sched[sc].slot[i].end % 60);
        RECT rt = { c0 + wName, yy, c0 + wName + wTime, yy + rh };
        SetTextColor(dc, RGB(160, 160, 172));
        DrawTextW(dc, tm, -1, &rt, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        SetTextColor(dc, cur ? RGB(255, 210, 120) : RGB(232, 232, 238));
        for (int d = 0; d < 5; d++)
        {
            RECT rc = { c0 + wName + wTime + d * wDay, yy, c0 + wName + wTime + (d + 1) * wDay, yy + rh };
            const wchar_t* txt = g_course[cc].cell[d][i];
            DrawTextW(dc, txt[0] ? txt : L"—", -1, &rc, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        }
    }
    SelectObject(dc, of);
    DeleteObject(f); DeleteObject(fs);
}

static LRESULT CALLBACK TTWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_PAINT) { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); TTPaint(h, dc); EndPaint(h, &ps); return 0; }
    if (m == WM_DESTROY) { gTTWnd = NULL; return 0; }
    return DefWindowProcW(h, m, w, l);
}

void ShowTimetableWnd()
{
    if (!gTTWnd)
    {
        WNDCLASSW wc = { 0 };
        wc.lpfnWndProc = TTWndProc; wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"MobileTTWnd"; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassW(&wc);
        gTTWnd = CreateWindowExW(WS_EX_TOPMOST, L"MobileTTWnd", L"课表", WS_OVERLAPPEDWINDOW,
                                 0, 0, 1000, 700, NULL, NULL, wc.hInstance, NULL);
        RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        SetWindowPos(gTTWnd, HWND_TOPMOST, (wa.right - wa.left - 1000) / 2, (wa.bottom - wa.top - 700) / 2,
                     1000, 700, SWP_SHOWWINDOW);
    }
    ShowWindow(gTTWnd, SW_SHOW);
    SetForegroundWindow(gTTWnd);
    InvalidateRect(gTTWnd, NULL, TRUE);
}

static LRESULT CALLBACK TabWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_LBUTTONDOWN)
    {
        int x = (int)(short)LOWORD(l), y = (int)(short)HIWORD(l);
        RECT r; GetClientRect(h, &r);
        if (gTabMode == 1)
        {
            int W = r.right, cw = 46, gap = 8, cgp = 18;
            int total = 4 * cw + 3 * gap + 2 * cgp;
            int x0 = (W - total) / 2;
            int xs[4];
            xs[0] = x0;
            xs[1] = x0 + cw + gap;
            xs[2] = x0 + 2 * cw + 2 * gap + cgp;
            xs[3] = x0 + 3 * cw + 3 * gap + 2 * cgp;
            int pl[4] = { 600, 60, 10, 1 };
            for (int i = 0; i < 4; i++)
            {
                if (x >= xs[i] && x <= xs[i] + cw)
                {
                    if (y >= 12 && y <= 44) { gCdSec += pl[i]; }
                    else if (y >= 114 && y <= 146) { gCdSec -= pl[i]; }
                    else continue;
                    if (gCdSec < 0) gCdSec = 0;
                    if (gCdSec > 3599) gCdSec = 3599;
                    InvalidateRect(h, NULL, TRUE);
                    return 0;
                }
            }
            if (y >= 154 && y <= 194 && x >= W - 8 - 110)
            {
                if (gCdSec > 0)
                {
                    g_cdManual = true;
                    rr = NowMs() + (LONGLONG)gCdSec * 1000;
                    wcscpy_s(g_cdLabel, L"\u23F1");
                    pp = true; bb = true; hh = false;
                    if (islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_HOLD)
                    {
                        nt = false; ae = islandW; an = islandH; ao = islandY;
                        gw = MINI_WIDTH; gh = MINI_HEIGHT; gy = ISLAND_FINAL_Y; gJ = 7;
                        oo = 0; vv0 = 1.0f; vt = 1.0f; sf0 = 1.0f; sf1 = 0.0f;
                        skyClear = false;
                        islandMode = MODE_TO_BIG;
                        PrepareBackdropBeforeShow();
                        SideShowTimeIfNeeded();
                        R = NowMs();
                    }
                    else if (islandMode == MODE_BIG_HOLD || islandMode == MODE_BIG_IN)
                    {
                        ae = islandW; an = islandH; ao = islandY;
                        gw = MINI_WIDTH; gh = MINI_HEIGHT; gy = ISLAND_FINAL_Y; gJ = 7;
                        oo = 0; vv0 = 0.0f; vt = 1.0f;
                        sf0 = 0.0f; sf1 = 0.0f;
                        skyClear = false;
                        islandMode = MODE_TO_MINI;
                        PrepareBackdropBeforeShow();
                        SideShowTimeIfNeeded();
                        R = NowMs();
                        gCdStartPending = false;
                    }
                    else ShowMiniIsland();
                    gTabMode = 0; gTabsWant = false; gTabOn = false;
                    ShowWindow(h, SW_HIDE);
                }
                return 0;
            }
            if (y >= 154 && y <= 194 && x >= 8 && x <= 92)
            {
                // 停止：把正在跑的倒计时掐掉，岛回迷你岛
                if (g_cdManual) { g_cdManual = false; gCdStartPending = false; HideMiniIsland(); }
                gTabMode = 0; gTabsWant = false; gTabOn = false;
                ShowWindow(h, SW_HIDE);
                return 0;
            }
            if (y >= 154 && y <= 194 && x >= 100 && x <= 184)
            {
                gCdSec = 300;
                InvalidateRect(h, NULL, TRUE);
                return 0;
            }
            return 0;
        }
        if (x < (r.right - r.left) / 2) ShowTimetableWnd();
        else
        {
            gTabMode = 1;
            TabResize(h);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    }
    if (m == WM_PAINT && gTabMode == 1)
    {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        HBRUSH bg2 = CreateSolidBrush(RGB(24, 24, 28));
        FillRect(dc, &r, bg2); DeleteObject(bg2);
        SetBkMode(dc, TRANSPARENT);
        HFONT fNum = CreateFontW(-44, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei");
        HFONT fBtn = CreateFontW(-22, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei");
        int W = r.right, cw = 46, gap = 8, cgp = 18;
        int total = 4 * cw + 3 * gap + 2 * cgp;
        int x0 = (W - total) / 2;
        int xs[4];
        xs[0] = x0;
        xs[1] = x0 + cw + gap;
        xs[2] = x0 + 2 * cw + 2 * gap + cgp;
        xs[3] = x0 + 3 * cw + 3 * gap + 2 * cgp;
        int mi = gCdSec / 60, se = gCdSec % 60;
        int dg[4] = { mi / 10, mi % 10, se / 10, se % 10 };
        HGDIOBJ of = SelectObject(dc, fBtn);
        SetTextColor(dc, RGB(190, 190, 200));
        for (int i = 0; i < 4; i++)
        {
            RECT up = { xs[i], 16, xs[i] + cw, 42 }, dn = { xs[i], 118, xs[i] + cw, 144 };
            DrawTextW(dc, L"+", -1, &up, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            DrawTextW(dc, L"-", -1, &dn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        RECT c1 = { xs[1] + cw, 52, xs[1] + cw + cgp, 112 };
        DrawTextW(dc, L":", -1, &c1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        SelectObject(dc, fNum);
        SetTextColor(dc, RGB(238, 238, 244));
        for (int i = 0; i < 4; i++)
        {
            wchar_t one[2] = { (wchar_t)(L'0' + dg[i]), 0 };
            RECT dr = { xs[i], 52, xs[i] + cw, 112 };
            DrawTextW(dc, one, -1, &dr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(dc, fBtn);
        RECT rstop = { 8, 158, 8 + 84, 190 }, rb = { 100, 158, 100 + 84, 190 }, rs = { W - 8 - 110, 154, W - 8, 194 };
        SetTextColor(dc, RGB(220, 120, 110));
        DrawTextW(dc, L"停止", -1, &rstop, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(dc, RGB(150, 150, 160));
        DrawTextW(dc, L"重置", -1, &rb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        HBRUSH gb = CreateSolidBrush(RGB(40, 120, 70));
        FillRect(dc, &rs, gb); DeleteObject(gb);
        SetTextColor(dc, RGB(240, 250, 240));
        DrawTextW(dc, L"\u25B6 开始", -1, &rs, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, of);
        DeleteObject(fNum); DeleteObject(fBtn);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_PAINT)
    {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(RGB(26, 26, 31));
        FillRect(dc, &r, b); DeleteObject(b);
        SetBkMode(dc, TRANSPARENT);
        HFONT f = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        HGDIOBJ of = SelectObject(dc, f);
        RECT l1 = { 0, 0, r.right / 2, r.bottom }, l2 = { r.right / 2, 0, r.right, r.bottom };
        SetTextColor(dc, RGB(255, 210, 120));
        DrawTextW(dc, L"课表", -1, &l1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(dc, RGB(150, 150, 160));
        DrawTextW(dc, L"倒计时", -1, &l2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, of); DeleteObject(f);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ShowSchedTabs()
{
    if (!gTabWnd)
    {
        WNDCLASSW wc = { 0 };
        wc.lpfnWndProc = TabWndProc; wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"MobileTabWnd"; wc.hCursor = LoadCursor(NULL, IDC_HAND);
        RegisterClassW(&wc);
        gTabWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                  L"MobileTabWnd", L"", WS_POPUP, 0, 0, 10, 32,
                                  NULL, NULL, wc.hInstance, NULL);
    }
    int th = TabH();
    SetWindowRgn(gTabWnd, CreateRoundRectRgn(0, 0, bigW + 1, th + 1, 33, 33), TRUE);
    SetWindowPos(gTabWnd, HWND_TOPMOST, islandX, islandY + islandH + 8, bigW, th, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(gTabWnd, NULL, TRUE);
}

void UpdateSchedTabs()
{
    bool want = gTabsWant && (islandMode == MODE_BIG_HOLD || islandMode == MODE_BIG_IN) && bigH == ISLAND_HEIGHT;
    if (want)
    {
        if (islandMode == MODE_BIG_HOLD && gTabMode == 1) hideAtMs = NowMs() + DISPLAY_DURATION_MS;   // 只有倒计时编辑器开着才续命
        if (!gTabOn) { gTabOn = true; ShowSchedTabs(); }
        else if (gTabWnd) SetWindowPos(gTabWnd, HWND_TOPMOST, islandX, islandY + islandH + 8, islandW, TabH(), SWP_NOACTIVATE);
    }
    else if (gTabOn)
    {
        gTabOn = false;
        gTabsWant = false;
        gTabMode = 0;
        if (gTabWnd) ShowWindow(gTabWnd, SW_HIDE);
    }
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
#ifdef PERF_LOG
    g_perfBoot = PerfUs();              // 真·入口：进程起来到第一帧画完算首帧
#endif
    q = (lpCmdLine && strstr(lpCmdLine, "--test"));

    // 静默卸载：islands.exe --uninstall
    if (lpCmdLine && strstr(lpCmdLine, "--uninstall"))
    {
            DoUninstall(true);
            return 0;
    }

    // 首次双击 → 自安装然后自退
    SetUnhandledExceptionFilter(AppCrashFilter);
    if (!EnsureInstalledOrRun()) return 0;

    // 单实例，免得冒出两个托盘图标
    HANDLE hSingle = CreateMutexW(NULL, TRUE, L"IslandAlarm_SingleInstance_v1");
    if (hSingle && GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(hSingle);
        MessageBoxW(NULL, L"mobile 已经在运行中。\n\n请看任务栏右下角的托盘图标（右键 →「设置…」）。",
                    L"mobile", MB_OK | MB_ICONINFORMATION);
            return 0;
    }

    EnableDpiAwareness(); // 必须在建窗口前：缩放屏下防坐标错位
    RepairAutoStart();    // 自启动项指向旧路径（桌面副本/旧版本）时，安装目录这份顺手改回来
    {   // 专辑封面走 GDI+ 解码，进程内起一次即可（退出时系统会回收，不必手工 Shutdown）
        ULONG_PTR tok = 0;
        Gdiplus::GdiplusStartupInput gin;
        Gdiplus::GdiplusStartup(&tok, &gin, NULL);
    }
    osBuild = GetOsBuild();
    timeBeginPeriod(1);
    MigrateFromTurbo();   // 必须在 LoadTimeTable 之前：它会拿 Turbo 的 TimeTable 盖掉主线老值
    {   // V1.3 F1：副岛动画 DLL 初始化（ini 跟 exe 同目录）
        wchar_t iniPath[MAX_PATH] = {0};
        GetModuleFileNameW(NULL, iniPath, MAX_PATH);
        wchar_t* slash = wcsrchr(iniPath, L'\\');
        if (slash) { *(slash + 1) = 0; wcscat_s(iniPath, L"sideanim.ini"); }
        SideAnim_Init(iniPath);
        CoverLoad();   // 预解码封面：别等副岛弹出时才解码 JPEG（那会卡一帧，看着像抖）
    }
    LoadSchedules();      // V1.3 数据模型：作息表 + 课表（首次自动生成内置一套）
    LoadTimeTable();      // 先定作息表（决定时段数与名字），再读勾选和时间
    LoadSegOn();          // 哪些段还在用（我可能删过）
    LoadColCfg();         // 文字颜色
    LoadTimeOverrides();  // 我改过的时间覆盖要在 LoadAlarmTimes 之前读进来
    LoadAlarmTimes();
    LoadShots();          // 自定义提醒（单点）
    LoadPeriodEnabled();
    // 2026-11-14：主题选项已删（有天空背景之后深浅色没意义），统一按"深色"那套配色：
    // 亮金文字 + 深色底板。以前存进注册表的 Theme 值不再读取。
    z = true;
    LoadPerfCfg();
    LoadAudioCfg();
    LoadExamCfg();          // 考试模式：开机就得知道，学生重启也躲不掉
    LoadSchedCfg();         // 下课后自动弹课表（默认开）
    LoadMsgCfg();
    LoadSkyCfg();
    LoadWxCfg();
    StartWxThread();
    StartAmp();          // 底部小球要的音频能量（只跟自己的《回家》）      // 天气后台刷新：拿不到就按"晴"画，绝不影响主流程
    CreateIslandWindow(hInstance);
    CreateTrayIcon(hMain);
    RegisterHotKey(hMain, HOTKEY_ID_DEBUG, MOD_CONTROL|MOD_ALT, 'A');
    RegisterHotKey(hMain, HOTKEY_ID_SETTINGS, MOD_CONTROL|MOD_ALT, 'S');   // Ctrl+Alt+S = 打开设置
    RegisterHotKey(hMain, HOTKEY_ID_PLAYER, MOD_CONTROL|MOD_ALT, 'P');     // Ctrl+Alt+P = 测试播放器岛
    StartTimerThread();
    SetTimer(hMain, 10, 1000, NULL);
    // 不装全局鼠标钩子了：WH_MOUSE_LL 是安全软件（含 Defender）重点盯的行为之一。
    // 改成常驻心跳轮询 —— 鼠标和触控都能查到，功能一样，启动路径里少一个可疑 API。
    SetTimer(hMain, 12, 120, NULL);
#ifdef TEST_BUBBLE
    SetTimer(hMain, 23, 4000, NULL);  // 测试：4 秒后弹一个大岛（模拟上课倒计时）
#endif


#ifdef TEST_L
    SetTimer(hMain, 22, 4000, NULL);
#endif

    LoadNotchCfg();
    {
        HKEY k;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) == ERROR_SUCCESS)
        {
            DWORD v = 0, sz = sizeof(v);
            if (RegQueryValueExW(k, L"SecJump", NULL, NULL, (BYTE*)&v, &sz) == ERROR_SUCCESS) secJump = (v != 0);
            RegCloseKey(k);
        }
    }
    if (ns)                                   // 迷你岛就是这个程序的"常驻形态"：开机就挂上
    {
        LONGLONG t0 = 0;
        if (BreakInfoActive(&t0)) { pp = true; rr = t0; bb = true; ShowMiniIsland(); }  // 课间中 → 直接给倒计时
        else ShowNotch();
    }
    // 节日彩蛋不在这里弹了：改成"今天最后一节课下课后"由 TriggerAlarm 里弹（见 IsLastClassEndOfDay）

    if (q) SetTimer(hMain, 777, 1000, NULL);

    // 主循环：动画期 16ms 一帧，其余时间睡觉
    MSG msg;
    bool running = true;
    while (running)
    {
        DWORD wait = INFINITE;
        SideTick();   // 副岛"钻出/收起"动画推进（每帧）
        // 有副岛在动画中时，别睡太久（0<anim<1 或正在收起）
        // 副岛显示期间别睡太久（DLL 判断；时间副岛本来也要刷新）
        if (SideAnim_Active()) wait = 16;
        if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_OUT || islandMode == MODE_TO_MINI || islandMode == MODE_MINI_IN || islandMode == MODE_MINI_OUT || islandMode == MODE_TO_BIG || islandMode == MODE_HOLIDAY || islandMode == MODE_NOTCH_IN || islandMode == MODE_NOTCH_OUT)
        {
            LONGLONG now = NowMs();
            if (now >= R)
            {
#ifdef PERF_LOG
                LONGLONG _pfAnim = PerfUs();
#endif
                GlobalsToState(gA);
                AnimTick(gA);
#ifdef PERF_LOG
                if (islandMode == MODE_BIG_IN || islandMode == MODE_BIG_OUT ||
                    islandMode == MODE_TO_BIG || islandMode == MODE_TO_MINI ||
                    islandMode == MODE_MINI_IN || islandMode == MODE_MINI_OUT)
                {
                    char d[80]; sprintf_s(d, "mode=%d w=%d h=%d", islandMode, islandW, islandH);
                    PerfLogW("anim", PerfUs() - _pfAnim, d);
                }
#endif
                R = NowMs() + gFrameMs;
            }
            LONGLONG remain = R - NowMs();
            wait = (remain > 0) ? (DWORD)remain : 0;
        }
        else if (islandMode == MODE_BIG_HOLD)
        {
            LONGLONG now = NowMs();
            if (ply) PlayerTick();           // 播放器：把"长按关闭播放器"那行提示淡出去
            if (now >= hideAtMs)
            {
                if (holidayPending)      { holidayPending = false; holidayStep = 0; ta = 255; islandMode = MODE_HOLIDAY; }   // 特殊日期 → 接"两段式"，大岛形状不动
                else if (ply) { ShowPlayerIsland(); }                    // 放学音乐在放 → 大岛原地变播放器并常驻
                else if (bb) { hh = false; ae = islandW; an = islandH; ao = islandY; gw = MINI_WIDTH; gh = MINI_HEIGHT; gy = ISLAND_FINAL_Y; gJ = 7;
                               vv0 = vv; vt = 1.0f; oo = 0; sf0 = sf; sf1 = 0.0f; islandMode = MODE_TO_MINI; }   // 有常驻小岛 → 直接变身
                else if (ns) {
                    if (SideMergeToNotch(600))
                    {
                        hh = false; P = 0; islandMode = MODE_BIG_OUT;   // 大岛收回，实时时间副岛同时滑进迷你岛位
                    }
                    else
                    {
                        hh = false; ae = islandW; an = islandH; ao = islandY; gw = NOTCH_WIDTH; gh = NOTCH_HEIGHT; gy = NOTCH_Y; gJ = 12;
                        vv0 = vv; vt = 1.0f; oo = 0; nt = true; sf0 = sf; sf1 = 0.0f; islandMode = MODE_TO_MINI;
                    }
                }   // 迷你岛开着 → 直接缩成迷你岛
                else         { islandMode = MODE_BIG_OUT; P = 0; }               // 否则照常收回
                R = now;
            }
            LONGLONG remain = hideAtMs - NowMs();
            if (remain < 1) remain = 1;
            if (remain > 60000) remain = 60000;
            wait = (DWORD)remain;
            // 播放器定格时 hideAtMs 被顶到 10 分钟后，不能让循环一口气睡 60 秒 ——
            // 那样下面那行提示就没法淡出了。提示还在淡的时候 60ms 一拍，淡完降到 500ms。
            if (ply)
            {
                DWORD pw = (ww > 0 || bgmPause) ? 60 : 500;   // 暂停时要盯 5 秒的自动关闭
                if (wait > pw) wait = pw;
            }
            // 天空里有"要动的东西"（雨雪在下、星星在闪）→ 岛显示期间就一直重绘，
            // 不能停在某一帧（我明确："下雨在大岛的时候要一直播放，不是到某一帧就停下"）。
            // 播放器岛是长驻（10 分钟）不跟这个 25fps 跑，省 CPU。
            // 2026-11-11：原来 wait=40（25fps），太阳走起来是一跳一跳的，尤其没有云的时候特别明显。
            // 天空动画（日出→现在）只有 3.6 秒，这期间按 60fps 跑，之后自然回落到下面的等待。
            if (!ply && (SkyAnimating() || sky.rainy || g_flipAnyBig))
            {
                UpdateIslandDisplay(hMain, 1.0f, 255);
                // 2026-11-11 我定的档位：
                //   天空动画 42fps（24ms）—— 再高没必要
                //   雨雪 25fps、云 25fps（不动，我说云别改）
                //   只有星星闪的时候 20fps（50ms，星星闪得慢，25 是浪费）
                //   2026-11-23 加最高档：分钟电表翻页中 60fps（滚完回各档）
                if (g_flipAnyBig)              wait = 16;
                else if (SkyAnimating())       wait = 24;
                else if (sky.nDrop > 0)        wait = 40;
                else if (sky.cloudAmp > 0.02)  wait = 40;
                else                           wait = 50;
            }
            // 播放器岛常驻 10 分钟，但底部音波要动 —— 60ms 一帧足够（缓慢律动），别按 25fps 烧 CPU
            else if (ply && bgmPlay && !bgmPause) { UpdateIslandDisplay(hMain, 1.0f, 255); wait = 16; }   // 60fps：40ms 看着像一跳一跳
        }
        else if (islandMode == MODE_MINI_HOLD)
        {
            // 有副岛时线性下沉（跟 NOTCH_HOLD 同一套 g_notchDrop，基准不同）
            {
                // 2026-11-29 用户：有副岛也不下沉，倒计时保持正常高度
                double dropTgt = 0.0;
                const double dstep = 0.08;
                if (g_notchDrop < dropTgt) { g_notchDrop += dstep; if (g_notchDrop > dropTgt) g_notchDrop = dropTgt; }
                else if (g_notchDrop > dropTgt) { g_notchDrop -= dstep; if (g_notchDrop < dropTgt) g_notchDrop = dropTgt; }
                islandY = ISLAND_FINAL_Y + (int)(g_notchDrop * 8.0 + 0.5);   // 基准20 + 最多16px
            }
            MiniHoldTick();          // 常驻小岛：倒计时刷新 / 长按判定 / 提示淡入淡出
            // ★ 2026-11-23 修"天气特别卡（几乎每秒渲染一次）"：这分支原来只在 MiniHoldTick
            //   的秒拍上重绘 —— 雨雪云在小岛/倒计时上一秒一跳（雨丝位置只在重绘时推进，
            //   实测雨+预览岛 8 秒只画 56 帧，大岛同场景是 288 帧）。
            //   现在天空里有会动的东西就跟大岛一样连续重绘（大岛 11-11 起就这么干）。
            //   注意不含 SkyAnimating —— 迷你岛不演日出动画（SkyTauNow 直接取当前帧），别白烧。
            //   g_flipT0Cd = 倒计时翻页中 → 60fps 让电表滚丝滑，滚完回秒拍。
            if (!ply && (sky.rainy || g_flipAnyCd))
            {
                UpdateIslandDisplay(hMain, 1.0f, 255);
                if (g_flipAnyCd)                  wait = 16;   // 翻页中 60fps
                else if (sky.nDrop > 0)           wait = 40;   // 雨雪 25fps
                else if (sky.cloudAmp > 0.02)     wait = 40;   // 云 25fps
                else                              wait = 50;   // 星星微闪 20fps
            }
            else wait = 33;
        }
        else if (islandMode == MODE_NOTCH_HOLD)
        {
            // 2026-11-21 用户：有副岛时迷你岛要【线性动画】往下沉，不是钉在顶上。
            // 原来这里硬写 islandY = NOTCH_Y，把 NotchHoldTick 里算的 g_notchDrop 覆盖掉了。
            double dropTgt = 0.0;
#ifdef PROG_TEST
            dropTgt = 1.0;
#else
            { LONGLONG ps0=0, pe0=0;
              if (ClassInProgress(&ps0, &pe0) && pe0 > ps0) dropTgt = 1.0; }
#endif
            // 2026-11-29 用户：有副岛也不额外下沉（保持正常高度）
            const double dstep = 0.08;                  // 每 tick 走 8% → 约 400ms 线性沉下去
            if (g_notchDrop < dropTgt) { g_notchDrop += dstep; if (g_notchDrop > dropTgt) g_notchDrop = dropTgt; }
            else if (g_notchDrop > dropTgt) { g_notchDrop -= dstep; if (g_notchDrop < dropTgt) g_notchDrop = dropTgt; }

            islandW = sp ? SUPER_WIDTH : NOTCH_WIDTH;
            islandH = sp ? SUPER_HEIGHT : NOTCH_HEIGHT;
            islandY = sp ? SUPER_Y : (NOTCH_Y + (int)(g_notchDrop * 9.0 + 0.5));
            islandX = (B - islandW) / 2; sf = 0.0f;
            NotchHoldTick();         // 迷你岛：分钟跳变重绘 + 静止够久降半透明
            // ★ 同 MINI_HOLD（2026-11-23）：常驻迷你岛的雨雪/星星/云也要动 ——
            //   原来只在分钟跳变时重绘，下雨天雨丝整分钟冻住不动。
            //   g_flipT0Big = 分钟翻页中 → 60fps 让电表滚丝滑。
            if (!ply && (sky.rainy || g_flipAnyBig))
            {
                UpdateIslandDisplay(hMain, 1.0f, 255);
                if (g_flipAnyBig)                 wait = 16;   // 翻页中 60fps
                else if (sky.nDrop > 0)           wait = 40;
                else if (sky.cloudAmp > 0.02)     wait = 40;
                else                              wait = 50;
            }
            else wait = 33;
        }

        // 2026-11-13 课表三段流程的第 ② 步：到点了就弹「下节课是 XXX」。
        // 放在这里而不是 MiniHoldTick —— 下课那会儿还是大岛（MODE_BIG_HOLD），MiniHoldTick 不跑。
        if (g_schedPopupAt)
        {
            LONGLONG left = g_schedPopupAt - NowMs();
            if (left <= 0)
            {
                g_schedPopupAt = 0;
                ShowScheduleIsland();
                wait = 33;
            }
            else if (left < (LONGLONG)wait) wait = (DWORD)left;   // 别一觉睡过头
        }

#ifdef PERF_LOG
        LONGLONG _pfWait = PerfUs();
#endif
        DWORD rr = MsgWaitForMultipleObjects(0, NULL, FALSE, wait, QS_ALLINPUT);
#ifdef PERF_LOG
        if (wait <= 100)
        {
            char d[80]; LONGLONG realUs = PerfUs() - _pfWait;
            sprintf_s(d, "want=%lu real=%.2fms", wait, realUs / 1000.0);
            PerfLogW("jitter", realUs - (LONGLONG)wait * 1000, d);
        }
#endif
        if (rr == WAIT_TIMEOUT) continue;

        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT) { running = false; break; }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    Cleanup();
    return (int)msg.wParam;
}
