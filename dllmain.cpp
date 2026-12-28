#define _USE_MATH_DEFINES
#include <windows.h>
#include <commctrl.h>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <cstring>

#pragma comment(lib, "comctl32.lib")

// ---- НАСТРОЙКИ И СОСТОЯНИЕ ПЛАГИНА ----
static bool g_enabled = true;
static int  g_intensity = 70; // 0..100 (глубина эффекта радио)
static HWND g_hwndConfig = nullptr;
static HINSTANCE g_hInst = nullptr;

// Состояние фильтров (Left, Right)
static float g_lpState[2] = {0.0f, 0.0f};
static float g_hpState[2] = {0.0f, 0.0f};
static float g_hpPrevIn[2] = {0.0f, 0.0f};

// Таймер помех (примерно раз в минуту)
static int   g_samplesUntilNoise = 44100 * 50;
static int   g_noiseSamplesLeft = 0;
static int   g_noiseTotalSamples = 1;

// Данные для визуализатора (12 столбиков) и бегущей строки
static const int NUM_BARS = 12;
static float g_barLevels[NUM_BARS] = {0};
static float g_currentBass = 0.0f;
static float g_currentMid  = 0.0f;
static int   g_marqueeOffset = 0;
static const char* g_marqueeText = "CAR RADIO FM  ::  LO-FI MODE  ::  LIVE SIGNAL   ";

// Цвета под твой скин (мятно-бирюзовый + белый)
static HBRUSH g_hBrushBg = nullptr;
static COLORREF g_colBg   = RGB(115, 215, 200);
static COLORREF g_colText = RGB(255, 255, 255);
static COLORREF g_colBar  = RGB(220, 255, 248);

// ---- СТРУКТУРЫ WINAMP/AIMP DSP SDK ----
typedef struct winampDSPModule {
    const char *description;
    HWND hwndParent;
    HINSTANCE hDllInstance;
    void (*Config)(struct winampDSPModule *this_mod);
    int  (*Init)(struct winampDSPModule *this_mod);
    int  (*ModifySamples)(struct winampDSPModule *this_mod, short int *samples, int numsamples, int bps, int nch, int srate);
    void (*Quit)(struct winampDSPModule *this_mod);
    void *userData;
} winampDSPModule;

typedef struct {
    int version;
    const char *description;
    winampDSPModule* (*getModule)(int which);
} winampDSPHeader;

// ---- ИДЕНТИФИКАТОРЫ ЭЛЕМЕНТОВ ----
#define ID_CHK_ENABLE 101
#define ID_SLIDER_INT 102
#define ID_BTN_CLOSE  103
#define ID_TIMER_ANIM 1

// ---- ОКНО НАСТРОЕК (СКРУГЛЁННОЕ + ПОЛУПРОЗРАЧНОЕ + ВИЗУАЛИЗАТОР) ----
LRESULT CALLBACK ConfigWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_hBrushBg = CreateSolidBrush(g_colBg);
        HFONT hFont = CreateFontA(15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
            DEFAULT_PITCH | FF_SWISS, "Segoe UI");

        // Скруглённые углы (радиус 20px)
        HRGN rgn = CreateRoundRectRgn(0, 0, 270, 165, 20, 20);
        SetWindowRgn(hwnd, rgn, TRUE);

        // Полупрозрачность (215 из 255 ≈ 84%)
        SetLayeredWindowAttributes(hwnd, 0, 215, LWA_ALPHA);

        // Кнопка закрытия "x"
        HWND hClose = CreateWindowA("BUTTON", "x",
            WS_VISIBLE | WS_CHILD | BS_FLAT,
            238, 8, 22, 22, hwnd, (HMENU)ID_BTN_CLOSE, g_hInst, nullptr);
        SendMessage(hClose, WM_SETFONT, (WPARAM)hFont, TRUE);

        // Чекбокс ВКЛ/ВЫКЛ
        HWND hChk = CreateWindowA("BUTTON", g_enabled ? "Радио в машине: ВКЛ" : "Радио в машине: ВЫКЛ",
            WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX,
            18, 14, 210, 24, hwnd, (HMENU)ID_CHK_ENABLE, g_hInst, nullptr);
        SendMessage(hChk, BM_SETCHECK, g_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessage(hChk, WM_SETFONT, (WPARAM)hFont, TRUE);

        // Подпись и ползунок
        HWND hLbl = CreateWindowA("STATIC", "Приглушение:",
            WS_VISIBLE | WS_CHILD,
            18, 98, 120, 18, hwnd, nullptr, g_hInst, nullptr);
        SendMessage(hLbl, WM_SETFONT, (WPARAM)hFont, TRUE);

        HWND hSlider = CreateWindowA(TRACKBAR_CLASSA, "",
            WS_VISIBLE | WS_CHILD | TBS_HORZ | TBS_NOTICKS,
            14, 118, 240, 28, hwnd, (HMENU)ID_SLIDER_INT, g_hInst, nullptr);
        SendMessage(hSlider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendMessage(hSlider, TBM_SETPOS, TRUE, g_intensity);

        // Таймер для анимации эквалайзера и бегущей строки (~30 FPS)
        SetTimer(hwnd, ID_TIMER_ANIM, 33, nullptr);
        break;
    }
    case WM_TIMER: {
        if (wParam == ID_TIMER_ANIM) {
            // Двигаем бегущую строку
            g_marqueeOffset += 2;
            if (g_marqueeOffset > 280) g_marqueeOffset = 0;

            // Обновляем столбики эквалайзера на основе уровня звука
            for (int i = 0; i < NUM_BARS; ++i) {
                float energy = (i < 4) ? g_currentBass : g_currentMid;
                float jitter = 0.7f + ((float)(std::rand() % 60) / 100.0f);
                float target = g_enabled ? (energy * jitter * 1.4f) : (energy * 0.4f);
                if (target > 1.0f) target = 1.0f;
                // Плавное падение
                if (target > g_barLevels[i])
                    g_barLevels[i] = target;
                else
                    g_barLevels[i] *= 0.80f;
            }
            // Слегка затухаем исходные пики
            g_currentBass *= 0.85f;
            g_currentMid  *= 0.85f;

            // Перерисовываем только зону визуализатора и бегущей строки
            RECT rcVis = { 18, 44, 252, 92 };
            InvalidateRect(hwnd, &rcVis, FALSE);
        }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);

        // 1. Фон внутри зоны визуализатора (чтобы не мерцало)
        RECT rcVis = { 18, 44, 252, 92 };
        FillRect(hdc, &rcVis, g_hBrushBg);

        // 2. Квадратики/столбики эквалайзера ЗА бегущей строкой
        HBRUSH hBarBrush = CreateSolidBrush(g_colBar);
        int barW = 14;
        int gap = 5;
        int baseBottom = 88;
        int maxH = 38;
        for (int i = 0; i < NUM_BARS; ++i) {
            int h = (int)(g_barLevels[i] * maxH);
            if (h < 3) h = 3;
            int x = 20 + i * (barW + gap);
            RECT rBar = { x, baseBottom - h, x + barW, baseBottom };
            FillRect(hdc, &rBar, hBarBrush);
        }
        DeleteObject(hBarBrush);

        // 3. Бегущая строка поверх эквалайзера
        HRGN clipRgn = CreateRectRgn(18, 44, 252, 92);
        SelectClipRgn(hdc, clipRgn);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(255, 255, 255));
        HFONT hMarqueeFont = CreateFontA(16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
            DEFAULT_PITCH | FF_SWISS, "Consolas");
        HFONT oldFont = (HFONT)SelectObject(hdc, hMarqueeFont);

        int textLen = (int)std::strlen(g_marqueeText);
        TextOutA(hdc, 240 - g_marqueeOffset, 58, g_marqueeText, textLen);
        TextOutA(hdc, 240 - g_marqueeOffset + 280, 58, g_marqueeText, textLen);

        SelectObject(hdc, oldFont);
        DeleteObject(hMarqueeFont);
        SelectClipRgn(hdc, nullptr);
        DeleteObject(clipRgn);

        // 4. Тонкая белая обводка по краю всего окна
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
        HPEN oldPen = (HPEN)SelectObject(hdc, pen);
        HBRUSH oldBrush = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
        RoundRect(hdc, 1, 1, 269, 164, 20, 20);
        SelectObject(hdc, oldBrush);
        SelectObject(hdc, oldPen);
        DeleteObject(pen);

        EndPaint(hwnd, &ps);
        break;
    }
    case WM_NCHITTEST: {
        // Позволяет таскать окно мышкой за любое пустое место
        LRESULT hit = DefWindowProcA(hwnd, msg, wParam, lParam);
        return (hit == HTCLIENT) ? HTCAPTION : hit;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC hdc = (HDC)wParam;
        SetBkColor(hdc, g_colBg);
        SetTextColor(hdc, g_colText);
        return (LRESULT)g_hBrushBg;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == ID_BTN_CLOSE) {
            DestroyWindow(hwnd);
            g_hwndConfig = nullptr;
        }
        else if (LOWORD(wParam) == ID_CHK_ENABLE) {
            g_enabled = (SendMessage((HWND)lParam, BM_GETCHECK, 0, 0) == BST_CHECKED);
            SetWindowTextA((HWND)lParam, g_enabled ? "Радио в машине: ВКЛ" : "Радио в машине: ВЫКЛ");
        }
        break;
    case WM_HSCROLL:
        if (GetDlgItem(hwnd, ID_SLIDER_INT) == (HWND)lParam) {
            g_intensity = (int)SendMessage((HWND)lParam, TBM_GETPOS, 0, 0);
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        g_hwndConfig = nullptr;
        break;
    case WM_DESTROY:
        KillTimer(hwnd, ID_TIMER_ANIM);
        if (g_hBrushBg) { DeleteObject(g_hBrushBg); g_hBrushBg = nullptr; }
        break;
    default:
        return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
    return 0;
}

void Config(winampDSPModule *this_mod) {
    if (g_hwndConfig) {
        SetForegroundWindow(g_hwndConfig);
        return;
    }
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSA wc = {};
    wc.lpfnWndProc = ConfigWndProc;
    wc.hInstance = g_hInst;
    wc.lpszClassName = "CarRadioDSPClass";
    wc.hbrBackground = CreateSolidBrush(g_colBg);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassA(&wc);

    g_hwndConfig = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED,
        "CarRadioDSPClass", "Car Radio",
        WS_POPUP | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 270, 165,
        this_mod->hwndParent, nullptr, g_hInst, nullptr);
}

int Init(winampDSPModule *this_mod) {
    std::srand((unsigned int)std::time(nullptr));
    g_lpState[0] = g_lpState[1] = 0.0f;
    g_hpState[0] = g_hpState[1] = 0.0f;
    g_hpPrevIn[0] = g_hpPrevIn[1] = 0.0f;
    g_samplesUntilNoise = 44100 * (45 + std::rand() % 30);
    return 0;
}

void Quit(winampDSPModule *this_mod) {
    if (g_hwndConfig) {
        DestroyWindow(g_hwndConfig);
        g_hwndConfig = nullptr;
    }
}

// ---- ОСНОВНАЯ ОБРАБОТКА ЗВУКА И ЗАМЕР БАСОВ ----
int ModifySamples(winampDSPModule *this_mod, short int *samples, int numsamples, int bps, int nch, int srate) {
    if (bps != 16 || nch > 2 || srate <= 0)
        return numsamples;

    float mix = g_intensity / 100.0f;

    float lpCutoff = 3800.0f + (1.0f - mix) * 6000.0f;
    float hpCutoff = 220.0f * mix + 20.0f;

    float dt = 1.0f / (float)srate;
    float rc_lp = 1.0f / (2.0f * (float)M_PI * lpCutoff);
    float alpha_lp = dt / (rc_lp + dt);
    float rc_hp = 1.0f / (2.0f * (float)M_PI * hpCutoff);
    float alpha_hp = rc_hp / (rc_hp + dt);

    float peakBass = 0.0f;
    float peakMid  = 0.0f;

    for (int i = 0; i < numsamples; ++i) {
        float noiseVal = 0.0f;
        if (g_enabled) {
            if (g_noiseSamplesLeft > 0) {
                float progress = 1.0f - (float)g_noiseSamplesLeft / (float)g_noiseTotalSamples;
                float env = std::sin(progress * (float)M_PI);
                float rawNoise = ((float)std::rand() / RAND_MAX) * 2.0f - 1.0f;
                noiseVal = rawNoise * env * 0.045f * mix;
                g_noiseSamplesLeft--;
            } else {
                g_samplesUntilNoise--;
                if (g_samplesUntilNoise <= 0) {
                    g_noiseTotalSamples = (int)(srate * (0.5f + ((float)std::rand() / RAND_MAX) * 1.0f));
                    g_noiseSamplesLeft = g_noiseTotalSamples;
                    g_samplesUntilNoise = srate * (45 + std::rand() % 30);
                }
            }
        }

        for (int ch = 0; ch < nch; ++ch) {
            int idx = i * nch + ch;
            float in = samples[idx] / 32768.0f;

            // Замеряем громкость для квадратиков эквалайзера
            float absIn = std::fabs(in);
            if (absIn > peakBass) peakBass = absIn;
            if (absIn > peakMid)  peakMid = absIn * 0.85f;

            if (!g_enabled) continue;

            // Low-pass (приглушение высоких)
            g_lpState[ch] += alpha_lp * (in - g_lpState[ch]);
            float lpOut = g_lpState[ch];

            // High-pass (срез глубоких басов)
            float hpOut = alpha_hp * (g_hpState[ch] + lpOut - g_hpPrevIn[ch]);
            g_hpPrevIn[ch] = lpOut;
            g_hpState[ch] = hpOut;

            // Лёгкая сатурация + подмешивание помех
            float wet = std::tanh(hpOut * 1.35f) * 0.9f + noiseVal;
            float out = in * (1.0f - mix) + wet * mix;

            if (out > 1.0f) out = 1.0f;
            if (out < -1.0f) out = -1.0f;
            samples[idx] = (short int)(out * 32767.0f);
        }
    }

    if (peakBass > g_currentBass) g_currentBass = peakBass;
    if (peakMid > g_currentMid)   g_currentMid = peakMid;

    return numsamples;
}

static winampDSPModule g_mod = {
    "Car Radio Effect",
    nullptr,
    nullptr,
    Config,
    Init,
    ModifySamples,
    Quit,
    nullptr
};

winampDSPModule* getModule(int which) {
    return (which == 0) ? &g_mod : nullptr;
}

static winampDSPHeader g_hdr = {
    0x20,
    "Car Radio DSP",
    getModule
};

extern "C" __declspec(dllexport) winampDSPHeader* winampDSPGetHeader2() {
    return &g_hdr;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hInst = hModule;
        g_mod.hDllInstance = hModule;
    }
    return TRUE;
}
