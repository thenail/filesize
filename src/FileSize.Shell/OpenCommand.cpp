// FileSizeShell.dll: "Open in File Size" on Explorer's right-click menu for
// a folder or a drive, in the Store package. Windows 11 puts a packaged
// app's IExplorerCommand on its own menu (not under "Show more options"),
// and installing a package never needs an administrator. The package
// manifest (packaging\store\Package.appxmanifest) registers this class for
// Explorer; nothing is written to the registry.
//
// The installer adds the same entry as a plain registry command under
// HKEY_CURRENT_USER instead (installer\FileSize.iss), and needs no DLL.

#include <windows.h>
#include <appmodel.h>
#include <shlwapi.h>
#include <shobjidl_core.h>

#include <atomic>
#include <new>
#include <string>

#include "MenuTitles.h"

namespace
{
    // {4BC405AC-8B63-4DDB-92C4-E3662F7B5249}: also in Package.appxmanifest.
    CLSID const CLSID_OpenInFileSize = { 0x4bc405ac, 0x8b63, 0x4ddb, { 0x92, 0xc4, 0xe3, 0x66, 0x2f, 0x7b, 0x52, 0x49 } };

    HMODULE g_module = nullptr;
    std::atomic<long> g_references{ 0 };

    /// The folder this DLL is in: the package's, beside FileSize.exe.
    std::wstring OwnFolder()
    {
        std::wstring path(MAX_PATH, L'\0');
        for (;;)
        {
            DWORD length = GetModuleFileNameW(g_module, path.data(), static_cast<DWORD>(path.size()));
            if (length == 0) return {};
            if (length < path.size())
            {
                path.resize(length);
                break;
            }
            path.resize(path.size() * 2);
        }
        return path.substr(0, path.find_last_of(L'\\'));
    }

    /// The menu's text in the language Windows' own menus are in - the one
    /// the app picks too (Strings.cpp) - or failing that, English.
    wchar_t const* Title()
    {
        wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
        if (LCIDToLocaleName(GetUserDefaultUILanguage(), name, LOCALE_NAME_MAX_LENGTH, 0) == 0) return FileSize::Shell::MenuTitles[0].Text;
        std::wstring language = name;

        // Chinese is named by script, Norwegian Nynorsk takes Bokmål, and
        // Portuguese without a region takes Portugal's.
        if (_wcsnicmp(name, L"zh", 2) == 0)
            language = (language.find(L"Hant") != std::wstring::npos || _wcsicmp(name, L"zh-TW") == 0 ||
                        _wcsicmp(name, L"zh-HK") == 0 || _wcsicmp(name, L"zh-MO") == 0)
                           ? L"zh-Hant" : L"zh-Hans";
        else if (_wcsnicmp(name, L"nn", 2) == 0 || _wcsnicmp(name, L"no", 2) == 0) language = L"nb";
        else if (_wcsicmp(name, L"pt") == 0) language = L"pt-PT";

        // An exact match (pt-BR), then the language alone (da-DK takes da).
        for (auto const& title : FileSize::Shell::MenuTitles)
            if (_wcsicmp(title.Language, language.c_str()) == 0) return title.Text;
        std::wstring base = language.substr(0, language.find(L'-'));
        for (auto const& title : FileSize::Shell::MenuTitles)
            if (_wcsicmp(title.Language, base.c_str()) == 0) return title.Text;
        return FileSize::Shell::MenuTitles[0].Text;
    }

    /// The folder or drive right-clicked, as "C:\Users" or "D:" - the app
    /// opens drives by letter, so anything else (a network path, a library,
    /// This PC) gets no menu entry.
    std::wstring FolderOf(IShellItemArray* items)
    {
        DWORD count = 0;
        if (!items || FAILED(items->GetCount(&count)) || count != 1) return {};

        IShellItem* item = nullptr;
        if (FAILED(items->GetItemAt(0, &item))) return {};

        std::wstring folder;
        SFGAOF attributes = 0;
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetAttributes(SFGAO_FOLDER | SFGAO_FILESYSTEM, &attributes)) &&
            (attributes & (SFGAO_FOLDER | SFGAO_FILESYSTEM)) == (SFGAO_FOLDER | SFGAO_FILESYSTEM) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        {
            folder = path;
            CoTaskMemFree(path);
        }
        item->Release();

        if (folder.size() < 2 || folder[1] != L':' || !iswalpha(folder[0])) return {};
        // No trailing backslash: "--open=C:\" would end in \" on the command
        // line, which reads as a quote. The app adds it back to a bare "C:".
        while (!folder.empty() && folder.back() == L'\\') folder.pop_back();
        return folder;
    }

    /// Starts File Size on the folder: the running one shows it instead
    /// (Main.cpp). Through the package's own entry point where it can, so
    /// the app runs as the packaged app; else the exe beside this DLL.
    HRESULT Open(std::wstring const& folder)
    {
        std::wstring arguments = L"\"--open=" + folder + L"\"";
        std::wstring dir = OwnFolder();

        // The package's family name gives the app's ID: the surrogate this
        // runs in has the package's identity, and failing that, the folder
        // the Store installs it in is named after the package.
        wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
        UINT32 length = ARRAYSIZE(family);
        bool packaged = GetCurrentPackageFamilyName(&length, family) == ERROR_SUCCESS;
        if (!packaged)
        {
            std::wstring fullName = dir.substr(dir.find_last_of(L'\\') + 1);
            length = ARRAYSIZE(family);
            packaged = PackageFamilyNameFromFullName(fullName.c_str(), &length, family) == ERROR_SUCCESS;
        }
        if (packaged)
        {
            IApplicationActivationManager* manager = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                           IID_PPV_ARGS(&manager))))
            {
                std::wstring app = std::wstring(family) + L"!FileSize";
                DWORD process = 0;
                HRESULT hr = manager->ActivateApplication(app.c_str(), arguments.c_str(), AO_NONE, &process);
                manager->Release();
                if (SUCCEEDED(hr)) return hr;
            }
        }

        std::wstring command = L"\"" + dir + L"\\FileSize.exe\" " + arguments;
        STARTUPINFOW startup{ sizeof(startup) };
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
            return HRESULT_FROM_WIN32(GetLastError());
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return S_OK;
    }

    class OpenCommand final : public IExplorerCommand
    {
    public:
        OpenCommand() { ++g_references; }
        ~OpenCommand() { --g_references; }

        // IUnknown
        IFACEMETHODIMP QueryInterface(REFIID riid, void** object) override
        {
            static QITAB const table[] = { QITABENT(OpenCommand, IExplorerCommand), {} };
            return QISearch(this, table, riid, object);
        }
        IFACEMETHODIMP_(ULONG) AddRef() override { return ++m_count; }
        IFACEMETHODIMP_(ULONG) Release() override
        {
            ULONG count = --m_count;
            if (count == 0) delete this;
            return count;
        }

        // IExplorerCommand
        IFACEMETHODIMP GetTitle(IShellItemArray*, LPWSTR* name) override { return SHStrDupW(Title(), name); }

        IFACEMETHODIMP GetIcon(IShellItemArray*, LPWSTR* icon) override
        {
            std::wstring path = OwnFolder() + L"\\FileSize.exe,0";
            return SHStrDupW(path.c_str(), icon);
        }

        IFACEMETHODIMP GetToolTip(IShellItemArray*, LPWSTR* tip) override
        {
            *tip = nullptr;
            return E_NOTIMPL;
        }

        IFACEMETHODIMP GetCanonicalName(GUID* name) override
        {
            *name = CLSID_OpenInFileSize;
            return S_OK;
        }

        IFACEMETHODIMP GetState(IShellItemArray* items, BOOL, EXPCMDSTATE* state) override
        {
            *state = FolderOf(items).empty() ? ECS_HIDDEN : ECS_ENABLED;
            return S_OK;
        }

        IFACEMETHODIMP Invoke(IShellItemArray* items, IBindCtx*) override
        {
            auto folder = FolderOf(items);
            return folder.empty() ? E_INVALIDARG : Open(folder);
        }

        IFACEMETHODIMP GetFlags(EXPCMDFLAGS* flags) override
        {
            *flags = ECF_DEFAULT;
            return S_OK;
        }

        IFACEMETHODIMP EnumSubCommands(IEnumExplorerCommand** commands) override
        {
            *commands = nullptr;
            return E_NOTIMPL;
        }

    private:
        std::atomic<ULONG> m_count{ 1 };
    };

    class Factory final : public IClassFactory
    {
    public:
        IFACEMETHODIMP QueryInterface(REFIID riid, void** object) override
        {
            static QITAB const table[] = { QITABENT(Factory, IClassFactory), {} };
            return QISearch(this, table, riid, object);
        }
        // Static: one for the life of the DLL.
        IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }
        IFACEMETHODIMP_(ULONG) Release() override { return 1; }

        IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** object) override
        {
            *object = nullptr;
            if (outer) return CLASS_E_NOAGGREGATION;
            auto command = new (std::nothrow) OpenCommand();
            if (!command) return E_OUTOFMEMORY;
            HRESULT hr = command->QueryInterface(riid, object);
            command->Release();
            return hr;
        }

        IFACEMETHODIMP LockServer(BOOL lock) override
        {
            if (lock) ++g_references;
            else --g_references;
            return S_OK;
        }
    };

    Factory g_factory;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_module = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

_Check_return_ STDAPI DllGetClassObject(_In_ REFCLSID clsid, _In_ REFIID riid, _Outptr_ LPVOID FAR* object)
{
    *object = nullptr;
    if (clsid != CLSID_OpenInFileSize) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, object);
}

__control_entrypoint(DllExport) STDAPI DllCanUnloadNow()
{
    return g_references == 0 ? S_OK : S_FALSE;
}
