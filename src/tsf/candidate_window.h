// Lightweight GDI candidate window for the YIM TIP.
// Horizontal layout: [ 1 word  2 word  ...  ‹ 1/3 › ], rendered in an inactive
// topmost popup (WS_EX_NOACTIVATE) so it never steals focus from the host app.
// The pinyin being typed is shown inline by the TSF composition at the caret,
// matching Microsoft IME behaviour; this window only shows the current page.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "core/lexicon.h"

namespace yim {

class CandidateWindow {
public:
    CandidateWindow();
    ~CandidateWindow();

    CandidateWindow(const CandidateWindow&) = delete;
    CandidateWindow& operator=(const CandidateWindow&) = delete;

    // Shows one page of candidates anchored below the caret rectangle (screen coords).
    // ownerWindow is only used to anchor the mode-toggle toast.
    void ShowCandidates(const RECT& caretRect, const std::vector<std::wstring>& pageWords, int selectedInPage,
                        int pageIndex, int pageCount, HWND ownerWindow);
    void ShowToast(const std::wstring& text, HWND ownerWindow);
    // Keep the currently painted candidate bar on screen briefly without changing its
    // content (used after an external focus loss such as a screenshot hotkey, so screen
    // capture tools can include the candidate window). Auto-hides after durationMs.
    void FreezeForCapture(UINT durationMs);
    void Hide();
    void Destroy();

    bool IsVisible() const;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    bool EnsureWindow();
    void ComputeCandidateLayout(int* width, int* height);
    void ComputeToastLayout(int* width, int* height) const;
    void Paint(HDC target, const RECT& client);
    void PaintCandidates(HDC dc, const RECT& client);
    void PaintPager(HDC dc, const RECT& client);
    void PaintToast(HDC dc, const RECT& client);
    void PlaceNear(const RECT& anchor, int width, int height, bool preferAbove);
    void PlaceToastNear(HWND ownerWindow, int width, int height);

    HWND hwnd_ = nullptr;
    HFONT wordFont_ = nullptr;
    HFONT pageFont_ = nullptr;
    HFONT numberFont_ = nullptr;

    bool toastMode_ = false;
    std::vector<std::wstring> words_;
    int selected_ = 0;
    std::wstring toastText_;

    // Horizontal layout cache (computed from the current DC/fonts).
    int pageIndex_ = 0;
    int pageCount_ = 0;
    int numberColumnWidth_ = 8;
    int pagerWidth_ = 0;
    std::vector<int> itemOffsets_;
    std::vector<int> itemWidths_;
};

}  // namespace yim
