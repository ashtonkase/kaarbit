#include "desktop/desktop_controller.hpp"

#include <glaze/json.hpp>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace desktop {

namespace {

void ensure_sodium_init_once() {
    static std::once_flag once;
    std::call_once(once, []() {
        (void)sodium_init();
    });
}

bool is_wav_file(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".wav";
}

} // namespace

DesktopController::DesktopController() = default;

DesktopController::~DesktopController() {
    disconnect();
}

std::string DesktopController::generate_uuid_v4() {
    ensure_sodium_init_once();
    std::array<std::uint8_t, 16> raw{};
    randombytes_buf(raw.data(), raw.size());
    raw[6] = static_cast<std::uint8_t>((raw[6] & 0x0FU) | 0x40U);
    raw[8] = static_cast<std::uint8_t>((raw[8] & 0x3FU) | 0x80U);

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (std::size_t i = 0; i < 16U; ++i) {
        if (i == 4U || i == 6U || i == 8U || i == 10U) {
            out.push_back('-');
        }
        out.push_back(kHex[(raw[i] >> 4U) & 0x0FU]);
        out.push_back(kHex[raw[i] & 0x0FU]);
    }
    return out;
}

std::filesystem::path DesktopController::default_storage_dir() {
    char* raw = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw, &len, "LOCALAPPDATA") == 0 && raw != nullptr) {
        std::filesystem::path base(raw);
        std::free(raw);
        return base / "Kaarbit";
    }
    return std::filesystem::current_path() / "kaarbit_data";
}

bool DesktopController::connect(const DesktopConfig& config, std::string& out_error) {
    disconnect();

    DesktopConfig normalized = config;
    if (normalized.server_http_url.empty()) {
        normalized.server_http_url = "http://127.0.0.1:8080";
    }
    if (normalized.user_id.empty()) {
        normalized.user_id = generate_uuid_v4();
    }
    if (normalized.user_handle.empty()) {
        normalized.user_handle = "Creator";
    }
    if (normalized.storage_dir.empty()) {
        normalized.storage_dir = default_storage_dir();
    }

    std::error_code ec;
    std::filesystem::create_directories(normalized.storage_dir, ec);
    if (ec) {
        out_error = "Failed to create storage directory: " + ec.message();
        return false;
    }

    ControlPlaneClient client(normalized.server_http_url);
    const std::string ws_url = client.derive_ws_url();
    const std::string storage_str = normalized.storage_dir.string();

    CoreNode* node = core_create(ws_url.c_str(), normalized.user_id.c_str(), storage_str.c_str());
    if (!node) {
        out_error = "core_create failed for " + ws_url;
        return false;
    }

    {
        std::lock_guard lock(state_mu_);
        config_ = std::move(normalized);
        api_client_ = std::move(client);
        core_node_ = node;
        store_open_.store(false, std::memory_order_release);
        mounted_packs_.clear();
        online_stores_.clear();
        wallet_balance_ = WalletBalanceInfo{};
        wallet_balance_.user_id = config_.user_id;
    }

    rescan_library();
    rescan_relay_cache();

    std::string init_err;
    (void)refresh_online_stores_now(init_err);
    (void)refresh_wallet_balance_now(init_err);

    running_.store(true, std::memory_order_release);
    poller_thread_ = std::thread([this]() {
        poller_loop();
    });

    set_status_banner("Initialized node " + config_.user_id.substr(0, 8));
    return true;
}

void DesktopController::disconnect() {
    running_.store(false, std::memory_order_release);
    poller_cv_.notify_all();
    if (poller_thread_.joinable()) {
        poller_thread_.join();
    }

    if (pull_thread_.joinable()) {
        pull_thread_.join();
    }

    audio_player_.stop();

    CoreNode* node_to_destroy = nullptr;
    {
        std::lock_guard lock(state_mu_);
        node_to_destroy = core_node_;
        core_node_ = nullptr;
        store_open_.store(false, std::memory_order_release);
        server_connected_.store(false, std::memory_order_release);
    }

    if (node_to_destroy) {
        core_destroy(node_to_destroy);
    }
}

DesktopConfig DesktopController::config() const {
    std::lock_guard lock(state_mu_);
    return config_;
}

bool DesktopController::seller_mount_pack(
    const std::string& pack_id,
    const std::filesystem::path& folder_path,
    const std::string& title,
    const std::string& artist,
    std::int64_t price_cents,
    const std::string& description,
    std::string& out_error) {
    if (pack_id.empty()) {
        out_error = "Pack ID cannot be empty";
        return false;
    }
    if (folder_path.empty()) {
        out_error = "Folder path cannot be empty";
        return false;
    }
    if (price_cents <= 0) {
        out_error = "Price must be greater than $0.00";
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(folder_path, ec)) {
        out_error = "Selected path does not exist: " + folder_path.string();
        return false;
    }

    // Write pack_manifest.json into folder (or parent dir if a single .wav file was passed).
    const std::filesystem::path manifest_dir =
        std::filesystem::is_directory(folder_path, ec) ? folder_path : folder_path.parent_path();
    const PackManifest manifest{
        .pack_id = pack_id,
        .title = title.empty() ? pack_id : title,
        .artist = artist,
        .price_cents = price_cents,
        .description = description,
    };
    {
        std::string json_text;
        (void)glz::write_json(manifest, json_text);
        std::ofstream ofs(manifest_dir / "pack_manifest.json", std::ios::binary | std::ios::trunc);
        if (!ofs) {
            out_error = "Failed to write pack_manifest.json";
            return false;
        }
        ofs.write(json_text.data(), static_cast<std::streamsize>(json_text.size()));
    }

    CoreNode* node = nullptr;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }

    const int rc = core_seller_mount_folder(node, pack_id.c_str(), folder_path.string().c_str());
    if (rc != 0) {
        out_error = (rc == -2)
            ? "No .wav file found in selected folder"
            : ("core_seller_mount_folder failed (code " + std::to_string(rc) + ")");
        return false;
    }

    {
        std::lock_guard lock(state_mu_);
        bool updated = false;
        for (auto& existing : mounted_packs_) {
            if (existing.pack_id == pack_id) {
                existing.title = manifest.title;
                existing.artist = manifest.artist;
                existing.price_cents = manifest.price_cents;
                existing.folder_path = folder_path;
                updated = true;
                break;
            }
        }
        if (!updated) {
            mounted_packs_.push_back(MountedPackView{
                .pack_id = pack_id,
                .title = manifest.title,
                .artist = manifest.artist,
                .price_cents = manifest.price_cents,
                .folder_path = folder_path,
            });
        }
    }

    set_status_banner("Mounted pack: " + manifest.title);
    return true;
}

bool DesktopController::seller_set_store_open(bool is_open, std::string& out_error) {
    CoreNode* node = nullptr;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }

    const int rc = core_seller_set_store_open(node, is_open ? 1 : 0);
    if (rc != 0) {
        out_error = "core_seller_set_store_open failed (code " + std::to_string(rc) + ")";
        return false;
    }

    store_open_.store(is_open, std::memory_order_release);
    set_status_banner(is_open ? "Store is now OPEN (live presence active)" : "Store is now CLOSED");
    std::string refresh_err;
    (void)refresh_online_stores_now(refresh_err);
    return true;
}

std::vector<MountedPackView> DesktopController::mounted_packs() const {
    std::lock_guard lock(state_mu_);
    return mounted_packs_;
}

bool DesktopController::refresh_online_stores_now(std::string& out_error) {
    ControlPlaneClient client;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
    }

    std::vector<OnlineStoreEntry> stores;
    if (!client.fetch_online_stores(stores, out_error)) {
        server_connected_.store(false, std::memory_order_release);
        return false;
    }

    server_connected_.store(true, std::memory_order_release);
    {
        std::lock_guard lock(state_mu_);
        online_stores_ = std::move(stores);
    }
    return true;
}

bool DesktopController::refresh_wallet_balance_now(std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }

    WalletBalanceInfo bal{};
    if (!client.fetch_wallet_balance(user_id, bal, out_error)) {
        return false;
    }

    server_connected_.store(true, std::memory_order_release);
    {
        std::lock_guard lock(state_mu_);
        wallet_balance_ = std::move(bal);
    }
    return true;
}

bool DesktopController::simulate_topup(
    const std::string& webhook_secret,
    std::int64_t amount_cents,
    std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }

    std::int64_t new_bal = 0;
    const std::string evt_id = "evt_desktop_" + generate_uuid_v4();
    if (!client.simulate_paddle_topup(webhook_secret, evt_id, user_id, amount_cents, new_bal, out_error)) {
        return false;
    }

    std::string refresh_err;
    (void)refresh_wallet_balance_now(refresh_err);
    set_status_banner("Wallet topped up: " + format_usd_cents(new_bal));
    return true;
}

bool DesktopController::start_buy_and_pull(
    const std::string& seller_id,
    const std::string& pack_id,
    std::int64_t amount_cents,
    std::string& out_error) {
    {
        std::lock_guard lock(pull_mu_);
        if (pull_progress_.active) {
            out_error = "Another pack transfer is already in progress";
            return false;
        }
    }

    if (pull_thread_.joinable()) {
        pull_thread_.join();
    }

    CoreNode* node = nullptr;
    ControlPlaneClient client;
    std::string buyer_id;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        buyer_id = config_.user_id;
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }

    {
        std::lock_guard lock(pull_mu_);
        pull_progress_ = PullProgressState{
            .active = true,
            .pack_id = pack_id,
            .chunks_done = 0,
            .chunks_total = 0,
            .status_code = 0,
            .status_message = "Purchasing license on Control Plane...",
            .final_path = {},
            .succeeded = false,
            .failed = false,
        };
    }

    pull_thread_ = std::thread([this, node, client, buyer_id, seller_id, pack_id, amount_cents]() {
        BuyApiRequest buy_req{
            .buyer_id = buyer_id,
            .seller_id = seller_id,
            .pack_id = pack_id,
            .amount_cents = amount_cents,
            .fx_rate_ngn = "1600.0000",
        };
        BuyApiResponse buy_res{};
        std::string receipt_json;
        std::string err;

        if (!client.buy_pack(buy_req, buy_res, receipt_json, err)) {
            std::lock_guard lock(pull_mu_);
            pull_progress_.active = false;
            pull_progress_.failed = true;
            pull_progress_.status_code = -100;
            pull_progress_.status_message = err;
            pull_cv_.notify_all();
            set_status_banner("Purchase failed: " + err);
            return;
        }

        {
            std::lock_guard lock(state_mu_);
            wallet_balance_.wallet_balance_cents = buy_res.buyer_balance_cents;
        }

        {
            std::lock_guard lock(pull_mu_);
            pull_progress_.status_message = "Connecting to P2P seeder...";
        }

        const int rc = core_buyer_pull_pack(
            node,
            pack_id.c_str(),
            reinterpret_cast<const uint8_t*>(receipt_json.data()),
            receipt_json.size(),
            &DesktopController::on_core_progress,
            &DesktopController::on_core_status,
            this);

        if (rc == 0) {
            rescan_library();
            rescan_relay_cache();
            std::string bal_err;
            (void)refresh_wallet_balance_now(bal_err);
        }

        {
            std::lock_guard lock(pull_mu_);
            pull_progress_.active = false;
            if (rc == 0) {
                pull_progress_.succeeded = true;
                pull_progress_.failed = false;
                if (pull_progress_.status_message.empty()) {
                    pull_progress_.status_message = "Transfer verified (BLAKE3 + Watermark)";
                }
            } else {
                pull_progress_.succeeded = false;
                pull_progress_.failed = true;
                pull_progress_.status_code = rc;
                if (pull_progress_.status_message.empty()) {
                    pull_progress_.status_message = "P2P pull failed (code " + std::to_string(rc) + ")";
                }
            }
        }
        pull_cv_.notify_all();

        if (rc == 0) {
            set_status_banner("Pack pulled & verified: " + pack_id.substr(0, 8));
        } else {
            set_status_banner("Pack pull failed (code " + std::to_string(rc) + ")");
        }
    });

    return true;
}

bool DesktopController::wait_for_pull_completion(std::chrono::milliseconds timeout) {
    std::unique_lock lock(pull_mu_);
    return pull_cv_.wait_for(lock, timeout, [&]() {
        return !pull_progress_.active;
    });
}

void DesktopController::on_core_progress(
    const char* pack_id,
    uint32_t chunks_done,
    uint32_t chunks_total,
    void* user_data) {
    auto* self = static_cast<DesktopController*>(user_data);
    if (!self) {
        return;
    }
    std::lock_guard lock(self->pull_mu_);
    if (pack_id) {
        self->pull_progress_.pack_id = pack_id;
    }
    self->pull_progress_.chunks_done = chunks_done;
    self->pull_progress_.chunks_total = chunks_total;
    self->pull_progress_.status_message =
        "Pulling chunk " + std::to_string(chunks_done) + "/" + std::to_string(chunks_total);
}

void DesktopController::on_core_status(int status_code, const char* message, void* user_data) {
    auto* self = static_cast<DesktopController*>(user_data);
    if (!self) {
        return;
    }
    std::lock_guard lock(self->pull_mu_);
    self->pull_progress_.status_code = status_code;
    if (status_code == 0 && message) {
        self->pull_progress_.final_path = message;
        self->pull_progress_.status_message = "Completed: " + std::filesystem::path(message).filename().string();
    } else if (message) {
        self->pull_progress_.status_message = message;
    }
}

std::vector<OnlineStoreEntry> DesktopController::online_stores() const {
    std::lock_guard lock(state_mu_);
    return online_stores_;
}

WalletBalanceInfo DesktopController::wallet_balance() const {
    std::lock_guard lock(state_mu_);
    return wallet_balance_;
}

PullProgressState DesktopController::pull_progress() const {
    std::lock_guard lock(pull_mu_);
    return pull_progress_;
}

void DesktopController::rescan_library() {
    std::filesystem::path lib_dir;
    {
        std::lock_guard lock(state_mu_);
        lib_dir = config_.storage_dir / "library";
    }

    std::vector<LibraryTrack> found;
    std::error_code ec;
    if (std::filesystem::exists(lib_dir, ec)) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(lib_dir, ec)) {
            if (!entry.is_regular_file(ec) || !is_wav_file(entry.path())) {
                continue;
            }
            const auto sz = entry.file_size(ec);
            std::string pack_id = entry.path().parent_path().filename().string();
            found.push_back(LibraryTrack{
                .pack_id = std::move(pack_id),
                .file_name = entry.path().filename().string(),
                .full_path = entry.path(),
                .size_bytes = ec ? 0ULL : sz,
            });
        }
    }

    std::sort(found.begin(), found.end(), [](const LibraryTrack& a, const LibraryTrack& b) {
        return a.file_name < b.file_name;
    });

    std::lock_guard lock(state_mu_);
    library_tracks_ = std::move(found);
}

std::vector<LibraryTrack> DesktopController::library_tracks() const {
    std::lock_guard lock(state_mu_);
    return library_tracks_;
}

bool DesktopController::configure_relay(
    bool enabled,
    std::uint32_t max_upload_kbps,
    std::uint32_t max_cache_gb,
    std::string& out_error) {
    CoreNode* node = nullptr;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }

    const std::uint64_t max_cache_bytes =
        static_cast<std::uint64_t>(max_cache_gb) * 1024ULL * 1024ULL * 1024ULL;
    const int rc = core_relay_configure(node, enabled ? 1 : 0, max_upload_kbps, max_cache_bytes);
    if (rc != 0) {
        out_error = "core_relay_configure failed (code " + std::to_string(rc) + ")";
        return false;
    }

    {
        std::lock_guard lock(state_mu_);
        relay_stats_.enabled = enabled;
        relay_stats_.max_upload_kbps = max_upload_kbps;
        relay_stats_.max_cache_gb = max_cache_gb;
    }

    rescan_relay_cache();
    set_status_banner(enabled ? "Relay Mode ENABLED" : "Relay Mode DISABLED");
    return true;
}

void DesktopController::rescan_relay_cache() {
    std::filesystem::path cache_dir;
    {
        std::lock_guard lock(state_mu_);
        cache_dir = config_.storage_dir / "relay_cache";
    }

    std::size_t count = 0;
    std::uint64_t total_bytes = 0;
    std::error_code ec;
    if (std::filesystem::exists(cache_dir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(cache_dir, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const std::string fname = entry.path().filename().string();
            if (std::string_view(fname).ends_with(".canonical.enc")) {
                ++count;
                total_bytes += entry.file_size(ec);
            }
        }
    }

    std::lock_guard lock(state_mu_);
    relay_stats_.cached_blobs = count;
    relay_stats_.cached_bytes = total_bytes;
}

RelayStats DesktopController::relay_stats() const {
    std::lock_guard lock(state_mu_);
    return relay_stats_;
}

WatermarkCheckResult DesktopController::verify_watermark(const std::filesystem::path& wav_path) const {
    WatermarkCheckResult out{};
    out.checked = true;
    out.file_path = wav_path.string();

    if (wav_path.empty()) {
        out.verified = false;
        out.detail = "No WAV file selected";
        return out;
    }

    char receipt_buf[64]{};
    const int rc = core_verify_watermark(out.file_path.c_str(), receipt_buf, sizeof(receipt_buf));
    if (rc == 0) {
        out.verified = true;
        out.receipt_id = receipt_buf;
        out.detail = "Verified 128-bit ReceiptID watermark";
    } else {
        out.verified = false;
        out.detail = "Unverified / No Watermark";
    }
    return out;
}

std::string DesktopController::last_status_banner() const {
    std::lock_guard lock(state_mu_);
    return last_status_banner_;
}

void DesktopController::set_status_banner(std::string msg) {
    std::lock_guard lock(state_mu_);
    last_status_banner_ = std::move(msg);
}

void DesktopController::poller_loop() {
    std::uint32_t tick = 0;
    while (running_.load(std::memory_order_acquire)) {
        std::string err;
        (void)refresh_online_stores_now(err);
        if ((tick % 2U) == 0U) {
            (void)refresh_wallet_balance_now(err);
        }
        ++tick;

        std::unique_lock lock(poller_mu_);
        poller_cv_.wait_for(lock, std::chrono::seconds{1}, [&]() {
            return !running_.load(std::memory_order_acquire);
        });
    }
}

} // namespace desktop
