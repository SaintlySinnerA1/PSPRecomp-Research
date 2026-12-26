#include "console.hpp"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#endif

namespace vcs {
namespace {

constexpr std::size_t kMaxLogLines = 2000u;

struct ConsoleLog {
    std::mutex mutex;
    std::deque<std::string> lines;
    std::deque<std::string> submitted;
    std::atomic<void (*)()> listener{nullptr};
};

ConsoleLog &console_log() {
    static ConsoleLog log;
    return log;
}

} // namespace

void console_print(const std::string &text) {
    ConsoleLog &log = console_log();
    {
        std::lock_guard<std::mutex> guard(log.mutex);
        std::size_t start = 0u;
        while (true) {
            const std::size_t end = text.find('\n', start);
            std::string line = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::fprintf(stderr, "[console] %s\n", line.c_str());
            log.lines.push_back(std::move(line));
            if (log.lines.size() > kMaxLogLines) log.lines.pop_front();
            if (end == std::string::npos) break;
            start = end + 1u;
        }
    }
    std::fflush(stderr);
    if (void (*listener)() = log.listener.load(std::memory_order_acquire)) listener();
}

void console_printf(const char *format, ...) {
    char buffer[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    console_print(buffer);
}

void console_clear() {
    ConsoleLog &log = console_log();
    {
        std::lock_guard<std::mutex> guard(log.mutex);
        log.lines.clear();
    }
    if (void (*listener)() = log.listener.load(std::memory_order_acquire)) listener();
}

std::vector<std::string> console_lines(std::size_t count, std::size_t skip, std::size_t &total) {
    ConsoleLog &log = console_log();
    std::lock_guard<std::mutex> guard(log.mutex);
    total = log.lines.size();
    const std::size_t end = total - std::min(skip, total);
    const std::size_t begin = end - std::min(count, end);
    return {log.lines.begin() + static_cast<std::ptrdiff_t>(begin), log.lines.begin() + static_cast<std::ptrdiff_t>(end)};
}

void console_set_log_listener(void (*listener)()) { console_log().listener.store(listener, std::memory_order_release); }

void console_submit(const std::string &line) {
    ConsoleLog &log = console_log();
    std::lock_guard<std::mutex> guard(log.mutex);
    log.submitted.push_back(line);
}

bool console_take_submitted(std::string &line) {
    ConsoleLog &log = console_log();
    std::lock_guard<std::mutex> guard(log.mutex);
    if (log.submitted.empty()) return false;
    line = std::move(log.submitted.front());
    log.submitted.pop_front();
    return true;
}

#if defined(_WIN32)
namespace {

constexpr UINT kOverlayRepaint = WM_APP + 1u;
constexpr wchar_t kOverlayClass[] = L"CodedArmsConsoleOverlay";
constexpr BYTE kOverlayAlpha = 225;

struct ConsoleUi {
    HWND owner{nullptr};
    std::atomic<HWND> overlay{nullptr};
    std::atomic<bool> open{false};
    // The WM_CHAR that follows the toggle key is not typed.
    bool swallow_char{false};
    std::string line;
    std::size_t caret{0u};
    std::vector<std::string> history;
    std::size_t history_index{0u};  // == history.size(): the line being typed
    std::string draft;
    std::size_t scroll{0u};
    std::size_t page_lines{10u};
    HFONT font{nullptr};
    int font_pixels{0};
};

ConsoleUi &ui() {
    static ConsoleUi state;
    return state;
}

void request_repaint() {
    // Any thread: the log changed.
    ConsoleUi &state = ui();
    if (!state.open.load(std::memory_order_acquire)) return;
    if (HWND overlay = state.overlay.load(std::memory_order_acquire)) PostMessageW(overlay, kOverlayRepaint, 0, 0);
}

void place_overlay() {
    ConsoleUi &state = ui();
    HWND overlay = state.overlay.load(std::memory_order_relaxed);
    if (overlay == nullptr || state.owner == nullptr) return;
    RECT client{};
    GetClientRect(state.owner, &client);
    POINT origin{0, 0};
    ClientToScreen(state.owner, &origin);
    const int width = std::max(1L, client.right - client.left);
    const int client_height = std::max(1L, client.bottom - client.top);
    const int height = std::max(std::min(client_height, 160), client_height * 45 / 100);
    SetWindowPos(overlay, HWND_TOP, origin.x, origin.y, width, height, SWP_NOACTIVATE);
    const int pixels = std::clamp(client_height / 46, 13, 30);
    if (pixels != state.font_pixels) {
        if (state.font != nullptr) DeleteObject(state.font);
        state.font = CreateFontW(-pixels, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
        state.font_pixels = pixels;
    }
    InvalidateRect(overlay, nullptr, FALSE);
}

COLORREF line_color(const std::string &line) {
    if (line.rfind("] ", 0) == 0) return RGB(120, 200, 255);
    if (line.rfind("error", 0) == 0 || line.rfind("unknown", 0) == 0) return RGB(255, 120, 110);
    return RGB(215, 215, 215);
}

void paint_overlay(HWND overlay) {
    ConsoleUi &state = ui();
    PAINTSTRUCT paint{};
    HDC target = BeginPaint(overlay, &paint);
    RECT client{};
    GetClientRect(overlay, &client);
    const int width = std::max(1L, client.right);
    const int height = std::max(1L, client.bottom);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
    HGDIOBJ old_bitmap = SelectObject(dc, bitmap);
    HBRUSH background = CreateSolidBrush(RGB(10, 12, 16));
    FillRect(dc, &client, background);
    DeleteObject(background);
    HGDIOBJ old_font = SelectObject(dc, state.font != nullptr ? state.font : GetStockObject(ANSI_FIXED_FONT));
    SetBkMode(dc, TRANSPARENT);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    const int line_height = std::max(1, static_cast<int>(metrics.tmHeight) + 2);
    const int pad = std::max(4, line_height / 3);

    // The command line, at the bottom under a rule.
    const int input_y = height - pad - line_height;
    RECT rule{0, input_y - pad / 2 - 1, width, input_y - pad / 2};
    HBRUSH rule_brush = CreateSolidBrush(RGB(70, 90, 120));
    FillRect(dc, &rule, rule_brush);
    const std::string prompt = "] " + state.line;
    SetTextColor(dc, RGB(255, 255, 255));
    TextOutA(dc, pad, input_y, prompt.c_str(), static_cast<int>(prompt.size()));
    SIZE before{};
    GetTextExtentPoint32A(dc, prompt.c_str(), static_cast<int>(2u + state.caret), &before);
    RECT caret{pad + before.cx, input_y + 1, pad + before.cx + 2, input_y + line_height - 2};
    FillRect(dc, &caret, rule_brush);
    DeleteObject(rule_brush);

    // The log above it, newest at the bottom.
    const int log_bottom = input_y - pad;
    const std::size_t visible = static_cast<std::size_t>(std::max(1, (log_bottom - pad) / line_height));
    state.page_lines = std::max<std::size_t>(1u, visible - 1u);
    std::size_t total = 0u;
    const std::vector<std::string> lines = console_lines(visible, state.scroll, total);
    if (state.scroll > total) state.scroll = total;
    int y = log_bottom - static_cast<int>(lines.size()) * line_height;
    for (const std::string &text : lines) {
        SetTextColor(dc, line_color(text));
        // (UTF-8, as all our text; TextOutA would take Windows' own code page.)
        std::wstring wide(text.size(), L'\0');
        wide.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()))));
        TextOutW(dc, pad, y, wide.c_str(), static_cast<int>(wide.size()));
        y += line_height;
    }
    if (state.scroll > 0u) {
        const std::string mark = "-- " + std::to_string(state.scroll) + " newer lines below (PgDn) --";
        SIZE size{};
        GetTextExtentPoint32A(dc, mark.c_str(), static_cast<int>(mark.size()), &size);
        SetTextColor(dc, RGB(255, 210, 120));
        TextOutA(dc, width - pad - size.cx, input_y, mark.c_str(), static_cast<int>(mark.size()));
    }

    BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old_font);
    SelectObject(dc, old_bitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(overlay, &paint);
}

LRESULT CALLBACK overlay_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case kOverlayRepaint:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_PAINT:
        paint_overlay(window);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    default:
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

void redraw() {
    if (HWND overlay = ui().overlay.load(std::memory_order_relaxed)) InvalidateRect(overlay, nullptr, FALSE);
}

void set_open(bool open) {
    ConsoleUi &state = ui();
    if (state.open.exchange(open, std::memory_order_acq_rel) == open) return;
    HWND overlay = state.overlay.load(std::memory_order_relaxed);
    if (overlay == nullptr) return;
    if (open) {
        state.scroll = 0u;
        place_overlay();
        ShowWindow(overlay, SW_SHOWNOACTIVATE);
    } else {
        ShowWindow(overlay, SW_HIDE);
    }
}

void insert_text(const std::string &text) {
    ConsoleUi &state = ui();
    state.line.insert(state.caret, text);
    state.caret += text.size();
}

std::string clipboard_text() {
    std::string text;
    if (!OpenClipboard(ui().owner)) return text;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto *wide = static_cast<const wchar_t *>(GlobalLock(data))) {
            for (const wchar_t *c = wide; *c != L'\0'; ++c) {
                if (*c == L'\r') continue;
                if (*c == L'\n') text += ';';
                else if (*c == L'\t') text += ' ';
                else if (*c >= 0x20 && *c < 0x7F) text += static_cast<char>(*c);
            }
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    while (!text.empty() && text.back() == ';') text.pop_back();
    return text;
}

std::string common_prefix(const std::vector<std::string> &words) {
    if (words.empty()) return {};
    std::string prefix = words.front();
    for (const std::string &word : words) {
        std::size_t n = 0u;
        while (n < prefix.size() && n < word.size() && prefix[n] == word[n]) ++n;
        prefix.resize(n);
    }
    return prefix;
}

void complete() {
    ConsoleUi &state = ui();
    // Completes the word that ends at the caret.
    const std::string head = state.line.substr(0u, state.caret);
    const std::size_t word_start = head.find_last_of(" ;") == std::string::npos ? 0u : head.find_last_of(" ;") + 1u;
    const std::string word = head.substr(word_start);
    const std::vector<std::string> matches = console_completions(head);
    if (matches.empty()) return;
    const std::string prefix = matches.size() == 1u ? matches.front() + " " : common_prefix(matches);
    if (prefix.size() > word.size()) {
        state.line.replace(word_start, word.size(), prefix);
        state.caret = word_start + prefix.size();
    } else {
        std::string list;
        for (std::size_t i = 0; i < matches.size() && i < 40u; ++i) list += (i ? "  " : "") + matches[i];
        if (matches.size() > 40u) list += "  ...";
        console_print(list);
    }
}

void recall_history(int direction) {
    ConsoleUi &state = ui();
    if (state.history.empty()) return;
    if (state.history_index == state.history.size()) state.draft = state.line;
    if (direction < 0 && state.history_index > 0u) --state.history_index;
    else if (direction > 0 && state.history_index < state.history.size()) ++state.history_index;
    state.line = state.history_index == state.history.size() ? state.draft : state.history[state.history_index];
    state.caret = state.line.size();
}

bool is_word(char c) { return c != ' ' && c != ';'; }

bool handle_key(WPARAM key) {
    ConsoleUi &state = ui();
    const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    switch (key) {
    case VK_ESCAPE:
        set_open(false);
        return true;
    case VK_RETURN: {
        const std::string line = state.line;
        if (!line.empty()) {
            if (state.history.empty() || state.history.back() != line) state.history.push_back(line);
            if (state.history.size() > 200u) state.history.erase(state.history.begin());
            console_submit(line);
        }
        state.history_index = state.history.size();
        state.line.clear();
        state.caret = 0u;
        state.scroll = 0u;
        break;
    }
    case VK_BACK:
        if (state.caret > 0u) {
            std::size_t from = state.caret - 1u;
            if (control) {
                while (from > 0u && !is_word(state.line[from])) --from;
                while (from > 0u && is_word(state.line[from - 1u])) --from;
            }
            state.line.erase(from, state.caret - from);
            state.caret = from;
        }
        break;
    case VK_DELETE:
        if (state.caret < state.line.size()) state.line.erase(state.caret, 1u);
        break;
    case VK_LEFT:
        if (state.caret > 0u) {
            --state.caret;
            if (control)
                while (state.caret > 0u && is_word(state.line[state.caret - 1u])) --state.caret;
        }
        break;
    case VK_RIGHT:
        if (state.caret < state.line.size()) {
            ++state.caret;
            if (control)
                while (state.caret < state.line.size() && is_word(state.line[state.caret])) ++state.caret;
        }
        break;
    case VK_HOME:
        state.caret = 0u;
        break;
    case VK_END:
        state.caret = state.line.size();
        break;
    case VK_UP:
        recall_history(-1);
        break;
    case VK_DOWN:
        recall_history(1);
        break;
    case VK_PRIOR:
        state.scroll += state.page_lines;
        break;
    case VK_NEXT:
        state.scroll -= std::min(state.scroll, state.page_lines);
        break;
    case VK_TAB:
        complete();
        break;
    case 'V':
        if (control) insert_text(clipboard_text());
        break;
    case 'L':
        if (control) console_clear();
        break;
    case 'U':
        if (control) {
            state.line.erase(0u, state.caret);
            state.caret = 0u;
        }
        break;
    case VK_F11:
        return false;  // fullscreen still toggles
    default:
        break;
    }
    redraw();
    return true;
}

} // namespace

void console_ui_attach(void *window) {
    ConsoleUi &state = ui();
    state.owner = static_cast<HWND>(window);
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW overlay_class{};
    overlay_class.cbSize = sizeof(overlay_class);
    overlay_class.lpfnWndProc = overlay_procedure;
    overlay_class.hInstance = instance;
    overlay_class.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    overlay_class.lpszClassName = kOverlayClass;
    RegisterClassExW(&overlay_class);
    // Owned by the game window, so it stays above it and minimizes with it;
    // layered for the translucency; never activated, so the game window keeps
    // the keyboard and the console reads its keys from there.
    HWND overlay = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                   kOverlayClass, L"Console", WS_POPUP, 0, 0, 16, 16, state.owner, nullptr,
                                   instance, nullptr);
    if (overlay == nullptr) return;
    SetLayeredWindowAttributes(overlay, 0, kOverlayAlpha, LWA_ALPHA);
    state.overlay.store(overlay, std::memory_order_release);
    console_set_log_listener(request_repaint);
}

bool console_ui_is_open() noexcept { return ui().open.load(std::memory_order_acquire); }

bool console_ui_message(void *window, unsigned message, std::uintptr_t wparam, std::intptr_t lparam) {
    ConsoleUi &state = ui();
    if (state.owner != static_cast<HWND>(window) || state.overlay.load(std::memory_order_relaxed) == nullptr)
        return false;
    const bool open = state.open.load(std::memory_order_relaxed);
    switch (message) {
    case WM_KEYDOWN:
        // ` (the key left of 1 on a US keyboard) or F1 opens and closes it.
        if (wparam == VK_OEM_3 || wparam == VK_F1) {
            if ((lparam & (1 << 30)) == 0) {
                set_open(!open);
                state.swallow_char = wparam == VK_OEM_3;
            }
            return true;
        }
        return open && handle_key(static_cast<WPARAM>(wparam));
    case WM_CHAR:
        if (state.swallow_char) {
            state.swallow_char = false;
            return true;
        }
        if (!open) return false;
        if (wparam >= 0x20u && wparam < 0x7Fu) {
            insert_text(std::string(1u, static_cast<char>(wparam)));
            redraw();
        }
        return true;
    case WM_DEADCHAR:
        state.swallow_char = false;
        return open;
    case WM_MOUSEWHEEL:
        if (!open) return false;
        if (GET_WHEEL_DELTA_WPARAM(wparam) > 0) state.scroll += 3u;
        else state.scroll -= std::min<std::size_t>(state.scroll, 3u);
        redraw();
        return true;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MOUSEMOVE:
        return open;
    case WM_MOVE:
    case WM_SIZE:
        if (open) place_overlay();
        return false;
    default:
        return false;
    }
}

#else

void console_ui_attach(void *) {}
bool console_ui_is_open() noexcept { return false; }
bool console_ui_message(void *, unsigned, std::uintptr_t, std::intptr_t) { return false; }

#endif

} // namespace vcs
