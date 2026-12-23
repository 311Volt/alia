#ifdef ALIA_COMPILE_PLATFORM_BACKEND_WIN32
#include "win32_ops.hpp"
#include "win32_strings.hpp"
#include "../../events/event_source_impl.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <cwchar>
#include <stdexcept>

namespace alia {
    using detail::utf16_to_utf8;
    using detail::utf8_to_utf16;

    namespace {

        HWND get_hwnd(const window *parent) {
            if (parent) {
                return static_cast<HWND>(parent->native_handle());
            }
            return nullptr;
        }

    } // namespace

    message_box_result win32_message_box(
        os_context_handle *, const char *title, const char *message, message_box_buttons buttons, message_box_icon icon,
        const window *parent
    ) {
        UINT type = 0;

        switch (buttons) {
        case message_box_buttons::ok:                 type |= MB_OK; break;
        case message_box_buttons::ok_cancel:          type |= MB_OKCANCEL; break;
        case message_box_buttons::yes_no:             type |= MB_YESNO; break;
        case message_box_buttons::yes_no_cancel:      type |= MB_YESNOCANCEL; break;
        case message_box_buttons::retry_cancel:       type |= MB_RETRYCANCEL; break;
        case message_box_buttons::abort_retry_ignore: type |= MB_ABORTRETRYIGNORE; break;
        }

        switch (icon) {
        case message_box_icon::none:     break;
        case message_box_icon::info:     type |= MB_ICONINFORMATION; break;
        case message_box_icon::warning:  type |= MB_ICONWARNING; break;
        case message_box_icon::error:    type |= MB_ICONERROR; break;
        case message_box_icon::question: type |= MB_ICONQUESTION; break;
        }

        int result = MessageBoxW(get_hwnd(parent), utf8_to_utf16(message).c_str(), utf8_to_utf16(title).c_str(), type);

        switch (result) {
        case IDOK:     return message_box_result::ok;
        case IDCANCEL: return message_box_result::cancel;
        case IDYES:    return message_box_result::yes;
        case IDNO:     return message_box_result::no;
        case IDRETRY:  return message_box_result::retry;
        case IDABORT:  return message_box_result::abort;
        case IDIGNORE: return message_box_result::ignore;
        default:       return message_box_result::cancel;
        }
    }

    namespace {
        struct com_initializer {
            HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

            ~com_initializer() {
                if (SUCCEEDED(result))
                    CoUninitialize();
            }
        };

        // "description\0patterns\0...\0"; c_str() supplies the second terminator.
        std::wstring legacy_filter(const std::vector<file_filter> &filters) {
            std::wstring result;
            for (const auto &f : filters) {
                result += utf8_to_utf16(f.description);
                result += L'\0';
                result += utf8_to_utf16(f.patterns);
                result += L'\0';
            }
            return result;
        }

        // Runs GetOpenFileNameW or GetSaveFileNameW and returns the raw result buffer, or nothing if the user
        // cancelled or the dialog failed.
        std::optional<std::wstring> run_file_name_dialog(
            decltype(&GetOpenFileNameW) show, const window *parent, const char *title,
            const file_dialog_options &options, DWORD flags
        ) {
            const std::wstring wtitle = utf8_to_utf16(title);
            const std::wstring filter = legacy_filter(options.filters);
            const std::wstring directory = utf8_to_utf16(std::string_view(options.initial_path));
            const std::wstring extension = utf8_to_utf16(std::string_view(options.default_extension));
            std::wstring buffer(65536, L'\0');

            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = get_hwnd(parent);
            ofn.lpstrFilter = filter.empty() ? nullptr : filter.c_str();
            ofn.lpstrFile = buffer.data();
            ofn.nMaxFile = static_cast<DWORD>(buffer.size());
            ofn.lpstrInitialDir = directory.empty() ? nullptr : directory.c_str();
            ofn.lpstrTitle = wtitle.c_str();
            ofn.lpstrDefExt = extension.empty() ? nullptr : extension.c_str();
            ofn.Flags = flags | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST;
            if (options.show_hidden)
                ofn.Flags |= OFN_FORCESHOWHIDDEN;

            if (!show(&ofn))
                return std::nullopt;
            return buffer;
        }

        int CALLBACK select_initial_folder(HWND hwnd, UINT msg, LPARAM, LPARAM data) {
            if (msg == BFFM_INITIALIZED && data)
                SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
            return 0;
        }
    } // namespace

    std::optional<std::string> win32_show_legacy_open_file_dialog(
        os_context_handle *, const window *parent, const char *title, const file_dialog_options &options
    ) {
        const auto buffer = run_file_name_dialog(GetOpenFileNameW, parent, title, options, OFN_FILEMUSTEXIST);
        if (!buffer)
            return std::nullopt;
        return utf16_to_utf8(buffer->c_str());
    }

    std::vector<std::string> win32_show_legacy_open_files_dialog(
        os_context_handle *, const window *parent, const char *title, const file_dialog_options &options
    ) {
        const auto buffer = run_file_name_dialog(
            GetOpenFileNameW, parent, title, options, OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT
        );
        if (!buffer)
            return {};

        // The buffer holds either one full path, or a directory followed by the file names in it. Each string is
        // null-terminated and an empty one ends the list.
        const wchar_t *first = buffer->c_str();
        const wchar_t *name = first + std::wcslen(first) + 1;
        if (!*name)
            return {utf16_to_utf8(first)};

        std::wstring directory = first;
        if (directory.back() != L'\\')
            directory += L'\\';
        std::vector<std::string> result;
        for (; *name; name += std::wcslen(name) + 1)
            result.push_back(utf16_to_utf8((directory + name).c_str()));
        return result;
    }

    std::optional<std::string> win32_show_legacy_save_file_dialog(
        os_context_handle *, const window *parent, const char *title, const file_dialog_options &options
    ) {
        const auto buffer = run_file_name_dialog(GetSaveFileNameW, parent, title, options, OFN_OVERWRITEPROMPT);
        if (!buffer)
            return std::nullopt;
        return utf16_to_utf8(buffer->c_str());
    }

    std::optional<std::string> win32_show_legacy_folder_dialog(
        os_context_handle *, const window *parent, const char *title, std::string_view initial_path
    ) {
        com_initializer com;
        const std::wstring wtitle = utf8_to_utf16(title);
        const std::wstring initial = utf8_to_utf16(initial_path);

        BROWSEINFOW info{};
        info.hwndOwner = get_hwnd(parent);
        info.lpszTitle = wtitle.c_str();
        info.ulFlags = BIF_RETURNONLYFSDIRS;
        // The resizable dialog needs a single-threaded apartment.
        if (SUCCEEDED(com.result))
            info.ulFlags |= BIF_NEWDIALOGSTYLE;
        info.lpfn = select_initial_folder;
        info.lParam = initial.empty() ? 0 : reinterpret_cast<LPARAM>(initial.c_str());

        PIDLIST_ABSOLUTE item = SHBrowseForFolderW(&info);
        if (!item)
            return std::nullopt;

        std::optional<std::string> result;
        wchar_t path[MAX_PATH];
        if (SHGetPathFromIDListW(item, path))
            result = utf16_to_utf8(path);
        CoTaskMemFree(item);
        return result;
    }

    // text_log implementation
    win32_text_log::win32_text_log(const char *title_str, bool mono)
        : monospace(mono), title(utf8_to_utf16(title_str)) {
        register_class();
        hwnd = CreateWindowExW(
            0,
            L"AliaTextLog",
            title.c_str(),
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            600,
            400,
            nullptr,
            nullptr,
            GetModuleHandle(nullptr),
            this
        );

        if (!hwnd)
            throw std::runtime_error("text_log: CreateWindowExW failed");
        edit_hwnd = CreateWindowExW(
            0,
            L"EDIT",
            L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL |
                ES_READONLY,
            0,
            0,
            0,
            0,
            hwnd,
            nullptr,
            GetModuleHandle(nullptr),
            nullptr
        );

        if (monospace) {
            font = CreateFontW(
                16,
                0,
                0,
                0,
                FW_NORMAL,
                FALSE,
                FALSE,
                FALSE,
                ANSI_CHARSET,
                OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,
                DEFAULT_QUALITY,
                FIXED_PITCH | FF_MODERN,
                L"Courier New"
            );
            SendMessage(edit_hwnd, WM_SETFONT, (WPARAM)font, TRUE);
        } else {
            NONCLIENTMETRICSW ncm{};
            ncm.cbSize = sizeof(ncm);
            if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(NONCLIENTMETRICSW), &ncm, 0)) {
                font = CreateFontIndirectW(&ncm.lfMessageFont);
                SendMessage(edit_hwnd, WM_SETFONT, (WPARAM)font, TRUE);
            }
        }
    }

    win32_text_log::~win32_text_log() {
        if (hwnd)
            DestroyWindow(hwnd);
        if (font)
            DeleteObject(font);
    }

    void win32_text_log::register_class() {
        static bool registered = false;
        if (registered)
            return;
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpszClassName = L"AliaTextLog";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        RegisterClassExW(&wc);
        registered = true;
    }

    LRESULT CALLBACK win32_text_log::wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
        win32_text_log *self = reinterpret_cast<win32_text_log *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            CREATESTRUCTW *cs = reinterpret_cast<CREATESTRUCTW *>(lparam);
            self = reinterpret_cast<win32_text_log *>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }

        if (self) {
            switch (msg) {
            case WM_SIZE: {
                int w = LOWORD(lparam);
                int h = HIWORD(lparam);
                MoveWindow(self->edit_hwnd, 0, 0, w, h, TRUE);
                return 0;
            }
            case WM_CLOSE: {
                self->events.emit(window_close_event{});
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            }
        }
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }

    void win32_text_log::append(const char *text) {
        std::wstring wtext = utf8_to_utf16(text);
        // Replace \n with \r\n for Windows EDIT control
        std::wstring processed;
        processed.reserve(wtext.size() * 1.1);
        for (wchar_t c : wtext) {
            if (c == L'\n')
                processed += L"\r\n";
            else
                processed += c;
        }

        int len = GetWindowTextLengthW(edit_hwnd);
        SendMessageW(edit_hwnd, EM_SETSEL, (WPARAM)len, (LPARAM)len);
        SendMessageW(edit_hwnd, EM_REPLACESEL, FALSE, (LPARAM)processed.c_str());
        SendMessageW(edit_hwnd, WM_VSCROLL, SB_BOTTOM, 0);
    }

    void win32_text_log::clear() {
        SetWindowTextW(edit_hwnd, L"");
    }
} // namespace alia

#endif
