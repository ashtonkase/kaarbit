#include "desktop/desktop_controller.hpp"
#include "resource.h"
#include "ui_shell.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam);

namespace {

ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
UINT g_ResizeWidth = 0;
UINT g_ResizeHeight = 0;
UINT g_BackBufferWidth = 0;
UINT g_BackBufferHeight = 0;
float g_PendingDpiScale = 0.0F;

float get_window_dpi_scale(HWND hwnd) {
    float scale = 1.0F;
    const UINT dpi = (hwnd != nullptr) ? GetDpiForWindow(hwnd) : 0U;
    if (dpi >= 48U) {
        scale = static_cast<float>(dpi) / 96.0F;
    } else if (hwnd != nullptr) {
        scale = ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd);
    }
    return std::clamp(scale, 0.75F, 4.0F);
}

void create_render_target() {
    ID3D11Texture2D* back_buffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer) {
        D3D11_TEXTURE2D_DESC bb_desc{};
        back_buffer->GetDesc(&bb_desc);
        g_BackBufferWidth = bb_desc.Width;
        g_BackBufferHeight = bb_desc.Height;
        (void)g_pd3dDevice->CreateRenderTargetView(back_buffer, nullptr, &g_mainRenderTargetView);
        back_buffer->Release();
    }
}

void cleanup_render_target() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
    g_BackBufferWidth = 0;
    g_BackBufferHeight = 0;
}

bool create_device_d3d(HWND hwnd) {
    RECT client_rc{};
    UINT init_w = 0;
    UINT init_h = 0;
    if (GetClientRect(hwnd, &client_rc)) {
        init_w = (client_rc.right > client_rc.left) ? static_cast<UINT>(client_rc.right - client_rc.left) : 0U;
        init_h = (client_rc.bottom > client_rc.top) ? static_cast<UINT>(client_rc.bottom - client_rc.top) : 0U;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = init_w;
    sd.BufferDesc.Height = init_h;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL feature_levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL created_level{};
    HRESULT res = D3D11CreateDeviceAndSwapChain(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        0,
        feature_levels,
        2,
        D3D11_SDK_VERSION,
        &sd,
        &g_pSwapChain,
        &g_pd3dDevice,
        &created_level,
        &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED) {
        res = D3D11CreateDeviceAndSwapChain(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            0,
            feature_levels,
            2,
            D3D11_SDK_VERSION,
            &sd,
            &g_pSwapChain,
            &g_pd3dDevice,
            &created_level,
            &g_pd3dDeviceContext);
    }
    if (FAILED(res)) {
        return false;
    }
    create_render_target();
    return true;
}

void cleanup_device_d3d() {
    cleanup_render_target();
    if (g_pSwapChain) {
        g_pSwapChain->Release();
        g_pSwapChain = nullptr;
    }
    if (g_pd3dDeviceContext) {
        g_pd3dDeviceContext->Release();
        g_pd3dDeviceContext = nullptr;
    }
    if (g_pd3dDevice) {
        g_pd3dDevice->Release();
        g_pd3dDevice = nullptr;
    }
}

LRESULT WINAPI wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) {
        return TRUE;
    }

    switch (msg) {
        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED) {
                return 0;
            }
            g_ResizeWidth = LOWORD(lparam);
            g_ResizeHeight = HIWORD(lparam);
            return 0;
        case WM_DPICHANGED: {
            const UINT new_dpi = HIWORD(wparam);
            if (new_dpi >= 48U) {
                g_PendingDpiScale = static_cast<float>(new_dpi) / 96.0F;
            }
            if (lparam != 0) {
                const auto* suggested = reinterpret_cast<const RECT*>(lparam);
                SetWindowPos(
                    hwnd,
                    nullptr,
                    suggested->left,
                    suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wparam & 0xFFF0U) == SC_KEYMENU) {
                return 0;
            }
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

std::string wide_to_utf8(std::wstring_view ws) {
    if (ws.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    (void)WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    (void)MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

desktop::DesktopConfig parse_cli_config() {
    std::string profile_name = "default";
    std::string cli_server;
    std::string cli_user;
    std::string cli_handle;
    std::filesystem::path cli_storage;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i + 1 < argc; ++i) {
            const std::wstring_view flag(argv[i]);
            const std::string val = wide_to_utf8(argv[i + 1]);
            if (flag == L"--profile") {
                profile_name = desktop::DesktopController::sanitize_profile_name(val);
                ++i;
            } else if (flag == L"--server") {
                cli_server = val;
                ++i;
            } else if (flag == L"--user") {
                cli_user = val;
                ++i;
            } else if (flag == L"--handle") {
                cli_handle = val;
                ++i;
            } else if (flag == L"--storage") {
                cli_storage = std::filesystem::path(argv[i + 1]);
                ++i;
            }
        }
        LocalFree(argv);
    }

    desktop::DesktopConfig cfg{};
    cfg.profile_name = profile_name;
    cfg.server_http_url = "http://127.0.0.1:8080";
    cfg.user_handle = (profile_name == "default") ? "Creator" : profile_name;
    cfg.storage_dir = cli_storage.empty()
        ? desktop::DesktopController::profile_dir_for(profile_name)
        : cli_storage;
    cfg.state_file_path = cli_storage.empty()
        ? desktop::DesktopController::profile_state_path(profile_name)
        : (cli_storage / "state.json");

    // Load persisted profile state (user_id, server URL, handle, paddle secret).
    desktop::PersistedProfileState saved{};
    std::string load_err;
    if (desktop::DesktopController::load_profile_state(cfg.state_file_path, saved, load_err)) {
        if (!saved.server_http_url.empty()) {
            cfg.server_http_url = saved.server_http_url;
        }
        if (!saved.user_id.empty()) {
            cfg.user_id = saved.user_id;
        }
        if (!saved.user_handle.empty()) {
            cfg.user_handle = saved.user_handle;
        }
        if (!saved.dev_paddle_secret.empty()) {
            cfg.dev_paddle_secret = saved.dev_paddle_secret;
        }
        if (!saved.paystack_email.empty()) {
            cfg.paystack_email = saved.paystack_email;
        }
        if (!saved.download_dir.empty()) {
            cfg.download_dir = std::filesystem::path(saved.download_dir);
        }
    }

    // Explicit CLI flags override persisted profile settings.
    if (!cli_server.empty()) {
        cfg.server_http_url = cli_server;
    }
    if (!cli_user.empty()) {
        cfg.user_id = cli_user;
    }
    if (!cli_handle.empty()) {
        cfg.user_handle = cli_handle;
    }
    if (cfg.user_id.empty()) {
        cfg.user_id = desktop::DesktopController::generate_uuid_v4();
    }

    return cfg;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinstance, HINSTANCE, PWSTR, int) {
    const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        ImGui_ImplWin32_EnableDpiAwareness();
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinstance;
    wc.hIcon = static_cast<HICON>(LoadImageW(
        hinstance,
        MAKEINTRESOURCEW(IDI_KAARBIT_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXICON),
        GetSystemMetrics(SM_CYICON),
        LR_DEFAULTCOLOR | LR_SHARED));
    wc.hIconSm = static_cast<HICON>(LoadImageW(
        hinstance,
        MAKEINTRESOURCEW(IDI_KAARBIT_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR | LR_SHARED));
    wc.lpszClassName = L"KaarbitDesktopClass";
    RegisterClassExW(&wc);

    HMONITOR primary_mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    const float init_scale = std::clamp(ImGui_ImplWin32_GetDpiScaleForMonitor(primary_mon), 0.75F, 4.0F);
    int init_win_w = static_cast<int>(std::lround(1360.0F * init_scale));
    int init_win_h = static_cast<int>(std::lround(840.0F * init_scale));
    int init_win_x = 80;
    int init_win_y = 60;
    MONITORINFO mi{};
    mi.cbSize = sizeof(MONITORINFO);
    if (GetMonitorInfoW(primary_mon, &mi)) {
        const int work_w = static_cast<int>(mi.rcWork.right - mi.rcWork.left);
        const int work_h = static_cast<int>(mi.rcWork.bottom - mi.rcWork.top);
        init_win_w = std::min(init_win_w, std::max(320, work_w - 16));
        init_win_h = std::min(init_win_h, std::max(240, work_h - 16));
        init_win_x = static_cast<int>(mi.rcWork.left) + std::max(0, (work_w - init_win_w) / 2);
        init_win_y = static_cast<int>(mi.rcWork.top) + std::max(0, (work_h - init_win_h) / 2);
    }

    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"KAARBIT Desktop",
        WS_OVERLAPPEDWINDOW,
        init_win_x,
        init_win_y,
        init_win_w,
        init_win_h,
        nullptr,
        nullptr,
        wc.hInstance,
        nullptr);

    if (!create_device_d3d(hwnd)) {
        cleanup_device_d3d();
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        if (SUCCEEDED(com_hr)) {
            CoUninitialize();
        }
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    const float dpi_scale = get_window_dpi_scale(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.FontGlobalScale = 1.0F;
    desktop::ui::apply_kaarbit_dark_theme(dpi_scale);

    desktop::ui::UiState ui_state{};
    ui_state.dpi_scale = dpi_scale;
    desktop::ui::load_kaarbit_fonts(dpi_scale, ui_state.fonts);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    desktop::DesktopController controller;
    const desktop::DesktopConfig initial_cfg = parse_cli_config();
    const std::wstring win_title = L"KAARBIT Desktop [" + utf8_to_wide(initial_cfg.profile_name) + L"]";
    SetWindowTextW(hwnd, win_title.c_str());

    std::string connect_err;
    (void)controller.connect(initial_cfg, connect_err);

    desktop::ui::init_ui_state(ui_state, controller, g_pd3dDevice, g_pd3dDeviceContext);

    bool done = false;
    while (!done) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) {
                done = true;
            }
        }
        if (done) {
            break;
        }

        if (!IsIconic(hwnd)) {
            RECT client_rc{};
            UINT client_w = 0;
            UINT client_h = 0;
            if (GetClientRect(hwnd, &client_rc)) {
                client_w = (client_rc.right > client_rc.left)
                    ? static_cast<UINT>(client_rc.right - client_rc.left)
                    : 0U;
                client_h = (client_rc.bottom > client_rc.top)
                    ? static_cast<UINT>(client_rc.bottom - client_rc.top)
                    : 0U;
            }
            if (client_w > 0U && client_h > 0U &&
                (g_ResizeWidth != 0U || g_ResizeHeight != 0U ||
                 client_w != g_BackBufferWidth || client_h != g_BackBufferHeight)) {
                cleanup_render_target();
                (void)g_pSwapChain->ResizeBuffers(0, client_w, client_h, DXGI_FORMAT_UNKNOWN, 0);
                g_ResizeWidth = 0;
                g_ResizeHeight = 0;
                create_render_target();
            }
        }

        if (g_PendingDpiScale > 0.0F) {
            const float next_scale = std::clamp(g_PendingDpiScale, 0.75F, 4.0F);
            g_PendingDpiScale = 0.0F;
            if (std::abs(next_scale - ui_state.dpi_scale) > 0.01F) {
                ui_state.dpi_scale = next_scale;
                desktop::ui::apply_kaarbit_dark_theme(next_scale);
                desktop::ui::load_kaarbit_fonts(next_scale, ui_state.fonts);
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        desktop::ui::render_ui_frame(hwnd, controller, ui_state);

        ImGui::Render();
        const float clear_col[4] = {0.043F, 0.055F, 0.078F, 1.00F}; // #0B0E14
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_col);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        (void)g_pSwapChain->Present(1, 0);
    }

    controller.disconnect();
    desktop::ui::shutdown_ui_state(ui_state);

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    cleanup_device_d3d();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    if (SUCCEEDED(com_hr)) {
        CoUninitialize();
    }
    return 0;
}
