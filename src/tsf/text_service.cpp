#include "text_service.h"

#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "common/paths.h"
#include "common/utf.h"
#include "tsf/edit_session.h"
#include "tsf/guids.h"
#include "tsf/module_state.h"

using Microsoft::WRL::ComPtr;

namespace yim {

namespace {

void LogIme(const std::string& line) {
    AppendLog(L"ime.log", line);
}

std::string Hex(HRESULT hr) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

struct FallbackEntry {
    const wchar_t* pinyin;
    const wchar_t* word;
    double weight;
};

// Last-resort dictionary if base_dict.json is missing/corrupt, so the TIP still types something.
constexpr FallbackEntry kFallbackEntries[] = {
    {L"ni", L"你", 1000},    {L"ni", L"呢", 700},       {L"hao", L"好", 1000},      {L"nihao", L"你好", 1000},
    {L"wo", L"我", 1000},    {L"shi", L"是", 1000},     {L"de", L"的", 1000},       {L"zhongguo", L"中国", 1000},
    {L"ren", L"人", 1000},   {L"shuru", L"输入", 1000}, {L"shurufa", L"输入法", 1000}, {L"ceshi", L"测试", 1000},
};

constexpr size_t kMaxInputLength = 64;

}  // namespace

TextService::TextService() {
    g_comObjectCount.fetch_add(1);
    // Optional verbose key logging controlled by environment variable at process start.
    static bool envChecked = false;
    if (!envChecked) {
        envChecked = true;
        std::wstring env = GetEnvVar(L"YIM_VERBOSE_LOG");
        SetVerboseLogEnabled(env == L"1" || env == L"true");
    }
}

TextService::~TextService() {
    if (threadMgr_) Deactivate();
    if (composition_) { composition_->Release(); composition_ = nullptr; }
    if (compositionRange_) { compositionRange_->Release(); compositionRange_ = nullptr; }
    if (context_) { context_->Release(); context_ = nullptr; }
    if (keystrokeMgr_) { keystrokeMgr_->Release(); keystrokeMgr_ = nullptr; }
    if (threadMgrSource_) { threadMgrSource_->Release(); threadMgrSource_ = nullptr; }
    g_comObjectCount.fetch_sub(1);
}

// ---------------------------------------------------------------------------
// IUnknown
// ---------------------------------------------------------------------------

HRESULT TextService::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_POINTER;
    IUnknown* result = nullptr;
    if (riid == IID_IUnknown) {
        result = static_cast<ITfTextInputProcessor*>(this);
    } else if (riid == IID_ITfTextInputProcessor) {
        result = static_cast<ITfTextInputProcessor*>(this);
    } else if (riid == IID_ITfTextInputProcessorEx) {
        result = static_cast<ITfTextInputProcessorEx*>(this);
    } else if (riid == IID_ITfKeyEventSink) {
        result = static_cast<ITfKeyEventSink*>(this);
    } else if (riid == IID_ITfThreadMgrEventSink) {
        result = static_cast<ITfThreadMgrEventSink*>(this);
    } else if (riid == IID_ITfCompositionSink) {
        result = static_cast<ITfCompositionSink*>(this);
    } else {
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    *ppvObject = result;
    AddRef();
    return S_OK;
}

ULONG TextService::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&refCount_));
}

ULONG TextService::Release() {
    LONG count = InterlockedDecrement(&refCount_);
    if (count == 0) delete this;
    return static_cast<ULONG>(count);
}

// ---------------------------------------------------------------------------
// ITfTextInputProcessor / ITfTextInputProcessorEx
// ---------------------------------------------------------------------------

HRESULT TextService::Activate(ITfThreadMgr* ptim, TfClientId tid) {
    return ActivateInternal(ptim, tid);
}

HRESULT TextService::ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) {
    (void)dwFlags;
    return ActivateInternal(ptim, tid);
}

HRESULT TextService::ActivateInternal(ITfThreadMgr* ptim, TfClientId tid) {
    if (!ptim) return E_INVALIDARG;
    if (threadMgr_) return S_OK;

    threadMgr_ = ptim;
    threadMgr_->AddRef();
    clientId_ = tid;
    chineseMode_ = true;
    chinesePunctuation_ = true;
    singleQuoteOpen_ = false;
    doubleQuoteOpen_ = false;
    shiftTapCandidate_ = false;
    input_.clear();
    candidates_.clear();
    selected_ = 0;
    hasCaretRect_ = false;

    HRESULT hr = threadMgr_->QueryInterface(IID_PPV_ARGS(&keystrokeMgr_));
    if (FAILED(hr) || !keystrokeMgr_) {
        LogIme("QI(ITfKeystrokeMgr) failed: " + Hex(hr));
        threadMgr_->Release();
        threadMgr_ = nullptr;
        clientId_ = TF_CLIENTID_NULL;
        return FAILED(hr) ? hr : E_NOINTERFACE;
    }
    hr = keystrokeMgr_->AdviseKeyEventSink(clientId_, static_cast<ITfKeyEventSink*>(this), TRUE);
    if (FAILED(hr)) {
        LogIme("AdviseKeyEventSink failed: " + Hex(hr));
        keystrokeMgr_->Release();
        keystrokeMgr_ = nullptr;
        threadMgr_->Release();
        threadMgr_ = nullptr;
        clientId_ = TF_CLIENTID_NULL;
        return hr;
    }
    keySinkAdvised_ = TRUE;

    hr = threadMgr_->QueryInterface(IID_PPV_ARGS(&threadMgrSource_));
    if (SUCCEEDED(hr) && threadMgrSource_) {
        hr = threadMgrSource_->AdviseSink(IID_ITfThreadMgrEventSink, static_cast<ITfThreadMgrEventSink*>(this),
                                          &threadMgrCookie_);
        if (FAILED(hr)) {
            LogIme("AdviseSink(ITfThreadMgrEventSink) failed: " + Hex(hr));
            threadMgrCookie_ = TF_INVALID_COOKIE;
        }
    } else {
        LogIme("QI(ITfSource) failed: " + Hex(hr));
    }

    // Track the currently focused context if the thread already has one.
    ITfDocumentMgr* focus = nullptr;
    if (SUCCEEDED(threadMgr_->GetFocus(&focus)) && focus) {
        ITfContext* top = nullptr;
        if (SUCCEEDED(focus->GetTop(&top)) && top) {
            SetCurrentContext(top);
            top->Release();
        }
        focus->Release();
    }

    LogIme("activated tid=" + std::to_string(static_cast<unsigned long>(clientId_)) + " dataDir=" +
           WideToUtf8(GetYimDataDir()));

    // Ask the background service (if running) to refresh hotwords. Network I/O stays in yim_service.exe.
    FireHotwordRefreshAsync();
    return S_OK;
}

HRESULT TextService::Deactivate() {
    if (!threadMgr_ && !context_ && !composition_) return S_OK;

    if (keystrokeMgr_) {
        if (keySinkAdvised_) {
            keystrokeMgr_->UnadviseKeyEventSink(clientId_);
            keySinkAdvised_ = FALSE;
        }
    }
    if (threadMgrSource_ && threadMgrCookie_ != TF_INVALID_COOKIE) {
        threadMgrSource_->UnadviseSink(threadMgrCookie_);
        threadMgrCookie_ = TF_INVALID_COOKIE;
    }

    if (composition_ && context_ && threadMgr_) CancelComposition();
    ResetCompositionPointers();
    ResetInputState();
    candidateWindow_.Destroy();
    SetCurrentContext(nullptr);

    if (threadMgrSource_) {
        threadMgrSource_->Release();
        threadMgrSource_ = nullptr;
    }
    if (keystrokeMgr_) {
        keystrokeMgr_->Release();
        keystrokeMgr_ = nullptr;
    }
    if (threadMgr_) {
        threadMgr_->Release();
        threadMgr_ = nullptr;
    }
    clientId_ = TF_CLIENTID_NULL;
    lexiconInitialized_ = false;
    lexiconInitAttempted_ = false;
    lastLexiconInitTick_ = 0;
    shiftTapCandidate_ = false;
    LogIme("deactivated");
    return S_OK;
}

// ---------------------------------------------------------------------------
// Context / state helpers
// ---------------------------------------------------------------------------

void TextService::SetCurrentContext(ITfContext* context) {
    if (context == context_) return;
    if (context_) context_->Release();
    context_ = context;
    if (context_) context_->AddRef();
}

void TextService::SyncContext(ITfContext* pic) {
    if (pic == context_) return;
    ResetCompositionPointers();
    ResetInputState();
    SetCurrentContext(pic);
}

void TextService::ResetCompositionPointers() {
    if (compositionRange_) {
        compositionRange_->Release();
        compositionRange_ = nullptr;
    }
    if (composition_) {
        composition_->Release();
        composition_ = nullptr;
    }
}

void TextService::ResetInputState() {
    input_.clear();
    candidates_.clear();
    selected_ = 0;
    hasCaretRect_ = false;
    candidateWindow_.Hide();
}

void TextService::EnsureLexicon() {
    if (lexiconInitialized_) return;
    ULONGLONG now = GetTickCount64();
    if (lexiconInitAttempted_ && now - lastLexiconInitTick_ < 3000) return;
    lexiconInitAttempted_ = true;
    lastLexiconInitTick_ = now;
    dataDir_ = GetYimDataDir();
    lexicon_.SetDataDir(dataDir_);
    std::string error;
    lexiconInitialized_ = lexicon_.Initialize(&error);
    if (!lexiconInitialized_) {
        LogIme("lexicon init failed (using built-in fallback): " + error);
    } else if (!error.empty()) {
        LogIme("lexicon init warning: " + error);
    }
}

std::vector<Candidate> TextService::QueryFallback(const std::wstring& input) const {
    std::vector<Candidate> results;
    std::wstring normalized = LexiconStore::NormalizePinyin(input);
    if (normalized.empty()) return results;
    for (const FallbackEntry& entry : kFallbackEntries) {
        std::wstring key(entry.pinyin);
        if (key.size() < normalized.size() || key.compare(0, normalized.size(), normalized) != 0) continue;
        Candidate c;
        c.word = entry.word;
        c.pinyin = key;
        c.baseWeight = entry.weight;
        c.exact = key.size() == normalized.size();
        double adjust = c.exact ? LexiconStore::kExactBonus
                                : -LexiconStore::kPrefixPenaltyPerChar * static_cast<double>(key.size() - normalized.size());
        c.score = entry.weight + adjust;
        results.push_back(std::move(c));
    }
    std::sort(results.begin(), results.end(), [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.exact != b.exact) return a.exact;
        return a.pinyin.size() < b.pinyin.size();
    });
    if (results.size() > kMaxQueryCandidates) results.resize(kMaxQueryCandidates);
    return results;
}

void TextService::RefreshCandidates() {
    EnsureLexicon();
    candidates_ = lexiconInitialized_ ? lexicon_.Query(input_, kMaxQueryCandidates) : QueryFallback(input_);
    if (candidates_.empty() && !input_.empty()) {
        // Keep a candidate bar visible for every non-empty composition. With no dictionary
        // match the sole entry is the raw letters (Space/Enter commits them; never recorded
        // in the personal dictionary).
        Candidate raw;
        raw.word = input_;
        raw.pinyin = input_;
        raw.rawFallback = true;
        candidates_.push_back(std::move(raw));
    }
    selected_ = 0;
}

HRESULT TextService::RunEditSession(ITfContext* context, const EditSession::Callback& callback) {
    if (!context) return E_INVALIDARG;
    ComPtr<EditSession> session(new (std::nothrow) EditSession(callback));
    if (!session) return E_OUTOFMEMORY;
    HRESULT sessionResult = E_FAIL;
    HRESULT hr = context->RequestEditSession(clientId_, session.Get(), TF_ES_SYNC | TF_ES_READWRITE, &sessionResult);
    if (FAILED(hr)) return hr;
    if (hr == TF_S_ASYNC) return E_ABORT;  // Should not happen for TF_ES_SYNC outside an edit session.
    return sessionResult;
}

void TextService::MoveSelectionToCompositionEnd(ITfContext* context, TfEditCookie ec) {
    if (!context || !compositionRange_) return;
    // Clone so the composition range itself keeps spanning the pinyin text.
    ComPtr<ITfRange> caretRange;
    if (FAILED(compositionRange_->Clone(&caretRange)) || !caretRange) return;
    if (FAILED(caretRange->Collapse(ec, TF_ANCHOR_END))) return;
    TF_SELECTION selection{};
    selection.range = caretRange.Get();
    selection.style.ase = TF_AE_END;
    selection.style.fInterimChar = FALSE;
    context->SetSelection(ec, 1, &selection);
}

void TextService::UpdateCaretFromView(ITfContext* context, TfEditCookie ec) {
    hasCaretRect_ = false;
    if (!context) return;
    ComPtr<ITfContextView> view;
    if (FAILED(context->GetActiveView(&view)) || !view) return;
    HWND wnd = nullptr;
    if (SUCCEEDED(view->GetWnd(&wnd)) && wnd) ownerWindow_ = wnd;

    if (compositionRange_) {
        RECT rc{};
        BOOL clipped = FALSE;
        if (SUCCEEDED(view->GetTextExt(ec, compositionRange_, &rc, &clipped))) {
            if (rc.right >= rc.left && rc.bottom >= rc.top) {
                caretRect_ = {rc.right, rc.top, rc.right, rc.bottom};
                hasCaretRect_ = true;
                return;
            }
        }
    }
    RECT screen{};
    if (SUCCEEDED(view->GetScreenExt(&screen)) && screen.right > screen.left && screen.bottom > screen.top) {
        int x = screen.left + 24;
        int y = screen.top + 48;
        caretRect_ = {x, y, x, y};
        hasCaretRect_ = true;
    }
}

HWND TextService::ResolveOwnerWindow(ITfContext* context) const {
    (void)context;
    if (ownerWindow_ && IsWindow(ownerWindow_)) return ownerWindow_;
    return nullptr;
}

void TextService::UpdateCandidateWindow() {
    if (input_.empty() || candidates_.empty()) {
        candidateWindow_.Hide();
        return;
    }
    const int total = static_cast<int>(candidates_.size());
    if (selected_ < 0) selected_ = 0;
    if (selected_ >= total) selected_ = total - 1;
    const int pageCount = (total + kPageSize - 1) / kPageSize;
    const int pageIndex = selected_ / kPageSize;
    const int pageStart = pageIndex * kPageSize;
    const int pageEnd = std::min(total, pageStart + kPageSize);
    std::vector<std::wstring> pageWords;
    pageWords.reserve(static_cast<size_t>(pageEnd - pageStart));
    for (int i = pageStart; i < pageEnd; ++i) pageWords.push_back(candidates_[i].word);

    RECT anchor = caretRect_;
    if (!hasCaretRect_) {
        HWND owner = ResolveOwnerWindow(context_);
        if (owner) {
            RECT wr{};
            GetWindowRect(owner, &wr);
            anchor = {wr.left + 24, wr.top + 48, wr.left + 24, wr.top + 48};
        } else {
            POINT cursor{};
            GetCursorPos(&cursor);
            anchor = {cursor.x, cursor.y, cursor.x, cursor.y};
        }
    }
    candidateWindow_.ShowCandidates(anchor, pageWords, selected_ - pageStart, pageIndex, pageCount,
                                    ResolveOwnerWindow(context_));
}

void TextService::PageCandidates(int delta) {
    if (candidates_.empty()) return;
    const int total = static_cast<int>(candidates_.size());
    const int pageCount = (total + kPageSize - 1) / kPageSize;
    int page = selected_ / kPageSize + delta;
    page = std::max(0, std::min(page, pageCount - 1));
    selected_ = page * kPageSize;
    UpdateCandidateWindow();
}

void TextService::MoveSelection(int delta) {
    if (candidates_.empty()) return;
    const int total = static_cast<int>(candidates_.size());
    int next = std::max(0, std::min(selected_ + delta, total - 1));
    if (next != selected_) {
        selected_ = next;
        UpdateCandidateWindow();
    }
}

void TextService::StartOrUpdateComposition(ITfContext* context) {
    if (!context || input_.empty()) return;
    ITfContext* ctx = context;
    ITfComposition* expected = composition_;
    bool createdNew = false;
    HRESULT editResult = E_FAIL;

    HRESULT hr = RunEditSession(ctx, [this, ctx, expected, &createdNew, &editResult](TfEditCookie ec) -> HRESULT {
        if (composition_ != expected) {
            editResult = E_ABORT;
            return E_ABORT;
        }
        if (!composition_) {
            ComPtr<ITfContextComposition> contextComposition;
            HRESULT hrLocal = ctx->QueryInterface(IID_PPV_ARGS(&contextComposition));
            if (FAILED(hrLocal) || !contextComposition) {
                editResult = FAILED(hrLocal) ? hrLocal : E_NOINTERFACE;
                return editResult;
            }
            TF_SELECTION selection{};
            ULONG fetched = 0;
            hrLocal = ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched);
            if (FAILED(hrLocal) || fetched != 1 || !selection.range) {
                if (selection.range) selection.range->Release();
                editResult = FAILED(hrLocal) ? hrLocal : E_FAIL;
                return editResult;
            }
            ComPtr<ITfRange> range;
            range.Attach(selection.range);
            hrLocal = range->Collapse(ec, TF_ANCHOR_START);
            if (FAILED(hrLocal)) {
                editResult = hrLocal;
                return hrLocal;
            }
            ITfComposition* rawComposition = nullptr;
            hrLocal = contextComposition->StartComposition(ec, range.Get(), static_cast<ITfCompositionSink*>(this),
                                                           &rawComposition);
            if (FAILED(hrLocal) || !rawComposition) {
                editResult = FAILED(hrLocal) ? hrLocal : E_FAIL;
                return editResult;
            }
            composition_ = rawComposition;
            createdNew = true;
            hrLocal = composition_->GetRange(&compositionRange_);
            if (FAILED(hrLocal) || !compositionRange_) {
                composition_->EndComposition(ec);
                composition_->Release();
                composition_ = nullptr;
                editResult = FAILED(hrLocal) ? hrLocal : E_FAIL;
                return editResult;
            }
        }

        HRESULT hrSet = compositionRange_->SetText(ec, 0, input_.c_str(), static_cast<LONG>(input_.size()));
        if (FAILED(hrSet)) {
            editResult = hrSet;
            return hrSet;
        }
        // Keep the document caret at the end of the inline pinyin while composing
        // (otherwise hosts can leave the caret blinking at the start of the composition).
        MoveSelectionToCompositionEnd(ctx, ec);
        UpdateCaretFromView(ctx, ec);
        editResult = S_OK;
        return S_OK;
    });

    if (FAILED(hr) || FAILED(editResult)) {
        LogIme("StartOrUpdateComposition failed: hr=" + Hex(hr) + " edit=" + Hex(editResult) + " created=" +
               (createdNew ? "1" : "0"));
        if (!composition_) {
            ResetInputState();
            return;
        }
    }
    UpdateCandidateWindow();
}

void TextService::CancelComposition() {
    ITfComposition* expected = composition_;
    if (expected && context_ && threadMgr_) {
        HRESULT editResult = E_FAIL;
        HRESULT hr = RunEditSession(context_, [this, expected, &editResult](TfEditCookie ec) -> HRESULT {
            if (composition_ != expected) {
                editResult = S_OK;
                return S_OK;
            }
            ComPtr<ITfComposition> keepComposition(composition_);
            ComPtr<ITfRange> keepRange(compositionRange_);
            if (keepRange) keepRange->SetText(ec, 0, L"", 0);
            editResult = keepComposition->EndComposition(ec);
            return editResult;
        });
        if (FAILED(hr) || FAILED(editResult)) {
            LogIme("CancelComposition failed: hr=" + Hex(hr) + " edit=" + Hex(editResult));
        }
    }
    ResetCompositionPointers();
    ResetInputState();
}

void TextService::CommitCandidate(int index) {
    if (input_.empty()) return;
    const size_t candidateCount = candidates_.size();
    const bool pickedCandidate = index >= 0 && index < static_cast<int>(candidates_.size()) &&
                                 !candidates_[index].rawFallback;
    const bool recordable = pickedCandidate && !candidates_[index].sentence;
    std::wstring word;
    std::wstring canonicalPinyin;
    if (pickedCandidate) {
        word = candidates_[index].word;
        canonicalPinyin = candidates_[index].pinyin;
    } else {
        word = input_;
        canonicalPinyin = input_;
    }
    if (word.empty()) {
        CancelComposition();
        return;
    }

    ITfComposition* expected = composition_;
    ITfContext* ctx = context_;
    bool committed = false;
    HRESULT editResult = E_FAIL;
    if (expected && ctx && threadMgr_) {
        HRESULT hr = RunEditSession(ctx, [this, ctx, expected, &word, &committed, &editResult](TfEditCookie ec) -> HRESULT {
            if (composition_ != expected) {
                editResult = E_ABORT;
                return S_OK;
            }
            ComPtr<ITfComposition> keepComposition(composition_);
            ComPtr<ITfRange> keepRange(compositionRange_);
            if (!keepRange) {
                editResult = E_FAIL;
                return E_FAIL;
            }
            HRESULT hrSet = keepRange->SetText(ec, 0, word.c_str(), static_cast<LONG>(word.size()));
            if (FAILED(hrSet)) {
                editResult = hrSet;
                return hrSet;
            }
            HRESULT hrEnd = keepComposition->EndComposition(ec);
            if (SUCCEEDED(hrEnd) && keepRange) {
                // Keep the document caret after the committed text so the next composition
                // starts at the right place (some hosts otherwise leave it at the old position).
                keepRange->Collapse(ec, TF_ANCHOR_END);
                TF_SELECTION selection{};
                selection.range = keepRange.Get();
                selection.style.ase = TF_AE_END;
                selection.style.fInterimChar = FALSE;
                HRESULT hrSel = ctx->SetSelection(ec, 1, &selection);
                if (FAILED(hrSel)) {
                    LogIme("SetSelection after commit failed: " + Hex(hrSel));
                }
            }
            editResult = hrEnd;
            if (SUCCEEDED(hrEnd)) committed = true;
            return hrEnd;
        });
        if (FAILED(hr) || FAILED(editResult)) {
            LogIme("CommitCandidate failed: hr=" + Hex(hr) + " edit=" + Hex(editResult));
        }
    }

    ResetCompositionPointers();
    ResetInputState();

    if (committed) {
        // Only real dictionary picks feed the personal frequency dictionary; raw-pinyin
        // fallbacks (no candidate available) must not pollute it.
        if (recordable && lexiconInitialized_ && !canonicalPinyin.empty() && !word.empty()) {
            std::string error;
            if (!lexicon_.RecordCommit(canonicalPinyin, word, &error)) {
                LogIme("RecordCommit warning: " + error);
            }
        }
        LogIme(std::string("commit ok: ") + (pickedCandidate ? "candidate" : "raw") +
               " canonicalLen=" + std::to_string(canonicalPinyin.size()) + " index=" + std::to_string(index) +
               " candidateCount=" + std::to_string(candidateCount));
    }
}

void TextService::CommitCurrentOrRaw() {
    int index = (selected_ >= 0 && selected_ < static_cast<int>(candidates_.size())) ? selected_ : -1;
    CommitCandidate(index);
}

void TextService::ToggleMode() {
    if (!input_.empty() || composition_) CancelComposition();
    chineseMode_ = !chineseMode_;
    shiftTapCandidate_ = false;
    candidateWindow_.ShowToast(chineseMode_ ? L"中" : L"英", ResolveOwnerWindow(context_));
    LogIme(std::string("mode -> ") + (chineseMode_ ? "CN" : "EN"));
}

void TextService::TogglePunctuationMode() {
    chinesePunctuation_ = !chinesePunctuation_;
    singleQuoteOpen_ = false;
    doubleQuoteOpen_ = false;
    // Do not cover an active candidate bar with the toast; its mode applies to the next key.
    if (input_.empty() && !composition_) {
        candidateWindow_.ShowToast(chinesePunctuation_ ? L"中文标点" : L"英文标点", ResolveOwnerWindow(context_));
    }
    LogIme(std::string("punctuation -> ") + (chinesePunctuation_ ? "CN" : "EN"));
}

bool TextService::TryMapChinesePunctuation(WPARAM wParam, bool shift, std::wstring* out) const {
    if (!out) return false;
    const wchar_t* mapped = nullptr;
    if (shift) {
        switch (wParam) {
            case '1': mapped = L"！"; break;
            case '9': mapped = L"（"; break;
            case '0': mapped = L"）"; break;
            case VK_OEM_2: mapped = L"？"; break;
            case VK_OEM_1: mapped = L"："; break;
            case VK_OEM_COMMA: mapped = L"《"; break;
            case VK_OEM_PERIOD: mapped = L"》"; break;
            case VK_OEM_7:
                *out = doubleQuoteOpen_ ? L"”" : L"“";
                return true;
            default:
                return false;
        }
    } else {
        switch (wParam) {
            case VK_OEM_COMMA: mapped = L"，"; break;
            case VK_OEM_PERIOD: mapped = L"。"; break;
            case VK_OEM_1: mapped = L"；"; break;
            case VK_OEM_4: mapped = L"【"; break;
            case VK_OEM_6: mapped = L"】"; break;
            case VK_OEM_5: mapped = L"、"; break;
            case VK_OEM_7:
                *out = singleQuoteOpen_ ? L"’" : L"‘";
                return true;
            default:
                return false;
        }
    }
    *out = mapped;
    return true;
}

bool TextService::InsertMappedPunctuation(ITfContext* pic, WPARAM wParam, bool shift) {
    std::wstring punctuation;
    if (!TryMapChinesePunctuation(wParam, shift, &punctuation)) return false;
    HRESULT hr = InsertTextDirect(pic, punctuation);
    if (SUCCEEDED(hr) && wParam == VK_OEM_7) {
        if (shift) {
            doubleQuoteOpen_ = !doubleQuoteOpen_;
        } else {
            singleQuoteOpen_ = !singleQuoteOpen_;
        }
    }
    return true;
}

HRESULT TextService::InsertTextDirect(ITfContext* context, const std::wstring& text) {
    if (!context || text.empty()) return E_INVALIDARG;
    ITfContext* ctx = context;
    HRESULT editResult = E_FAIL;
    HRESULT hr = RunEditSession(ctx, [this, ctx, &text, &editResult](TfEditCookie ec) -> HRESULT {
        TF_SELECTION selection{};
        ULONG fetched = 0;
        HRESULT hrLocal = ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched);
        if (FAILED(hrLocal) || fetched != 1 || !selection.range) {
            if (selection.range) selection.range->Release();
            editResult = FAILED(hrLocal) ? hrLocal : E_FAIL;
            return editResult;
        }
        ComPtr<ITfRange> range;
        range.Attach(selection.range);
        hrLocal = range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
        if (FAILED(hrLocal)) {
            editResult = hrLocal;
            return hrLocal;
        }
        range->Collapse(ec, TF_ANCHOR_END);
        TF_SELECTION updated{};
        updated.range = range.Get();
        updated.style.ase = TF_AE_END;
        updated.style.fInterimChar = FALSE;
        hrLocal = ctx->SetSelection(ec, 1, &updated);
        editResult = hrLocal;
        return hrLocal;
    });
    if (FAILED(hr) || FAILED(editResult)) {
        LogIme("InsertTextDirect failed: hr=" + Hex(hr) + " edit=" + Hex(editResult));
    }
    return FAILED(hr) ? hr : editResult;
}

// ---------------------------------------------------------------------------
// ITfKeyEventSink
// ---------------------------------------------------------------------------

bool TextService::IsShiftKey(WPARAM wParam) const {
    return wParam == VK_SHIFT || wParam == VK_LSHIFT || wParam == VK_RSHIFT;
}

HRESULT TextService::OnSetFocus(BOOL fForeground) {
    if (!fForeground) {
        shiftTapCandidate_ = false;
        // Do not hide the candidate bar immediately when the thread loses foreground:
        // screenshot tools (PrtSc) may capture the desktop only after taking focus.
        // Freeze it briefly; OnCompositionTerminated refreezes/resets the timer if needed.
        candidateWindow_.FreezeForCapture(2000);
    }
    return S_OK;
}

HRESULT TextService::OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    (void)lParam;
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    if (!threadMgr_ || !pic) return S_OK;

    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (IsShiftKey(wParam)) return S_OK;
    if (!alt && ctrl) {
        if (wParam == VK_SPACE || wParam == VK_OEM_PERIOD) *pfEaten = TRUE;
        return S_OK;
    }
    if (ctrl || alt) return S_OK;
    if (!chineseMode_) return S_OK;

    if (wParam >= 'A' && wParam <= 'Z') {
        *pfEaten = TRUE;
        return S_OK;
    }

    if (input_.empty()) {
        std::wstring ignored;
        if (chinesePunctuation_ && TryMapChinesePunctuation(wParam, shift, &ignored)) {
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    switch (wParam) {
        case VK_BACK:
        case VK_SPACE:
        case VK_RETURN:
        case VK_ESCAPE:
        case VK_UP:
        case VK_DOWN:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_OEM_MINUS:
        case VK_OEM_PLUS:
            *pfEaten = TRUE;
            break;
        default:
            if ((wParam >= '1' && wParam <= '9') || (wParam >= VK_NUMPAD1 && wParam <= VK_NUMPAD9)) {
                *pfEaten = TRUE;
            } else if (chinesePunctuation_) {
                std::wstring ignored;
                if (TryMapChinesePunctuation(wParam, shift, &ignored)) *pfEaten = TRUE;
            }
            break;
    }
    return S_OK;
}

HRESULT TextService::OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    (void)pic;
    (void)lParam;
    if (!pfEaten) return E_POINTER;
    // Shift key-up is always offered to us so a Shift tap can toggle CN/EN reliably.
    *pfEaten = (threadMgr_ && IsShiftKey(wParam)) ? TRUE : FALSE;
    return S_OK;
}

HRESULT TextService::OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    (void)lParam;
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    if (!threadMgr_ || !pic) return S_OK;
    SyncContext(pic);

    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (IsShiftKey(wParam)) {
        // A lone Shift press/release toggles CN/EN (handled in OnKeyUp). Any other key cancels the tap.
        shiftTapCandidate_ = !(ctrl || alt);
        return S_OK;
    }
    shiftTapCandidate_ = false;

    if (!alt && ctrl) {
        if (wParam == VK_SPACE) {
            ToggleMode();
            *pfEaten = TRUE;
        } else if (wParam == VK_OEM_PERIOD) {
            TogglePunctuationMode();
            *pfEaten = TRUE;
        }
        return S_OK;
    }
    if (ctrl || alt) return S_OK;
    if (!chineseMode_) return S_OK;

    if (wParam >= 'A' && wParam <= 'Z') {
        if (input_.size() < kMaxInputLength) {
            input_.push_back(static_cast<wchar_t>(wParam - 'A' + 'a'));
            RefreshCandidates();
            StartOrUpdateComposition(pic);
            if (VerboseLogEnabled()) {
                LogIme("letter: inputLen=" + std::to_string(input_.size()) + " candidates=" +
                       std::to_string(candidates_.size()));
            }
        }
        *pfEaten = TRUE;
        return S_OK;
    }

    if (input_.empty()) {
        // Chinese punctuation mode: emit full-width punctuation directly (Ctrl+. toggles).
        if (chinesePunctuation_ && InsertMappedPunctuation(pic, wParam, shift)) {
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    switch (wParam) {
        case VK_BACK:
            input_.pop_back();
            if (input_.empty()) {
                CancelComposition();
            } else {
                RefreshCandidates();
                StartOrUpdateComposition(pic);
            }
            *pfEaten = TRUE;
            return S_OK;
        case VK_SPACE:
            // Space commits the highlighted candidate (raw letters if nothing matched).
            CommitCurrentOrRaw();
            *pfEaten = TRUE;
            return S_OK;
        case VK_RETURN:
            // Enter commits the raw typed letters, matching Microsoft Pinyin.
            CommitCandidate(-1);
            *pfEaten = TRUE;
            return S_OK;
        case VK_ESCAPE:
            CancelComposition();
            *pfEaten = TRUE;
            return S_OK;
        case VK_DOWN:
            MoveSelection(+1);
            *pfEaten = TRUE;
            return S_OK;
        case VK_UP:
            MoveSelection(-1);
            *pfEaten = TRUE;
            return S_OK;
        case VK_NEXT:
        case VK_OEM_PLUS:
            PageCandidates(+1);
            *pfEaten = TRUE;
            return S_OK;
        case VK_PRIOR:
        case VK_OEM_MINUS:
            PageCandidates(-1);
            *pfEaten = TRUE;
            return S_OK;
        default:
            if ((wParam >= '1' && wParam <= '9') || (wParam >= VK_NUMPAD1 && wParam <= VK_NUMPAD9)) {
                const int offset = (wParam >= VK_NUMPAD1) ? static_cast<int>(wParam - VK_NUMPAD1)
                                                          : static_cast<int>(wParam - '1');
                const int pageStart = (selected_ / kPageSize) * kPageSize;
                const int index = pageStart + offset;
                if (offset >= 0 && offset < kPageSize && index >= 0 &&
                    index < static_cast<int>(candidates_.size())) {
                    CommitCandidate(index);
                }
                *pfEaten = TRUE;
                return S_OK;
            }
            // Any other key: commit the current candidate (or raw pinyin). If it is a
            // Chinese punctuation key, emit the full-width mark and eat the key; otherwise
            // let the original key reach the application.
            CommitCurrentOrRaw();
            if (chinesePunctuation_ && InsertMappedPunctuation(pic, wParam, shift)) {
                *pfEaten = TRUE;
            } else {
                *pfEaten = FALSE;
            }
            return S_OK;
    }
}

HRESULT TextService::OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    (void)lParam;
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    if (!threadMgr_ || !IsShiftKey(wParam)) return S_OK;

    const bool tap = shiftTapCandidate_ && !(GetKeyState(VK_CONTROL) & 0x8000) &&
                     !(GetKeyState(VK_MENU) & 0x8000);
    shiftTapCandidate_ = false;
    if (tap) {
        if (pic) SyncContext(pic);
        ToggleMode();
        *pfEaten = TRUE;
    }
    return S_OK;
}

HRESULT TextService::OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) {
    (void)pic;
    (void)rguid;
    if (pfEaten) *pfEaten = FALSE;
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfThreadMgrEventSink
// ---------------------------------------------------------------------------

HRESULT TextService::OnInitDocumentMgr(ITfDocumentMgr* pdim) {
    (void)pdim;
    return S_OK;
}

HRESULT TextService::OnUninitDocumentMgr(ITfDocumentMgr* pdim) {
    if (context_ && pdim) {
        ComPtr<ITfDocumentMgr> documentMgr;
        if (SUCCEEDED(context_->GetDocumentMgr(&documentMgr)) && documentMgr.Get() == pdim) {
            ResetCompositionPointers();
            ResetInputState();
            SetCurrentContext(nullptr);
        }
    }
    return S_OK;
}

HRESULT TextService::OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* pdimPrevFocus) {
    (void)pdimPrevFocus;
    ITfContext* pic = nullptr;
    if (pdimFocus) {
        // GetTop returns an AddRef'd context pointer.
        if (FAILED(pdimFocus->GetTop(&pic))) pic = nullptr;
    }
    if (pic == context_) {
        if (pic) pic->Release();
        return S_OK;
    }
    ResetCompositionPointers();
    ResetInputState();
    shiftTapCandidate_ = false;
    SetCurrentContext(pic);
    if (pic) pic->Release();
    return S_OK;
}

HRESULT TextService::OnPushContext(ITfContext* pic) {
    if (pic == context_) return S_OK;
    ResetCompositionPointers();
    ResetInputState();
    shiftTapCandidate_ = false;
    SetCurrentContext(pic);
    return S_OK;
}

HRESULT TextService::OnPopContext(ITfContext* pic) {
    if (pic != context_) return S_OK;
    ResetCompositionPointers();
    ResetInputState();
    shiftTapCandidate_ = false;
    SetCurrentContext(nullptr);
    if (threadMgr_) {
        ITfDocumentMgr* focus = nullptr;
        if (SUCCEEDED(threadMgr_->GetFocus(&focus)) && focus) {
            ITfContext* top = nullptr;
            if (SUCCEEDED(focus->GetTop(&top)) && top) {
                SetCurrentContext(top);
                top->Release();
            }
            focus->Release();
        }
    }
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfCompositionSink
// ---------------------------------------------------------------------------

HRESULT TextService::OnCompositionTerminated(TfEditCookie ec, ITfComposition* pComposition) {
    if (pComposition && composition_ && pComposition == composition_) {
        // TSF terminated the composition externally (focus stolen by a screenshot overlay,
        // window switch, click elsewhere, ...). Leaving the raw pinyin in the document is
        // confusing, so try to replace it with the currently highlighted candidate using
        // the edit cookie TSF handed us. If the document is already unavailable this fails
        // harmlessly and the host keeps its existing text.
        std::wstring commitWord;
        std::wstring canonicalPinyin;
        bool recordable = false;
        if (!candidates_.empty() && selected_ >= 0 && selected_ < static_cast<int>(candidates_.size())) {
            const Candidate& chosen = candidates_[selected_];
            commitWord = chosen.word;
            if (!chosen.rawFallback) {
                canonicalPinyin = chosen.pinyin;
                recordable = !chosen.sentence;
            }
        } else if (!input_.empty()) {
            commitWord = input_;
        }

        HRESULT editResult = E_FAIL;
        if (!commitWord.empty()) {
            ComPtr<ITfRange> range;
            if (FAILED(pComposition->GetRange(&range)) || !range) {
                // Fall back to the range we kept while composing.
                if (compositionRange_) {
                    range = compositionRange_;
                }
            }
            if (range) {
                HRESULT hrSet = range->SetText(ec, 0, commitWord.c_str(), static_cast<LONG>(commitWord.size()));
                if (SUCCEEDED(hrSet)) {
                    range->Collapse(ec, TF_ANCHOR_END);
                    TF_SELECTION selection{};
                    selection.range = range.Get();
                    selection.style.ase = TF_AE_END;
                    selection.style.fInterimChar = FALSE;
                    if (context_) context_->SetSelection(ec, 1, &selection);
                    editResult = S_OK;
                } else {
                    editResult = hrSet;
                }
            }
        }

        ResetCompositionPointers();
        // Keep the candidate bar painted briefly so screenshot tools that capture the
        // desktop only after stealing focus still include it. It auto-hides via a freeze
        // timer, and the next composition/input replaces or hides it immediately.
        input_.clear();
        candidates_.clear();
        selected_ = 0;
        hasCaretRect_ = false;
        candidateWindow_.FreezeForCapture(2000);
        if (SUCCEEDED(editResult) && recordable && lexiconInitialized_ && !canonicalPinyin.empty()) {
            std::string error;
            if (!lexicon_.RecordCommit(canonicalPinyin, commitWord, &error)) {
                LogIme("RecordCommit warning after external termination: " + error);
            }
        }
        LogIme(std::string("composition terminated externally; commit=") +
               (SUCCEEDED(editResult) ? "ok" : "failed") + " edit=" + Hex(editResult));
    }
    return S_OK;
}

}  // namespace yim
