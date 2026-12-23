#pragma once

#include <msctf.h>
#include <windows.h>

#include <string>
#include <vector>

#include "core/lexicon.h"
#include "tsf/candidate_window.h"
#include "tsf/edit_session.h"

namespace yim {

// Minimal TSF text service (TIP):
//   ITfTextInputProcessorEx  - activation lifecycle
//   ITfKeyEventSink          - pinyin typing, candidate selection, Shift mode toggle
//   ITfThreadMgrEventSink    - focus/context tracking
//   ITfCompositionSink       - cleanup when TSF terminates a composition externally
//
// The service only touches local files (via LexiconStore) and fire-and-forget IPC.
class TextService final : public ITfTextInputProcessorEx,
                          public ITfKeyEventSink,
                          public ITfThreadMgrEventSink,
                          public ITfCompositionSink {
public:
    TextService();
    ~TextService();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // ITfTextInputProcessor
    HRESULT STDMETHODCALLTYPE Activate(ITfThreadMgr* ptim, TfClientId tid) override;
    HRESULT STDMETHODCALLTYPE Deactivate() override;

    // ITfTextInputProcessorEx
    HRESULT STDMETHODCALLTYPE ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) override;

    // ITfKeyEventSink
    HRESULT STDMETHODCALLTYPE OnSetFocus(BOOL fForeground) override;
    HRESULT STDMETHODCALLTYPE OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    HRESULT STDMETHODCALLTYPE OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    HRESULT STDMETHODCALLTYPE OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    HRESULT STDMETHODCALLTYPE OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    HRESULT STDMETHODCALLTYPE OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) override;

    // ITfThreadMgrEventSink
    HRESULT STDMETHODCALLTYPE OnInitDocumentMgr(ITfDocumentMgr* pdim) override;
    HRESULT STDMETHODCALLTYPE OnUninitDocumentMgr(ITfDocumentMgr* pdim) override;
    HRESULT STDMETHODCALLTYPE OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* pdimPrevFocus) override;
    HRESULT STDMETHODCALLTYPE OnPushContext(ITfContext* pic) override;
    HRESULT STDMETHODCALLTYPE OnPopContext(ITfContext* pic) override;

    // ITfCompositionSink
    HRESULT STDMETHODCALLTYPE OnCompositionTerminated(TfEditCookie ec, ITfComposition* pComposition) override;

private:
    HRESULT ActivateInternal(ITfThreadMgr* ptim, TfClientId tid);
    void SyncContext(ITfContext* pic);
    void SetCurrentContext(ITfContext* context);
    void ResetCompositionPointers();
    void ResetInputState();

    void EnsureLexicon();
    void RefreshCandidates();
    std::vector<Candidate> QueryFallback(const std::wstring& input) const;
    void StartOrUpdateComposition(ITfContext* context);
    void CancelComposition();
    void CommitCandidate(int index);
    void CommitCurrentOrRaw();
    void ToggleMode();
    void TogglePunctuationMode();
    bool TryMapChinesePunctuation(WPARAM wParam, bool shift, std::wstring* out) const;
    bool InsertMappedPunctuation(ITfContext* pic, WPARAM wParam, bool shift);
    HRESULT InsertTextDirect(ITfContext* context, const std::wstring& text);

    HRESULT RunEditSession(ITfContext* context, const EditSession::Callback& callback);
    void UpdateCaretFromView(ITfContext* context, TfEditCookie ec);
    void MoveSelectionToCompositionEnd(ITfContext* context, TfEditCookie ec);
    void UpdateCandidateWindow();
    void PageCandidates(int delta);
    void MoveSelection(int delta);
    HWND ResolveOwnerWindow(ITfContext* context) const;
    bool IsShiftKey(WPARAM wParam) const;

    // Microsoft Pinyin style paging: 8 candidates per page, PageUp/PageDown (and -/=)
    // flip pages, Up/Down move the highlight across candidates and pages.
    static constexpr int kPageSize = 8;
    static constexpr size_t kMaxQueryCandidates = 80;

    LONG refCount_ = 1;

    ITfThreadMgr* threadMgr_ = nullptr;
    ITfKeystrokeMgr* keystrokeMgr_ = nullptr;
    ITfSource* threadMgrSource_ = nullptr;
    TfClientId clientId_ = TF_CLIENTID_NULL;
    DWORD threadMgrCookie_ = TF_INVALID_COOKIE;
    BOOL keySinkAdvised_ = FALSE;

    ITfContext* context_ = nullptr;       // current focused context (AddRef'd)
    ITfComposition* composition_ = nullptr;
    ITfRange* compositionRange_ = nullptr;

    std::wstring input_;                  // lowercase ASCII pinyin buffer
    std::vector<Candidate> candidates_;
    int selected_ = 0;
    bool chineseMode_ = true;
    bool chinesePunctuation_ = true;
    bool singleQuoteOpen_ = false;
    bool doubleQuoteOpen_ = false;
    bool shiftTapCandidate_ = false;

    RECT caretRect_{};
    bool hasCaretRect_ = false;
    HWND ownerWindow_ = nullptr;

    CandidateWindow candidateWindow_;
    LexiconStore lexicon_;
    bool lexiconInitialized_ = false;
    bool lexiconInitAttempted_ = false;
    ULONGLONG lastLexiconInitTick_ = 0;
    std::wstring dataDir_;
};

}  // namespace yim
