#pragma once

#include <Windows.h>
#include <filesystem>

namespace desktop::ui {

bool pick_folder_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_wav_file_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_video_file_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_image_file_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_subtitle_file_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_save_csv_dialog(HWND owner, std::filesystem::path& out_path);
bool open_folder_in_explorer(HWND owner, const std::filesystem::path& folder_path, std::string& out_error);
bool open_url_in_browser(HWND owner, const std::string& url, std::string& out_error);

} // namespace desktop::ui
