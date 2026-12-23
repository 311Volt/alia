#ifdef ALIA_COMPILE_PLATFORM_BACKEND_WIN32
// IFileDialog is declared from Vista on. This must precede every Windows header. Nothing newer than XP may be
// imported statically, or the library stops loading there.
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include "win32_ops.hpp"
#include "win32_strings.hpp"

#include <shlobj.h>
#include <shobjidl.h>
#include <bit>

namespace alia {
    using detail::utf16_to_utf8;
    using detail::utf8_to_utf16;

    namespace {
        using create_shell_item_fn = HRESULT(WINAPI *)(PCWSTR, IBindCtx *, REFIID, void **);

        create_shell_item_fn create_shell_item_proc() {
            static const auto proc = std::bit_cast<create_shell_item_fn>(
                GetProcAddress(GetModuleHandleW(L"shell32.dll"), "SHCreateItemFromParsingName")
            );
            return proc;
        }

        HRESULT create_shell_item(const wchar_t *path, IShellItem **item) {
            return create_shell_item_proc()(path, nullptr, IID_PPV_ARGS(item));
        }

        HWND get_hwnd(const window *parent) {
            return parent ? static_cast<HWND>(parent->native_handle()) : nullptr;
        }

        struct com_initializer {
            HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

            ~com_initializer() {
                if (SUCCEEDED(result))
                    CoUninitialize();
            }
        };
    } // namespace

    namespace detail {
        // SHCreateItemFromParsingName arrived together with IFileDialog, in Vista.
        bool win32_has_file_dialogs() {
            return create_shell_item_proc() != nullptr;
        }
    } // namespace detail

    std::optional<std::string> win32_show_open_file_dialog(
        os_context_handle *, const window *parent, const char *title, const file_dialog_options &options
    ) {
        com_initializer com;
        IFileOpenDialog *pFileOpen;
        HRESULT hr = CoCreateInstance(
            CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void **>(&pFileOpen)
        );

        if (FAILED(hr))
            return std::nullopt;

        pFileOpen->SetTitle(utf8_to_utf16(title).c_str());

        if (!options.filters.empty()) {
            std::vector<COMDLG_FILTERSPEC> specs;
            std::vector<std::wstring> descriptions;
            std::vector<std::wstring> patterns;
            descriptions.reserve(options.filters.size());
            patterns.reserve(options.filters.size());
            for (const auto &f : options.filters) {
                descriptions.push_back(utf8_to_utf16(f.description));
                patterns.push_back(utf8_to_utf16(f.patterns));
                specs.push_back({descriptions.back().c_str(), patterns.back().c_str()});
            }
            pFileOpen->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
        }

        if (!options.initial_path.empty()) {
            IShellItem *pItem;
            hr = create_shell_item(utf8_to_utf16(options.initial_path).c_str(), &pItem);
            if (SUCCEEDED(hr)) {
                pFileOpen->SetFolder(pItem);
                pItem->Release();
            }
        }

        if (!options.default_extension.empty()) {
            pFileOpen->SetDefaultExtension(utf8_to_utf16(options.default_extension).c_str());
        }

        FILEOPENDIALOGOPTIONS fos;
        pFileOpen->GetOptions(&fos);
        if (options.show_hidden)
            fos |= FOS_FORCESHOWHIDDEN;
        pFileOpen->SetOptions(fos);

        hr = pFileOpen->Show(get_hwnd(parent));
        std::optional<std::string> result;

        if (SUCCEEDED(hr)) {
            IShellItem *pItem;
            hr = pFileOpen->GetResult(&pItem);
            if (SUCCEEDED(hr)) {
                PWSTR pszFilePath;
                hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);
                if (SUCCEEDED(hr)) {
                    result = utf16_to_utf8(pszFilePath);
                    CoTaskMemFree(pszFilePath);
                }
                pItem->Release();
            }
        }

        pFileOpen->Release();
        return result;
    }

    std::vector<std::string> win32_show_open_files_dialog(
        os_context_handle *, const window *parent, const char *title, const file_dialog_options &options
    ) {
        com_initializer com;
        IFileOpenDialog *pFileOpen;
        HRESULT hr = CoCreateInstance(
            CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void **>(&pFileOpen)
        );

        if (FAILED(hr))
            return {};

        pFileOpen->SetTitle(utf8_to_utf16(title).c_str());

        if (!options.filters.empty()) {
            std::vector<COMDLG_FILTERSPEC> specs;
            std::vector<std::wstring> descriptions;
            std::vector<std::wstring> patterns;
            descriptions.reserve(options.filters.size());
            patterns.reserve(options.filters.size());
            for (const auto &f : options.filters) {
                descriptions.push_back(utf8_to_utf16(f.description));
                patterns.push_back(utf8_to_utf16(f.patterns));
                specs.push_back({descriptions.back().c_str(), patterns.back().c_str()});
            }
            pFileOpen->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
        }

        FILEOPENDIALOGOPTIONS fos;
        pFileOpen->GetOptions(&fos);
        fos |= FOS_ALLOWMULTISELECT;
        if (options.show_hidden)
            fos |= FOS_FORCESHOWHIDDEN;
        pFileOpen->SetOptions(fos);

        hr = pFileOpen->Show(get_hwnd(parent));
        std::vector<std::string> result;

        if (SUCCEEDED(hr)) {
            IShellItemArray *pItems;
            hr = pFileOpen->GetResults(&pItems);
            if (SUCCEEDED(hr)) {
                DWORD count;
                pItems->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem *pItem;
                    hr = pItems->GetItemAt(i, &pItem);
                    if (SUCCEEDED(hr)) {
                        PWSTR pszFilePath;
                        hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);
                        if (SUCCEEDED(hr)) {
                            result.push_back(utf16_to_utf8(pszFilePath));
                            CoTaskMemFree(pszFilePath);
                        }
                        pItem->Release();
                    }
                }
                pItems->Release();
            }
        }

        pFileOpen->Release();
        return result;
    }

    std::optional<std::string> win32_show_save_file_dialog(
        os_context_handle *, const window *parent, const char *title, const file_dialog_options &options
    ) {
        com_initializer com;
        IFileSaveDialog *pFileSave;
        HRESULT hr = CoCreateInstance(
            CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_IFileSaveDialog, reinterpret_cast<void **>(&pFileSave)
        );

        if (FAILED(hr))
            return std::nullopt;

        pFileSave->SetTitle(utf8_to_utf16(title).c_str());

        if (!options.filters.empty()) {
            std::vector<COMDLG_FILTERSPEC> specs;
            std::vector<std::wstring> descriptions;
            std::vector<std::wstring> patterns;
            descriptions.reserve(options.filters.size());
            patterns.reserve(options.filters.size());
            for (const auto &f : options.filters) {
                descriptions.push_back(utf8_to_utf16(f.description));
                patterns.push_back(utf8_to_utf16(f.patterns));
                specs.push_back({descriptions.back().c_str(), patterns.back().c_str()});
            }
            pFileSave->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
        }

        if (!options.default_extension.empty()) {
            pFileSave->SetDefaultExtension(utf8_to_utf16(options.default_extension).c_str());
        }

        hr = pFileSave->Show(get_hwnd(parent));
        std::optional<std::string> result;

        if (SUCCEEDED(hr)) {
            IShellItem *pItem;
            hr = pFileSave->GetResult(&pItem);
            if (SUCCEEDED(hr)) {
                PWSTR pszFilePath;
                hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);
                if (SUCCEEDED(hr)) {
                    result = utf16_to_utf8(pszFilePath);
                    CoTaskMemFree(pszFilePath);
                }
                pItem->Release();
            }
        }

        pFileSave->Release();
        return result;
    }

    std::optional<std::string>
    win32_show_folder_dialog(os_context_handle *, const window *parent, const char *title, std::string_view initial_path) {
        com_initializer com;
        IFileOpenDialog *pFileOpen;
        HRESULT hr = CoCreateInstance(
            CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void **>(&pFileOpen)
        );

        if (FAILED(hr))
            return std::nullopt;

        pFileOpen->SetTitle(utf8_to_utf16(title).c_str());

        FILEOPENDIALOGOPTIONS fos;
        pFileOpen->GetOptions(&fos);
        fos |= FOS_PICKFOLDERS;
        pFileOpen->SetOptions(fos);

        if (!initial_path.empty()) {
            IShellItem *pItem;
            hr = create_shell_item(utf8_to_utf16(initial_path).c_str(), &pItem);
            if (SUCCEEDED(hr)) {
                pFileOpen->SetFolder(pItem);
                pItem->Release();
            }
        }

        hr = pFileOpen->Show(get_hwnd(parent));
        std::optional<std::string> result;

        if (SUCCEEDED(hr)) {
            IShellItem *pItem;
            hr = pFileOpen->GetResult(&pItem);
            if (SUCCEEDED(hr)) {
                PWSTR pszFilePath;
                hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);
                if (SUCCEEDED(hr)) {
                    result = utf16_to_utf8(pszFilePath);
                    CoTaskMemFree(pszFilePath);
                }
                pItem->Release();
            }
        }

        pFileOpen->Release();
        return result;
    }
} // namespace alia

#endif
