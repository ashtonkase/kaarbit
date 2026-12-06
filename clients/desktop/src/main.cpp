#include "desktop/desktop_controller.hpp"
#include "resource.h"
#include "ui_shell.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <shellapi.h>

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

void create_render_target() {
    ID3D11Texture2D* back_buffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer) {
        (void)g_pd3dDevice->CreateRenderTargetView(back_buffer, nullptr, &g_mainRenderTargetView);
        back_buffer->Release();
    }
}

void cleanup_render_target() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

bool create_device_d3d(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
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
    ImGui_ImplWin32_EnableDpiAwareness();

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

    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"KAARBIT Desktop",
        WS_OVERLAPPEDWINDOW,
        80,
        60,
        1360,
        840,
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

    const float dpi_scale = ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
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

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            cleanup_render_target();
            (void)g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = 0;
            g_ResizeHeight = 0;
            create_render_target();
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
