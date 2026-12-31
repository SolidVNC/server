// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The credential provider of SolidVNC, for Windows Vista and later.
//
// The logon screen of Windows loads this library. If a user connects with a
// correct user name and password, the service offers them, and this library
// logs the user on. At all other times it shows nothing.
#include <windows.h>

#include <credentialprovider.h>
#include <ntsecapi.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <thread>

#include "logon_pipe.h"
#include "solidvnc/base/text.h"
#include "solidvnc/base/unicode.h"

using namespace solidvnc;
using namespace solidvnc::server;

namespace {

std::atomic<long> g_objects{0};  ///< Windows can remove the library when there are no objects.

/** The number of this library. It agrees with kLogonProviderId. */
constexpr GUID kProvider = {0x6f0b2c0e, 0x5d0b, 0x4e0c, {0x9c, 0x0a, 0x7b, 0x1c, 0x5e, 0x8d, 0x2a, 0x41}};

/** Does the work of IUnknown for one interface. */
template <class Interface>
class ComObject : public Interface {
public:
    ComObject() { ++g_objects; }
    virtual ~ComObject() { --g_objects; }
    ComObject(const ComObject&) = delete;
    ComObject& operator=(const ComObject&) = delete;

    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++users_); }

    ULONG STDMETHODCALLTYPE Release() override {
        const long left = --users_;
        if (left == 0) delete this;
        return static_cast<ULONG>(left);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) return E_POINTER;
        const bool known = IsEqualGUID(id, __uuidof(IUnknown)) || IsEqualGUID(id, __uuidof(Interface));
        *object = known ? static_cast<Interface*>(this) : nullptr;
        if (known) AddRef();
        return known ? S_OK : E_NOINTERFACE;
    }

private:
    std::atomic<long> users_{1};
};

/** Releases a COM object. */
struct ComRelease {
    void operator()(IUnknown* object) const { object->Release(); }
};
template <class Interface>
using ComPointer = std::unique_ptr<Interface, ComRelease>;

/**
 * Copy a text for Windows, which releases it.
 * @param text  The text.
 * @param copy  Gets the copy.
 */
HRESULT copyText(const wchar_t* text, LPWSTR* copy) {
    const std::size_t size = (std::wcslen(text) + 1) * sizeof(wchar_t);
    *copy = static_cast<LPWSTR>(CoTaskMemAlloc(size));
    if (!*copy) return E_OUTOFMEMORY;
    std::memcpy(*copy, text, size);
    return S_OK;
}

/** Get the number of the package that examines the sign-in, for local accounts and for domains. */
std::optional<ULONG> negotiatePackage() {
    HANDLE connection = nullptr;
    if (LsaConnectUntrusted(&connection) != 0) return std::nullopt;
    char name[] = "Negotiate";
    LSA_STRING text{sizeof name - 1, sizeof name, name};
    ULONG package = 0;
    const bool found = LsaLookupAuthenticationPackage(connection, &text, &package) == 0;
    LsaDeregisterLogonProcess(connection);
    return found ? std::optional(package) : std::nullopt;
}

/**
 * Put a sign-in into the memory block that Windows expects.
 * @param data    The sign-in.
 * @param unlock  True to unlock the computer, false to log on.
 * @param result  Gets the block.
 */
HRESULT serialize(const LogonData& data, bool unlock, CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION& result) {
    const auto package = negotiatePackage();
    if (!package) return E_FAIL;
    std::wstring texts[] = {utf8ToWide(data.domain), utf8ToWide(data.user), utf8ToWide(data.password)};
    std::size_t size = sizeof(KERB_INTERACTIVE_UNLOCK_LOGON);
    for (const std::wstring& text : texts) size += text.size() * sizeof(wchar_t);
    auto* block = static_cast<BYTE*>(CoTaskMemAlloc(size));
    if (!block) return E_OUTOFMEMORY;
    std::memset(block, 0, size);

    auto& logon = reinterpret_cast<KERB_INTERACTIVE_UNLOCK_LOGON*>(block)->Logon;
    logon.MessageType = unlock ? KerbWorkstationUnlockLogon : KerbInteractiveLogon;
    UNICODE_STRING* targets[] = {&logon.LogonDomainName, &logon.UserName, &logon.Password};
    std::size_t position = sizeof(KERB_INTERACTIVE_UNLOCK_LOGON);
    for (int i = 0; i < 3; ++i) {
        const std::size_t bytes = texts[i].size() * sizeof(wchar_t);
        std::memcpy(block + position, texts[i].data(), bytes);
        targets[i]->Length = targets[i]->MaximumLength = static_cast<USHORT>(bytes);
        // The block goes to a different process, thus Windows expects a distance and not an address.
        targets[i]->Buffer = reinterpret_cast<PWSTR>(position);
        position += bytes;
    }
    SecureZeroMemory(texts[2].data(), texts[2].size() * sizeof(wchar_t));
    result.ulAuthenticationPackage = *package;
    result.clsidCredentialProvider = kProvider;
    result.cbSerialization = static_cast<ULONG>(size);
    result.rgbSerialization = block;
    return S_OK;
}

/** The entry on the logon screen while it uses the sign-in. It has only a label. */
class Credential : public ComObject<ICredentialProviderCredential> {
public:
    /**
     * Make the entry.
     * @param data    The sign-in.
     * @param unlock  True to unlock the computer, false to log on.
     */
    Credential(LogonData data, bool unlock) : data_(std::move(data)), unlock_(unlock) {}

    HRESULT STDMETHODCALLTYPE Advise(ICredentialProviderCredentialEvents*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UnAdvise() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetSelected(BOOL* automatic) override {
        *automatic = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDeselected() override { return S_OK; }

    HRESULT STDMETHODCALLTYPE GetFieldState(DWORD, CREDENTIAL_PROVIDER_FIELD_STATE* state,
                                            CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE* interactive) override {
        *state = CPFS_DISPLAY_IN_BOTH;
        *interactive = CPFIS_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStringValue(DWORD, LPWSTR* text) override { return copyText(L"SolidVNC", text); }

    HRESULT STDMETHODCALLTYPE GetSerialization(CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* response,
                                               CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* result, LPWSTR* text,
                                               CREDENTIAL_PROVIDER_STATUS_ICON* icon) override {
        *text = nullptr;
        *icon = CPSI_NONE;
        *response = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
        const std::scoped_lock lock(mutex_);
        // Use a sign-in only one time, because repeated errors can lock an account.
        if (data_.user.empty()) return E_UNEXPECTED;
        const HRESULT outcome = serialize(data_, unlock_, *result);
        clear();
        if (SUCCEEDED(outcome)) *response = CPGSR_RETURN_CREDENTIAL_FINISHED;
        return outcome;
    }

    HRESULT STDMETHODCALLTYPE ReportResult(NTSTATUS, NTSTATUS, LPWSTR* text,
                                           CREDENTIAL_PROVIDER_STATUS_ICON* icon) override {
        *text = nullptr;
        *icon = CPSI_NONE;
        return S_OK;
    }

    /** Tell if Windows did not get the sign-in yet. */
    bool waiting() {
        const std::scoped_lock lock(mutex_);
        return !data_.user.empty();
    }

    /** Remove the sign-in from the memory. */
    void discard() {
        const std::scoped_lock lock(mutex_);
        clear();
    }

    // The entry does not have these fields.
    HRESULT STDMETHODCALLTYPE GetBitmapValue(DWORD, HBITMAP*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCheckboxValue(DWORD, BOOL*, LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSubmitButtonValue(DWORD, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetComboBoxValueCount(DWORD, DWORD*, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetComboBoxValueAt(DWORD, DWORD, LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetStringValue(DWORD, LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetCheckboxValue(DWORD, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetComboBoxSelectedValue(DWORD, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CommandLinkClicked(DWORD) override { return E_NOTIMPL; }

private:
    /** Remove the sign-in. The caller has the lock. */
    void clear() {
        data_.user.clear();
        wipe(data_.password);
    }

    std::mutex mutex_;  ///< Protects the sign-in.
    LogonData data_;
    bool unlock_;
};

/** Press the Escape key on the logon screen. It closes a message, for example about an incorrect password. */
void closeMessage() {
    INPUT keys[2] = {};
    for (INPUT& key : keys) {
        key.type = INPUT_KEYBOARD;
        key.ki.wVk = VK_ESCAPE;
    }
    keys[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, keys, sizeof keys[0]);
}

/** Waits for a sign-in from the service while the logon screen operates. */
class Provider : public ComObject<ICredentialProvider> {
public:
    ~Provider() override { stop(); }

    HRESULT STDMETHODCALLTYPE SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO scenario, DWORD) override {
        // Windows also asks for a new password, and for the administrator question. The service has no sign-in for them.
        if (scenario != CPUS_LOGON && scenario != CPUS_UNLOCK_WORKSTATION) return E_NOTIMPL;
        unlock_ = scenario == CPUS_UNLOCK_WORKSTATION;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSerialization(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION*) override {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE Advise(ICredentialProviderEvents* events, UINT_PTR context) override {
        stop();
        events->AddRef();
        events_.reset(events);
        stopped_ = false;
        thread_ = std::thread([this, context] { wait(context); });
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UnAdvise() override {
        stop();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetFieldDescriptorCount(DWORD* count) override {
        *count = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFieldDescriptorAt(DWORD index, CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** field) override {
        if (index != 0) return E_INVALIDARG;
        *field = static_cast<CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR*>(CoTaskMemAlloc(sizeof **field));
        if (!*field) return E_OUTOFMEMORY;
        **field = {};
        (*field)->cpft = CPFT_LARGE_TEXT;
        return copyText(L"SolidVNC", &(*field)->pszLabel);
    }

    HRESULT STDMETHODCALLTYPE GetCredentialCount(DWORD* count, DWORD* standard, BOOL* automatic) override {
        const std::scoped_lock lock(mutex_);
        const bool ready = credential_ != nullptr;
        *count = ready ? 1 : 0;
        *standard = ready ? 0 : CREDENTIAL_PROVIDER_NO_DEFAULT;
        *automatic = std::exchange(automatic_, false);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCredentialAt(DWORD index, ICredentialProviderCredential** credential) override {
        const std::scoped_lock lock(mutex_);
        if (index != 0 || !credential_) return E_INVALIDARG;
        credential_->AddRef();
        *credential = credential_.get();
        return S_OK;
    }

private:
    /** End the thread. */
    void stop() {
        stopped_ = true;
        if (thread_.joinable()) thread_.join();
        events_.reset();
    }

    /**
     * Wait for a sign-in, and tell the logon screen. The function has its own thread.
     * @param context  The number from Advise().
     */
    void wait(UINT_PTR context) {
        while (!stopped_) {
            if (auto data = takeLogon()) use(std::move(*data), context);
            Sleep(200);
        }
    }

    /**
     * Give a sign-in to the logon screen. If a message is open there, Windows ignores the sign-in. Thus try again.
     * @param data     The sign-in.
     * @param context  The number from Advise().
     */
    void use(LogonData data, UINT_PTR context) {
        auto* credential = new (std::nothrow) Credential(std::move(data), unlock_);
        if (!credential) return;
        {
            const std::scoped_lock lock(mutex_);
            credential_.reset(credential);
        }
        for (int attempt = 0; attempt < kAttempts; ++attempt) {
            if (attempt > 0) closeMessage();
            {
                const std::scoped_lock lock(mutex_);
                automatic_ = true;
            }
            events_->CredentialsChanged(context);
            for (int i = 0; i < kAttemptTime / 100; ++i) {
                if (stopped_ || !credential->waiting()) break;
                Sleep(100);
            }
            if (stopped_ || !credential->waiting()) return;
        }
        // Do not keep a password that Windows does not use.
        credential->discard();
    }

    static constexpr int kAttempts = 5;
    static constexpr int kAttemptTime = 3000;  ///< In milliseconds.

    bool unlock_ = false;
    std::atomic<bool> stopped_{true};
    ComPointer<ICredentialProviderEvents> events_;
    std::mutex mutex_;  ///< Protects the values below.
    ComPointer<ICredentialProviderCredential> credential_;
    bool automatic_ = false;
    std::thread thread_;
};

/** Makes providers for Windows. */
class Factory : public ComObject<IClassFactory> {
public:
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID id, void** object) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        const ComPointer<Provider> provider(new (std::nothrow) Provider);
        return provider ? provider->QueryInterface(id, object) : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        g_objects += lock ? 1 : -1;
        return S_OK;
    }
};

}  // namespace

/**
 * Get the object that makes providers. Windows calls this function.
 * @param type    The number of the library.
 * @param id      The interface.
 * @param object  Gets the object.
 */
extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID type, REFIID id, void** object) {
    if (!IsEqualGUID(type, kProvider)) return CLASS_E_CLASSNOTAVAILABLE;
    const ComPointer<Factory> factory(new (std::nothrow) Factory);
    return factory ? factory->QueryInterface(id, object) : E_OUTOFMEMORY;
}

/** Tell if Windows can remove the library from the memory. */
extern "C" HRESULT __stdcall DllCanUnloadNow() { return g_objects == 0 ? S_OK : S_FALSE; }
