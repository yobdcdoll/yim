#include "candidate_window.h"

#include <algorithm>
#include <string>

namespace yim {

namespace {

constexpr wchar_t kWindowClassName[] = L"YimCandidateWindowClass";
constexpr UINT_PTR kToastTimerId = 1;
constexpr UINT_PTR kFreezeTimerId = 2;
constexpr UINT kToastDurationMs = 800;

constexpr int kSidePadding = 12;
constexpr int kItemPadX = 8;
constexpr int kItemGap = 2;
constexpr int kPagerGap = 8;
constexpr int kPagerArrowWidth = 12;
constexpr int kWindowHeight = 46;
constexpr int kMinWidth = 120;
constexpr int kMinItemWidth = 52;

const COLORREF kColorBackground = RGB(255, 255, 255);
const COLORREF kColorBorder = RGB(196, 201, 211);
const COLORREF kColorMuted = RGB(112, 120, 134);
const COLORREF kColorText = RGB(24, 27, 33);
const COLORREF kColorSelectedBackground = RGB(226, 237, 254);
const COLORREF kColorAccent = RGB(40, 100, 235);
const COLORREF kColorDisabled = RGB(205, 210, 220);

HFONT CreateUiFont(int pixelHeight, int weight, const wchar_t* face) {
    return CreateFontW(-pixelHeight, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

int MeasureTextWidth(HDC dc, HFONT font, const std::wstring& text) {
    if (!dc || !font) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    int width = 0;
    if (!text.empty() && GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size)) {
        width = size.cx;
    }
    SelectObject(dc, old);
    return width;
}

}  // namespace

CandidateWindow::CandidateWindow() = default;

CandidateWindow::~CandidateWindow() {
    Destroy();
}

bool CandidateWindow::IsVisible() const {
    return hwnd_ != nullptr && IsWindowVisible(hwnd_);
}

bool CandidateWindow::EnsureWindow() {
    if (hwnd_) return true;

    static bool classRegistered = false;
    HINSTANCE instance = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&CandidateWindow::WndProc), &instance);
    if (!classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &CandidateWindow::WndProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kWindowClassName;
        if (RegisterClassExW(&wc)) {
            classRegistered = true;
        } else if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        classRegistered = true;
    }

    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, kWindowClassName, L"YIM", WS_POPUP,
                            0, 0, 10, 10, nullptr, nullptr, instance, this);
    if (!hwnd_) return false;

    wordFont_ = CreateUiFont(20, FW_NORMAL, L"Microsoft YaHei UI");
    pageFont_ = CreateUiFont(14, FW_NORMAL, L"Segoe UI");
    numberFont_ = CreateUiFont(13, FW_NORMAL, L"Segoe UI");
    return true;
}

void CandidateWindow::Destroy() {
    if (hwnd_) {
        KillTimer(hwnd_, kToastTimerId);
        KillTimer(hwnd_, kFreezeTimerId);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (wordFont_) { DeleteObject(wordFont_); wordFont_ = nullptr; }
    if (pageFont_) { DeleteObject(pageFont_); pageFont_ = nullptr; }
    if (numberFont_) { DeleteObject(numberFont_); numberFont_ = nullptr; }
    toastMode_ = false;
    itemOffsets_.clear();
    itemWidths_.clear();
    pagerWidth_ = 0;
}

void CandidateWindow::FreezeForCapture(UINT durationMs) {
    if (!hwnd_ || !IsWindowVisible(hwnd_)) return;
    KillTimer(hwnd_, kFreezeTimerId);
    SetTimer(hwnd_, kFreezeTimerId, durationMs, nullptr);
}

void CandidateWindow::Hide() {
    if (!hwnd_) return;
    KillTimer(hwnd_, kToastTimerId);
    KillTimer(hwnd_, kFreezeTimerId);
    ShowWindow(hwnd_, SW_HIDE);
    toastMode_ = false;
}

void CandidateWindow::ComputeCandidateLayout(int* outWidth, int* outHeight) {
    itemOffsets_.clear();
    itemWidths_.clear();
    pagerWidth_ = 0;

    HDC dc = GetDC(hwnd_);
    int numberWidth = 8;
    std::vector<int> naturalWidths;
    naturalWidths.reserve(words_.size());

    if (dc) {
        numberWidth = std::max(6, MeasureTextWidth(dc, numberFont_, L"9"));
        for (const std::wstring& word : words_) {
            const int textWidth = MeasureTextWidth(dc, wordFont_, word);
            const int w = kItemPadX * 2 + numberWidth + 4 + textWidth;
            naturalWidths.push_back(std::max(w, kMinItemWidth));
        }
    } else {
        for (size_t i = 0; i < words_.size(); ++i) naturalWidths.push_back(kMinItemWidth);
    }
    numberColumnWidth_ = numberWidth;

    if (pageCount_ > 1) {
        std::wstring pageText = std::to_wstring(pageIndex_ + 1) + L"/" + std::to_wstring(pageCount_);
        int pageTextWidth = MeasureTextWidth(dc, pageFont_, pageText);
        if (pageTextWidth <= 0) pageTextWidth = 22;
        pagerWidth_ = kPagerArrowWidth + 4 + pageTextWidth + 4 + kPagerArrowWidth;
    }
    if (dc) ReleaseDC(hwnd_, dc);

    int itemsTotal = 0;
    for (int w : naturalWidths) itemsTotal += w;
    itemsTotal += static_cast<int>(naturalWidths.size() > 0 ? (naturalWidths.size() - 1) * kItemGap : 0);

    const int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    const int maxTotal = std::max(220, screenWidth - 32);
    const int fixedWidth = kSidePadding * 2 + (pagerWidth_ > 0 ? pagerWidth_ + kPagerGap : 0);
    const int availableForItems = std::max(100, maxTotal - fixedWidth);

    itemWidths_ = naturalWidths;
    if (itemsTotal > availableForItems) {
        int gaps = static_cast<int>(itemWidths_.size() > 0 ? (itemWidths_.size() - 1) * kItemGap : 0);
        const int budget = std::max(60, availableForItems - gaps);
        int naturalSum = 0;
        for (int w : naturalWidths) naturalSum += w;
        const double scale = naturalSum > 0 ? static_cast<double>(budget) / static_cast<double>(naturalSum) : 1.0;
        int sum = 0;
        for (size_t i = 0; i < itemWidths_.size(); ++i) {
            itemWidths_[i] = std::max(44, static_cast<int>(naturalWidths[i] * scale));
            sum += itemWidths_[i];
        }
        // If minimum widths pushed us over budget, trim the widest items.
        while (sum > budget) {
            size_t widest = 0;
            for (size_t i = 1; i < itemWidths_.size(); ++i) {
                if (itemWidths_[i] > itemWidths_[widest]) widest = i;
            }
            if (itemWidths_[widest] <= 40) break;
            --itemWidths_[widest];
            --sum;
        }
        itemsTotal = sum + gaps;
    }

    int x = kSidePadding;
    itemOffsets_.reserve(itemWidths_.size());
    for (size_t i = 0; i < itemWidths_.size(); ++i) {
        itemOffsets_.push_back(x);
        x += itemWidths_[i] + kItemGap;
    }
    const int contentRight = x - (itemWidths_.empty() ? 0 : kItemGap) +
                             (pagerWidth_ > 0 ? kPagerGap + pagerWidth_ : 0) + kSidePadding;
    if (outWidth) *outWidth = std::max(kMinWidth, contentRight);
    if (outHeight) *outHeight = kWindowHeight;
}

void CandidateWindow::ComputeToastLayout(int* width, int* height) const {
    int textWidth = 36;
    HDC dc = GetDC(hwnd_);
    if (dc) {
        textWidth = MeasureTextWidth(dc, wordFont_, toastText_);
        ReleaseDC(hwnd_, dc);
    }
    if (width) *width = std::max(56, textWidth + 28);
    if (height) *height = 40;
}

void CandidateWindow::PlaceNear(const RECT& anchor, int width, int height, bool preferAbove) {
    int x = anchor.right;
    int y = preferAbove ? (anchor.top - height - 4) : (anchor.bottom + 4);

    POINT reference{anchor.left, anchor.bottom};
    HMONITOR monitor = MonitorFromPoint(reference, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (monitor && GetMonitorInfoW(monitor, &info)) work = info.rcWork;

    const int margin = 8;
    if (x + width > work.right - margin) x = work.right - margin - width;
    if (x < work.left + margin) x = work.left + margin;
    if (y + height > work.bottom - margin) {
        const int above = anchor.top - height - 4;
        y = (above >= work.top + margin) ? above : work.bottom - margin - height;
    }
    if (y < work.top + margin) y = work.top + margin;

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void CandidateWindow::PlaceToastNear(HWND ownerWindow, int width, int height) {
    RECT anchor{0, 0, 0, 0};
    if (ownerWindow && IsWindow(ownerWindow)) {
        GetWindowRect(ownerWindow, &anchor);
        anchor.left += 16;
        anchor.right = anchor.left;
        anchor.top += 48;
        anchor.bottom = anchor.top;
    }
    if (anchor.right == anchor.left && anchor.bottom == anchor.top) {
        POINT cursor{};
        GetCursorPos(&cursor);
        anchor = {cursor.x, cursor.y, cursor.x, cursor.y};
    }
    PlaceNear(anchor, width, height, false);
}

void CandidateWindow::ShowCandidates(const RECT& caretRect, const std::vector<std::wstring>& pageWords,
                                     int selectedInPage, int pageIndex, int pageCount, HWND ownerWindow) {
    (void)ownerWindow;
    if (pageWords.empty()) {
        Hide();
        return;
    }
    if (!EnsureWindow()) return;
    KillTimer(hwnd_, kToastTimerId);
    KillTimer(hwnd_, kFreezeTimerId);
    toastMode_ = false;
    words_ = pageWords;
    selected_ = std::max(0, std::min<int>(selectedInPage, static_cast<int>(words_.size()) - 1));
    pageCount_ = std::max(1, pageCount);
    pageIndex_ = std::max(0, std::min(pageIndex, pageCount_ - 1));

    int w = 0, h = 0;
    ComputeCandidateLayout(&w, &h);
    RECT anchor = caretRect;
    if (anchor.right <= anchor.left && anchor.bottom <= anchor.top) {
        POINT cursor{};
        GetCursorPos(&cursor);
        anchor = {cursor.x, cursor.y, cursor.x, cursor.y};
    }
    PlaceNear(anchor, w, h, false);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
}

void CandidateWindow::ShowToast(const std::wstring& text, HWND ownerWindow) {
    if (!EnsureWindow()) return;
    KillTimer(hwnd_, kFreezeTimerId);
    toastMode_ = true;
    toastText_ = text;
    words_.clear();
    selected_ = 0;
    pageCount_ = 0;
    pageIndex_ = 0;
    int w = 0, h = 0;
    ComputeToastLayout(&w, &h);
    PlaceToastNear(ownerWindow, w, h);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
    SetTimer(hwnd_, kToastTimerId, kToastDurationMs, nullptr);
}

void CandidateWindow::Paint(HDC target, const RECT& client) {
    const int w = client.right - client.left;
    const int h = client.bottom - client.top;
    if (w <= 0 || h <= 0) return;

    HDC memory = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, w, h);
    if (!memory || !bitmap) {
        if (bitmap) DeleteObject(bitmap);
        if (memory) DeleteDC(memory);
        return;
    }
    HGDIOBJ oldBitmap = SelectObject(memory, bitmap);

    HBRUSH background = CreateSolidBrush(kColorBackground);
    FillRect(memory, &client, background);
    DeleteObject(background);

    if (toastMode_) {
        PaintToast(memory, client);
    } else {
        PaintCandidates(memory, client);
    }

    if (!toastMode_ && pageCount_ > 1) {
        PaintPager(memory, client);
    }

    // 1px border.
    HBRUSH border = CreateSolidBrush(kColorBorder);
    RECT borderRect = client;
    FrameRect(memory, &borderRect, border);
    DeleteObject(border);

    BitBlt(target, 0, 0, w, h, memory, 0, 0, SRCCOPY);
    SelectObject(memory, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(memory);
}

void CandidateWindow::PaintCandidates(HDC dc, const RECT& client) {
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(dc, numberFont_);

    for (size_t i = 0; i < words_.size() && i < itemWidths_.size(); ++i) {
        const int x = client.left + itemOffsets_[i];
        const int w = itemWidths_[i];
        const RECT itemRect{x + 1, client.top + 5, x + w - 1, client.bottom - 5};
        const bool selected = static_cast<int>(i) == selected_;

        if (selected) {
            HBRUSH highlight = CreateSolidBrush(kColorSelectedBackground);
            HPEN highlightPen = CreatePen(PS_SOLID, 1, kColorSelectedBackground);
            HGDIOBJ savedBrush = SelectObject(dc, highlight);
            HGDIOBJ savedPen = SelectObject(dc, highlightPen);
            RoundRect(dc, itemRect.left, itemRect.top, itemRect.right, itemRect.bottom, 9, 9);
            SelectObject(dc, savedPen);
            SelectObject(dc, savedBrush);
            DeleteObject(highlightPen);
            DeleteObject(highlight);
        }

        const int saved = SaveDC(dc);
        IntersectClipRect(dc, itemRect.left, itemRect.top, itemRect.right, itemRect.bottom);

        // Index number.
        wchar_t number[8];
        std::swprintf(number, 8, L"%u", static_cast<unsigned>(i + 1));
        SelectObject(dc, numberFont_);
        SetTextColor(dc, selected ? kColorAccent : kColorMuted);
        RECT numberRect{x + kItemPadX, itemRect.top, x + kItemPadX + numberColumnWidth_ + 4, itemRect.bottom};
        DrawTextW(dc, number, -1, &numberRect, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

        // Candidate word.
        SelectObject(dc, wordFont_);
        SetTextColor(dc, selected ? kColorAccent : kColorText);
        RECT wordRect{x + kItemPadX + numberColumnWidth_ + 4, itemRect.top, x + w - kItemPadX + 1, itemRect.bottom};
        DrawTextW(dc, words_[i].c_str(), static_cast<int>(words_[i].size()), &wordRect,
                  DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

        RestoreDC(dc, saved);
    }
    SelectObject(dc, oldFont);
}

void CandidateWindow::PaintPager(HDC dc, const RECT& client) {
    if (pageCount_ <= 1 || pagerWidth_ <= 0) return;

    const int right = client.right - kSidePadding;
    const int left = right - pagerWidth_;
    const int midY = (client.top + client.bottom) / 2;

    auto drawTriangle = [&](int x, bool pointsLeft, bool enabled) {
        POINT pts[3];
        if (pointsLeft) {
            pts[0] = {x, midY};
            pts[1] = {x + 7, midY - 4};
            pts[2] = {x + 7, midY + 4};
        } else {
            pts[0] = {x + 7, midY};
            pts[1] = {x, midY - 4};
            pts[2] = {x, midY + 4};
        }
        HBRUSH brush = CreateSolidBrush(enabled ? kColorAccent : kColorDisabled);
        HGDIOBJ savedBrush = SelectObject(dc, brush);
        HGDIOBJ savedPen = SelectObject(dc, GetStockObject(NULL_PEN));
        Polygon(dc, pts, 3);
        SelectObject(dc, savedPen);
        SelectObject(dc, savedBrush);
        DeleteObject(brush);
    };

    drawTriangle(left + 2, true, pageIndex_ > 0);
    drawTriangle(right - 9, false, pageIndex_ + 1 < pageCount_);

    std::wstring pageText = std::to_wstring(pageIndex_ + 1) + L"/" + std::to_wstring(pageCount_);
    RECT textRect{left + kPagerArrowWidth, client.top, right - kPagerArrowWidth, client.bottom};
    HGDIOBJ oldFont = SelectObject(dc, pageFont_);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, kColorMuted);
    DrawTextW(dc, pageText.c_str(), static_cast<int>(pageText.size()), &textRect,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

void CandidateWindow::PaintToast(HDC dc, const RECT& client) {
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(dc, wordFont_);
    SetTextColor(dc, kColorText);
    RECT rect = client;
    DrawTextW(dc, toastText_.c_str(), static_cast<int>(toastText_.size()), &rect,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

LRESULT CALLBACK CandidateWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    CandidateWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<CandidateWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
        return TRUE;
    }
    self = reinterpret_cast<CandidateWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            if (dc && self) {
                RECT client{};
                GetClientRect(hwnd, &client);
                self->Paint(dc, client);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_TIMER:
            if (self && wParam == kToastTimerId) {
                KillTimer(hwnd, kToastTimerId);
                self->toastMode_ = false;
                ShowWindow(hwnd, SW_HIDE);
            } else if (self && wParam == kFreezeTimerId) {
                KillTimer(hwnd, kFreezeTimerId);
                ShowWindow(hwnd, SW_HIDE);
            }
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

}  // namespace yim
