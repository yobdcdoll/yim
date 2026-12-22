#pragma once

#include <windows.h>
#include <objbase.h>

namespace yim {

// COM class factory for the YIM text service object.
class ClassFactory final : public IClassFactory {
public:
    ClassFactory();

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppvObject) override;
    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override;

private:
    LONG refCount_ = 1;
};

}  // namespace yim
