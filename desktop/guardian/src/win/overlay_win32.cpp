// Guardian PC - a normal Windows window that floats above the game, with mouse
// and keyboard controls (no console, no command line).
//
// Safety notes that matter: the program only opens the process you pick in the
// left list, only reads/writes that process's own memory, never touches files,
// the registry, services or autostart, and makes no network calls.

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
#include <windowsx.h>

#if GUARDIAN_HAVE_OLEACC
#include <oleacc.h>
#include <oleauto.h>
#endif

#include <cstdlib>
#include <string>
#include <vector>

#include "guardian/process.h"
#include "guardian/session.h"
#include "ui/layout.h"

namespace {

constexpr int kHotkeyToggle = 1;
constexpr int kHotkeyPick = 2;
constexpr UINT_PTR kAutoChangeTimer = 2;
// MinGW's wingdi.h has no CLR_NONE, so the "no fill" colour is ours.
constexpr COLORREF kNoFill = 0xFFFFFFFFu;
constexpr UINT kRefreshTimer = 1;
constexpr int kPadding = 6;

struct AppState {
    guardian::Session session;
    guardian::ui::UiState ui;
    guardian::ui::UiModel model;
    std::vector<guardian::ProcessEntry> processes;
    std::string message;
    HFONT font = nullptr;
    HWND window = nullptr;
    bool processesLoaded = false;
    ULONGLONG autoChangeAt = 0;
};

AppState g_app;

std::wstring widen(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return L"";
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

void reloadProcesses() {
    std::string error;
    g_app.processes = guardian::Target::list(&error);
    g_app.processesLoaded = true;
    if (!error.empty() && g_app.message.empty()) g_app.message = error;
}

void rebuild() {
    RECT client{};
    if (g_app.window) GetClientRect(g_app.window, &client);
    const int width = client.right > 0 ? client.right : guardian::ui::kDefaultWidth;
    const int height = client.bottom > 0 ? client.bottom : guardian::ui::kDefaultHeight;
    g_app.model = guardian::ui::buildUi(g_app.session, g_app.ui, g_app.processes, g_app.message,
                                        width, height);
}

void applyWindowShape(HWND window) {
    RECT current{};
    GetWindowRect(window, &current);
    const int width = g_app.ui.collapsed ? guardian::ui::kBarWidth : guardian::ui::kDefaultWidth;
    const int height = g_app.ui.collapsed ? guardian::ui::kBarHeight : guardian::ui::kDefaultHeight;
    SetWindowPos(window, HWND_TOPMOST, current.left, current.top, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    rebuild();
    InvalidateRect(window, nullptr, FALSE);
}

// Takes the number from the window under the mouse. Works for programs that
// expose text through MSAA (launchers, emulators, editors); games that draw
// their own text in DirectX do not, and then we say so honestly.
bool pickNumberUnderCursor(std::string* number, std::string* why) {
#if !GUARDIAN_HAVE_OLEACC
    (void) number;
    if (why) {
        *why = "чтение числа под курсором не поддерживается в этой сборке - впиши число руками";
    }
    return false;
#else
    POINT cursor{};
    GetCursorPos(&cursor);
    IAccessible* accessible = nullptr;
    VARIANT child{};
    VariantInit(&child);
    HRESULT hr = AccessibleObjectFromPoint(cursor, &accessible, &child);
    if (FAILED(hr) || !accessible) {
        if (why) {
            *why = "игра рисует текст сама - прочитать его не получилось, впиши число руками";
        }
        return false;
    }
    std::string text;
    auto append = [&text](BSTR value) {
        if (!value) return;
        const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
        if (size > 1) {
            std::string buffer(static_cast<std::size_t>(size - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, value, -1, buffer.data(), size, nullptr, nullptr);
            text += buffer;
        }
        SysFreeString(value);
    };
    BSTR name = nullptr;
    if (SUCCEEDED(accessible->get_accName(child, &name))) append(name);
    BSTR value = nullptr;
    if (SUCCEEDED(accessible->get_accValue(child, &value))) append(value);
    accessible->Release();
    VariantClear(&child);

    if (!guardian::extractNumber(text, number)) {
        if (why) *why = "под курсором нет числа - наведи на число в окне игры";
        return false;
    }
    return true;
#endif
}

// Runs one command through the session and keeps the first line as the message.
void runCommand(const std::string& command) {
    if (command.empty()) return;
    const std::string output = g_app.session.execute(command);
    if (output == "[quit]") {
        PostMessageW(g_app.window, WM_CLOSE, 0, 0);
        return;
    }
    if (!output.empty()) {
        std::string first = output.substr(0, output.find('\n'));
        g_app.message = first;
    }
    rebuild();
    InvalidateRect(g_app.window, nullptr, FALSE);
}

void focusField(int field) {
    g_app.ui.focus = field;
    rebuild();
    InvalidateRect(g_app.window, nullptr, FALSE);
}

void clickAt(int x, int y) {
    const guardian::ui::Widget* widget = guardian::ui::hitTest(g_app.model, x, y);
    if (!widget) return;
    // Copy: running a command rebuilds the widget list under our feet.
    const std::string action = widget->action;

    if (action.rfind("focus:", 0) == 0) {
        focusField(action == "focus:filter" ? 1 : action == "focus:value" ? 2 : 3);
        return;
    }
    if (action == "refresh") {
        reloadProcesses();
        g_app.message = "Список процессов обновлён";
        rebuild();
        InvalidateRect(g_app.window, nullptr, FALSE);
        return;
    }
    if (action == "watch") {
        g_app.session.setWatch(!g_app.session.watchEnabled());
        g_app.message = g_app.session.watchEnabled()
                            ? "слежение включено: адреса, где число уже не " +
                                  g_app.session.lastScanValue() + ", выпадут сами"
                            : "слежение выключено";
        rebuild();
        InvalidateRect(g_app.window, nullptr, FALSE);
        return;
    }
    if (action == "autochanged") {
        if (!g_app.session.scanner().hasSession()) {
            runCommand("scan any");
            g_app.message = "снимок сделан: измени число в игре, через секунду покажу что поменялось";
        } else {
            runCommand("next chg");
        }
        g_app.autoChangeAt = GetTickCount64() + 1200;
        SetTimer(g_app.window, kAutoChangeTimer, 1200, nullptr);
        return;
    }
    if (action == "pick") {
        std::string number;
        std::string why;
        if (pickNumberUnderCursor(&number, &why)) {
            g_app.ui.valueText = number;
            g_app.message = "взял число " + number + " из окна под курсором";
            runCommand("scan " + number);
        } else {
            g_app.message = why;
            rebuild();
            InvalidateRect(g_app.window, nullptr, FALSE);
        }
        return;
    }
    if (action == "collapse" || action == "expand") {
        g_app.ui.collapsed = action == "collapse";
        applyWindowShape(g_app.window);
        return;
    }
    if (action.rfind("select:", 0) == 0) {
        g_app.ui.selectedHit =
            std::atoi(action.substr(std::string("select:").size()).c_str());
        rebuild();
        InvalidateRect(g_app.window, nullptr, FALSE);
        return;
    }
    const std::string command = guardian::ui::actionToCommand(action, g_app.session, g_app.ui);
    if (!command.empty()) {
        runCommand(command);
        return;
    }
    if (action == "quit") runCommand("quit");
}

COLORREF kindColour(guardian::ui::WidgetKind kind, bool selected, bool hovered) {
    using guardian::ui::WidgetKind;
    switch (kind) {
        case WidgetKind::Button:
        case WidgetKind::ToggleButton:
            if (selected) return RGB(52, 104, 178);
            return hovered ? RGB(66, 66, 66) : RGB(52, 52, 52);
        case WidgetKind::HitRow:
        case WidgetKind::ProcessRow:
        case WidgetKind::FrozenRow:
            return selected ? RGB(44, 86, 146) : RGB(30, 30, 30);
        case WidgetKind::Input:
            return RGB(40, 40, 40);
        case WidgetKind::Panel:
            return RGB(22, 22, 22);
        case WidgetKind::Label:
        default:
            return kNoFill;
    }
}

void draw(HDC dc, int width, int height) {
    HBRUSH background = CreateSolidBrush(RGB(16, 16, 16));
    RECT all{0, 0, width, height};
    FillRect(dc, &all, background);
    DeleteObject(background);

    SetBkMode(dc, TRANSPARENT);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, g_app.font));

    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(g_app.window, &cursor);

    for (const guardian::ui::Widget& widget : g_app.model.widgets) {
        const bool hovered = widget.rect.contains(cursor.x, cursor.y);
        RECT box{widget.rect.x, widget.rect.y, widget.rect.x + widget.rect.w,
                 widget.rect.y + widget.rect.h};
        const COLORREF fill = kindColour(widget.kind, widget.selected, hovered);
        if (fill != kNoFill) {
            HBRUSH brush = CreateSolidBrush(fill);
            FillRect(dc, &box, brush);
            DeleteObject(brush);
        }

        RECT text = box;
        text.left += kPadding;
        text.right -= 2;
        COLORREF colour = RGB(214, 214, 214);
        if (widget.kind == guardian::ui::WidgetKind::Label) {
            colour = widget.rect.y < 30 ? RGB(130, 185, 255) : RGB(170, 170, 170);
        } else if (widget.kind == guardian::ui::WidgetKind::Input) {
            colour = RGB(235, 235, 235);
        } else if (widget.selected) {
            colour = RGB(255, 255, 255);
        }
        SetTextColor(dc, colour);
        DrawTextW(dc, widen(widget.label).c_str(), -1, &text,
                  DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);

        const int widgetFocus = widget.action == "focus:filter"   ? 1
                                : widget.action == "focus:value"  ? 2
                                : widget.action == "focus:replace" ? 3
                                                                  : 0;
        if (widget.kind == guardian::ui::WidgetKind::Input && widgetFocus != 0 &&
            g_app.ui.focus == widgetFocus) {
            HBRUSH border = CreateSolidBrush(RGB(96, 150, 226));
            FrameRect(dc, &box, border);
            DeleteObject(border);
        }
    }

    SelectObject(dc, oldFont);
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            g_app.window = window;
            g_app.font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            if (!g_app.font) g_app.font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

            RegisterHotKey(window, kHotkeyToggle, MOD_NOREPEAT, VK_INSERT);
            RegisterHotKey(window, kHotkeyPick, MOD_NOREPEAT, VK_F7);
            SetTimer(window, kRefreshTimer, 500, nullptr);

            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            const int width = guardian::ui::kDefaultWidth;
            const int height = guardian::ui::kDefaultHeight;
            SetWindowPos(window, HWND_TOPMOST, work.left + 40, work.top + 30, width, height,
                         SWP_SHOWWINDOW);

            reloadProcesses();
            g_app.message = "1) выбери процесс слева  2) тип значения  3) введи число и нажми «Найти»";
            rebuild();
            ShowWindow(window, SW_SHOW);
            SetForegroundWindow(window);
            SetFocus(window);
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
            draw(memory, client.right, client.bottom);
            BitBlt(dc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
            SelectObject(memory, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(memory);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN: {
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            const guardian::ui::Widget* widget = guardian::ui::hitTest(g_app.model, x, y);
            if (widget && widget->kind == guardian::ui::WidgetKind::Label && y < 30) {
                ReleaseCapture();
                SendMessageW(window, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }
            clickAt(x, y);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT cursor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(window, &cursor);
            guardian::ui::scrollBy(&g_app.ui, g_app.model, cursor.x, cursor.y,
                                   GET_WHEEL_DELTA_WPARAM(wParam));
            rebuild();
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        case WM_CHAR: {
            const wchar_t ch = static_cast<wchar_t>(wParam);
            std::string* field = g_app.ui.focus == 1   ? &g_app.ui.processFilter
                                 : g_app.ui.focus == 2 ? &g_app.ui.valueText
                                 : g_app.ui.focus == 3 ? &g_app.ui.replaceText
                                                       : nullptr;
            if (!field) return 0;
            if (ch == L'\r') {
                if (g_app.ui.focus == 2) runCommand("scan " + g_app.ui.valueText);
            } else if (ch == L'\b') {
                if (!field->empty()) field->pop_back();
            } else if (ch >= 32 && ch < 127 && field->size() < 64) {
                field->push_back(static_cast<char>(ch));
            } else {
                return 0;
            }
            rebuild();
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN: {
            switch (wParam) {
                case VK_ESCAPE:
                    g_app.ui.collapsed = true;
                    applyWindowShape(window);
                    return 0;
                case VK_F7: {
                    std::string number;
                    std::string why;
                    if (pickNumberUnderCursor(&number, &why)) {
                        g_app.ui.valueText = number;
                        runCommand("scan " + number);
                    } else {
                        g_app.message = why;
                        rebuild();
                        InvalidateRect(g_app.window, nullptr, FALSE);
                    }
                    return 0;
                }
                case VK_F5:
                    reloadProcesses();
                    rebuild();
                    InvalidateRect(window, nullptr, FALSE);
                    return 0;
                case VK_DELETE: {
                    if (g_app.ui.focus == 1) g_app.ui.processFilter.clear();
                    if (g_app.ui.focus == 2) g_app.ui.valueText.clear();
                    if (g_app.ui.focus == 3) g_app.ui.replaceText.clear();
                    rebuild();
                    InvalidateRect(window, nullptr, FALSE);
                    return 0;
                }
                default:
                    return 0;
            }
        }
        case WM_HOTKEY: {
            if (wParam == kHotkeyPick) {
                std::string number;
                std::string why;
                if (pickNumberUnderCursor(&number, &why)) {
                    g_app.ui.valueText = number;
                    runCommand("scan " + number);
                } else {
                    g_app.message = why;
                    rebuild();
                    InvalidateRect(window, nullptr, FALSE);
                }
                return 0;
            }
            if (wParam == kHotkeyToggle) {
                // Insert folds the window into the small bar and back.
                g_app.ui.collapsed = !g_app.ui.collapsed;
                applyWindowShape(window);
                if (!g_app.ui.collapsed) {
                    SetForegroundWindow(window);
                    SetFocus(window);
                }
            }
            return 0;
        }
        case WM_TIMER: {
            if (wParam == kAutoChangeTimer) {
                KillTimer(window, kAutoChangeTimer);
                if (GetTickCount64() >= g_app.autoChangeAt) {
                    runCommand("next chg");
                    g_app.message += "  (нажми «Искать изменение» ещё раз, чтобы сузить)";
                }
                return 0;
            }
            if (wParam == kRefreshTimer && IsWindowVisible(window)) {
                if (g_app.session.canTickWatch()) {
                    std::string note;
                    g_app.session.tickWatch(&note);
                    if (!note.empty()) g_app.message = note;
                }
                rebuild();
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        case WM_CLOSE:
            g_app.session.execute("quit");
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            UnregisterHotKey(window, kHotkeyToggle);
            UnregisterHotKey(window, kHotkeyPick);
            KillTimer(window, kRefreshTimer);
            g_app.session.freezer().stop();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wParam, lParam);
    }
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    SetProcessDPIAware();
    // Needed for reading the text under the cursor through MSAA.
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.lpszClassName = L"GuardianPCOverlay";
    if (!RegisterClassExW(&windowClass)) {
        MessageBoxW(nullptr, L"Не удалось создать окно Guardian PC", L"Guardian PC",
                    MB_ICONERROR);
        return 1;
    }

    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                                  windowClass.lpszClassName, L"Guardian PC", WS_POPUP,
                                  CW_USEDEFAULT, CW_USEDEFAULT, guardian::ui::kDefaultWidth,
                                  guardian::ui::kDefaultHeight, nullptr, nullptr, instance,
                                  nullptr);
    if (!window) {
        MessageBoxW(nullptr, L"Не удалось создать окно Guardian PC", L"Guardian PC", MB_ICONERROR);
        return 1;
    }
    SetLayeredWindowAttributes(window, 0, 244, LWA_ALPHA);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    CoUninitialize();
    return 0;
}
