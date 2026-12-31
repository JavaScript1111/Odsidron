// Guardian PC overlay for Windows: an always-on-top console that floats above
// the game, searches the game's memory and keeps frozen values rewritten while
// the game runs. Hotkey: Insert shows/hides it (the game keeps running when the
// overlay is hidden - the freezer writes on its own thread).

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

#include "guardian/session.h"

namespace {

constexpr int kHotkeyToggle = 1;
constexpr int kWindowWidth = 780;
constexpr int kWindowHeight = 460;
constexpr int kPadding = 10;
constexpr UINT kRefreshTimer = 1;

struct OverlayState {
    guardian::Session session;
    std::string input;
    std::vector<std::string> history;
    std::size_t historyCursor = 0;
    int scrollOffset = 0;  // 0 = stick to the newest line
    HFONT font = nullptr;
    int lineHeight = 18;
    bool altTabWindow = false;
    HWND previousFocus = nullptr;
};

OverlayState g_state;

std::wstring widen(const std::string& text) {
    if (text.empty()) return std::wstring();
    int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return L"";
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

int visibleLineCount(const RECT& client) {
    const int usable = static_cast<int>(client.bottom) - kPadding * 2 - g_state.lineHeight * 2;
    return std::max(1, usable / g_state.lineHeight);
}

void appendOutput(const std::string& text) {
    // Session already pushed the text into its scrollback; nothing else to do.
    (void) text;
}

void executeInput(HWND window) {
    if (g_state.input.empty()) return;
    g_state.history.push_back(g_state.input);
    g_state.historyCursor = g_state.history.size();
    g_state.session.execute(g_state.input);
    g_state.input.clear();
    g_state.scrollOffset = 0;
    InvalidateRect(window, nullptr, FALSE);
}

void scroll(HWND window, int delta) {
    const std::size_t total = g_state.session.scrollback().size();
    const int maximum = static_cast<int>(total);
    g_state.scrollOffset = std::max(0, std::min(maximum, g_state.scrollOffset + delta));
    InvalidateRect(window, nullptr, FALSE);
}

void showOverlay(HWND window) {
    g_state.previousFocus = GetForegroundWindow();
    SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(window);
    InvalidateRect(window, nullptr, FALSE);
}

void hideOverlay(HWND window) {
    ShowWindow(window, SW_HIDE);
    if (g_state.previousFocus && IsWindow(g_state.previousFocus)) {
        SetForegroundWindow(g_state.previousFocus);
    }
}

void draw(HDC dc, const RECT& client) {
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;

    HBRUSH background = CreateSolidBrush(RGB(12, 12, 12));
    FillRect(dc, &client, background);
    DeleteObject(background);

    SetBkMode(dc, TRANSPARENT);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, g_state.font));

    // Header: what we are attached to and how many hits are left.
    RECT header{kPadding, kPadding - 2, width - kPadding, kPadding + g_state.lineHeight};
    SetTextColor(dc, RGB(120, 180, 255));
    std::wstring status = L"Guardian PC  |  ";
    status += widen(g_state.session.statusLine());
    DrawTextW(dc, status.c_str(), -1, &header, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);

    RECT rule{kPadding, kPadding + g_state.lineHeight, width - kPadding,
              kPadding + g_state.lineHeight + 1};
    HBRUSH line = CreateSolidBrush(RGB(70, 70, 70));
    FillRect(dc, &rule, line);
    DeleteObject(line);

    const std::deque<std::string>& lines = g_state.session.scrollback();
    const int rows = visibleLineCount(client);
    const int first = std::max(0, static_cast<int>(lines.size()) - rows - g_state.scrollOffset);
    const int last = std::min(static_cast<int>(lines.size()), first + rows);

    int y = kPadding + g_state.lineHeight + 6;
    for (int i = first; i < last; ++i) {
        const std::string& text = lines[static_cast<std::size_t>(i)];
        COLORREF colour = RGB(220, 220, 220);
        if (!text.empty() && text[0] == '>') {
            colour = RGB(255, 200, 90);
        } else if (text.rfind("error:", 0) == 0) {
            colour = RGB(255, 120, 120);
        } else if (text.rfind("frozen", 0) == 0 || text.find("hits") != std::string::npos) {
            colour = RGB(130, 220, 160);
        }
        SetTextColor(dc, colour);
        RECT row{kPadding, y, width - kPadding, y + g_state.lineHeight};
        const std::wstring wide = widen(text);
        DrawTextW(dc, wide.c_str(), -1, &row, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        y += g_state.lineHeight;
    }

    // Input line with a caret.
    const int inputTop = height - kPadding - g_state.lineHeight;
    RECT inputRow{kPadding, inputTop, width - kPadding, inputTop + g_state.lineHeight};
    SetTextColor(dc, RGB(255, 255, 255));
    const std::wstring prompt = L"> " + widen(g_state.input) + L"_";
    DrawTextW(dc, prompt.c_str(), -1, &inputRow, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);

    SetTextColor(dc, RGB(110, 110, 110));
    RECT hint{kPadding, height - kPadding - 2, width - kPadding, height};
    DrawTextW(dc, L"Insert - hide, Enter - run, Up/Down - history, PgUp/PgDn - scroll, Esc - hide",
              -1, &hint, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    SelectObject(dc, oldFont);
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            g_state.font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                       CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
            if (!g_state.font) {
                g_state.font = static_cast<HFONT>(GetStockObject(ANSI_FIXED_FONT));
            }
            HDC dc = GetDC(window);
            HFONT old = static_cast<HFONT>(SelectObject(dc, g_state.font));
            TEXTMETRICW metrics{};
            GetTextMetricsW(dc, &metrics);
            g_state.lineHeight = metrics.tmHeight + metrics.tmExternalLeading;
            SelectObject(dc, old);
            ReleaseDC(window, dc);

            RegisterHotKey(window, kHotkeyToggle, MOD_NOREPEAT, VK_INSERT);
            SetTimer(window, kRefreshTimer, 400, nullptr);

            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            SetWindowPos(window, HWND_TOPMOST, work.left + 40, work.top + 40, kWindowWidth,
                         kWindowHeight, SWP_SHOWWINDOW);
            ShowWindow(window, SW_SHOW);
            SetForegroundWindow(window);
            SetFocus(window);
            g_state.session.execute("status");
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            RECT client{};
            GetClientRect(window, &client);
            HDC memory = CreateCompatibleDC(dc);
            HBITMAP bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
            HBITMAP oldBitmap = static_cast<HBITMAP>(SelectObject(memory, bitmap));
            draw(memory, client);
            BitBlt(dc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
            SelectObject(memory, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(memory);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CHAR: {
            const wchar_t ch = static_cast<wchar_t>(wParam);
            if (ch == L'\r') {
                executeInput(window);
            } else if (ch == L'\b') {
                if (!g_state.input.empty()) g_state.input.pop_back();
                InvalidateRect(window, nullptr, FALSE);
            } else if (ch >= 32 && ch < 127 && g_state.input.size() < 200) {
                g_state.input.push_back(static_cast<char>(ch));
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            switch (wParam) {
                case VK_ESCAPE:
                    hideOverlay(window);
                    return 0;
                case VK_UP:
                    if (g_state.historyCursor > 0) {
                        --g_state.historyCursor;
                        g_state.input = g_state.history[g_state.historyCursor];
                        InvalidateRect(window, nullptr, FALSE);
                    }
                    return 0;
                case VK_DOWN:
                    if (g_state.historyCursor + 1 < g_state.history.size()) {
                        ++g_state.historyCursor;
                        g_state.input = g_state.history[g_state.historyCursor];
                    } else {
                        g_state.historyCursor = g_state.history.size();
                        g_state.input.clear();
                    }
                    InvalidateRect(window, nullptr, FALSE);
                    return 0;
                case VK_PRIOR:
                    scroll(window, visibleLineCount({0, 0, kWindowWidth, kWindowHeight}));
                    return 0;
                case VK_NEXT:
                    scroll(window, -visibleLineCount({0, 0, kWindowWidth, kWindowHeight}));
                    return 0;
                default:
                    return 0;
            }
        }
        case WM_HOTKEY: {
            if (wParam == kHotkeyToggle) {
                if (IsWindowVisible(window)) {
                    hideOverlay(window);
                } else {
                    showOverlay(window);
                }
            }
            return 0;
        }
        case WM_TIMER: {
            if (wParam == kRefreshTimer && IsWindowVisible(window)) {
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            // Drag the overlay around by its header.
            int y = GET_Y_LPARAM(lParam);
            if (y < kPadding + g_state.lineHeight * 2) {
                ReleaseCapture();
                SendMessageW(window, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }
            return 0;
        }
        case WM_DESTROY:
            UnregisterHotKey(window, kHotkeyToggle);
            KillTimer(window, kRefreshTimer);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wParam, lParam);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    windowClass.lpszClassName = L"GuardianPCOverlay";
    if (!RegisterClassExW(&windowClass)) {
        MessageBoxW(nullptr, L"Cannot register the overlay window class", L"Guardian PC",
                    MB_ICONERROR);
        return 1;
    }

    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                                  windowClass.lpszClassName, L"Guardian PC",
                                  WS_POPUP, CW_USEDEFAULT, CW_USEDEFAULT, kWindowWidth,
                                  kWindowHeight, nullptr, nullptr, instance, nullptr);
    if (!window) {
        MessageBoxW(nullptr, L"Cannot create the overlay window", L"Guardian PC", MB_ICONERROR);
        return 1;
    }
    SetLayeredWindowAttributes(window, 0, 235, LWA_ALPHA);

    g_state.session.pushScrollback(
        "Guardian PC is ready: 'list' shows processes, 'open <pid|name>' attaches, "
        "'scan <value>' searches, 'freeze <n> <value>' edits in real time.");

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
