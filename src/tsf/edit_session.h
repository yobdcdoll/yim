#pragma once

#include <msctf.h>

#include <functional>

namespace yim {

// Minimal ITfEditSession adapter. TSF requires all document reads/writes to happen
// inside DoEditSession; the sync RequestEditSession call runs the callback and returns.
class EditSession final : public ITfEditSession {
public:
    using Callback = std::function<HRESULT(TfEditCookie)>;

    explicit EditSession(Callback callback);

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie ec) override;

private:
    LONG refCount_ = 1;
    Callback callback_;
};

}  // namespace yim
