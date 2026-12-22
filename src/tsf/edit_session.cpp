#include "edit_session.h"

namespace yim {

EditSession::EditSession(Callback callback) : callback_(std::move(callback)) {}

HRESULT EditSession::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_ITfEditSession) {
        *ppvObject = static_cast<ITfEditSession*>(this);
        AddRef();
        return S_OK;
    }
    *ppvObject = nullptr;
    return E_NOINTERFACE;
}

ULONG EditSession::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&refCount_));
}

ULONG EditSession::Release() {
    LONG count = InterlockedDecrement(&refCount_);
    if (count == 0) delete this;
    return static_cast<ULONG>(count);
}

HRESULT EditSession::DoEditSession(TfEditCookie ec) {
    if (!callback_) return S_OK;
    return callback_(ec);
}

}  // namespace yim
