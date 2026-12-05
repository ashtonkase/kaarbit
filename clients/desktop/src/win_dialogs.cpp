#include "win_dialogs.hpp"

#include <ShObjIdl.h>
#include <shellapi.h>
#include <system_error>

namespace desktop::ui {

namespace {

bool run_open_dialog(
    HWND owner,
    DWORD options,
    const COMDLG_FILTERSPEC* filter,
    UINT filter_count,
    std::filesystem::path& out_path) {
    IFileOpenDialog* dialog = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_FileOpenDialog,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog));
    if (FAILED(hr) || !dialog) {
        return false;
    }

    DWORD cur_options = 0;
    if (SUCCEEDED(dialog->GetOptions(&cur_options))) {
        (void)dialog->SetOptions(cur_options | options);
    }

    if (filter && filter_count > 0U) {
        (void)dialog->SetFileTypes(filter_count, filter);
        (void)dialog->SetFileTypeIndex(1U);
    }

    bool ok = false;
    hr = dialog->Show(owner);
    if (SUCCEEDED(hr)) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            PWSTR psz_path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz_path)) && psz_path) {
                out_path = std::filesystem::path(psz_path);
                CoTaskMemFree(psz_path);
                ok = true;
            }
            item->Release();
        }
    }

    dialog->Release();
    return ok;
}

} // namespace

bool pick_folder_dialog(HWND owner, std::filesystem::path& out_path) {
    return run_open_dialog(
        owner,
        FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM,
        nullptr,
        0U,
        out_path);
}

bool pick_wav_file_dialog(HWND owner, std::filesystem::path& out_path) {
    static constexpr COMDLG_FILTERSPEC kFilters[] = {
        {L"WAV Audio (*.wav)", L"*.wav"},
        {L"All Files (*.*)", L"*.*"},
    };
    return run_open_dialog(
        owner,
        FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM,
        kFilters,
        2U,
        out_path);
}

bool pick_video_file_dialog(HWND owner, std::filesystem::path& out_path) {
    static constexpr COMDLG_FILTERSPEC kFilters[] = {
        {L"Video Files (*.mp4;*.mov;*.mkv;*.webm;*.avi)", L"*.mp4;*.mov;*.mkv;*.webm;*.avi"},
        {L"All Files (*.*)", L"*.*"},
    };
    return run_open_dialog(
        owner,
        FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM,
        kFilters,
        2U,
        out_path);
}

bool pick_image_file_dialog(HWND owner, std::filesystem::path& out_path) {
    static constexpr COMDLG_FILTERSPEC kFilters[] = {
        {L"Image Files (*.png;*.jpg;*.jpeg;*.bmp)", L"*.png;*.jpg;*.jpeg;*.bmp"},
        {L"All Files (*.*)", L"*.*"},
    };
    return run_open_dialog(
        owner,
        FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM,
        kFilters,
        2U,
        out_path);
}

bool pick_subtitle_file_dialog(HWND owner, std::filesystem::path& out_path) {
    static constexpr COMDLG_FILTERSPEC kFilters[] = {
        {L"Subtitle Files (*.srt;*.vtt)", L"*.srt;*.vtt"},
        {L"All Files (*.*)", L"*.*"},
    };
    return run_open_dialog(
        owner,
        FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM,
        kFilters,
        2U,
        out_path);
}

bool pick_save_csv_dialog(HWND owner, std::filesystem::path& out_path) {
    IFileSaveDialog* dialog = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_FileSaveDialog,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog));
    if (FAILED(hr) || !dialog) {
        return false;
    }

    static constexpr COMDLG_FILTERSPEC kFilters[] = {
        {L"CSV Ledger (*.csv)", L"*.csv"},
        {L"All Files (*.*)", L"*.*"},
    };
    (void)dialog->SetFileTypes(2U, kFilters);
    (void)dialog->SetFileTypeIndex(1U);
    (void)dialog->SetDefaultExtension(L"csv");
    (void)dialog->SetFileName(L"kaarbit_sales_invoices.csv");

    DWORD cur_options = 0;
    if (SUCCEEDED(dialog->GetOptions(&cur_options))) {
        (void)dialog->SetOptions(cur_options | FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
    }

    bool ok = false;
    hr = dialog->Show(owner);
    if (SUCCEEDED(hr)) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            PWSTR psz_path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz_path)) && psz_path) {
                out_path = std::filesystem::path(psz_path);
                CoTaskMemFree(psz_path);
                ok = true;
            }
            item->Release();
        }
    }

    dialog->Release();
    return ok;
}

bool open_folder_in_explorer(HWND owner, const std::filesystem::path& folder_path, std::string& out_error) {
    if (folder_path.empty()) {
        out_error = "Folder path is empty";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(folder_path, ec);
    if (ec) {
        out_error = "Failed to create folder: " + ec.message();
        return false;
    }
    const std::string path_str = folder_path.string();
    const HINSTANCE res = ShellExecuteA(owner, "open", path_str.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        out_error = "Failed to open File Explorer (code " + std::to_string(reinterpret_cast<INT_PTR>(res)) + ")";
        return false;
    }
    return true;
}

bool open_url_in_browser(HWND owner, const std::string& url, std::string& out_error) {
    if (!url.starts_with("http://") && !url.starts_with("https://")) {
        out_error = "Checkout URL must start with http:// or https://";
        return false;
    }
    const HINSTANCE res = ShellExecuteA(owner, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        out_error = "Failed to open browser (code " + std::to_string(reinterpret_cast<INT_PTR>(res)) + ")";
        return false;
    }
    return true;
}

} // namespace desktop::ui
