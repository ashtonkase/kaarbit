#pragma once

#include <Windows.h>
#include <filesystem>

namespace desktop::ui {

bool pick_folder_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_wav_file_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_video_file_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_image_file_dialog(HWND owner, std::filesystem::path& out_path);
bool pick_save_csv_dialog(HWND owner, std::filesystem::path& out_path);

} // namespace desktop::ui
