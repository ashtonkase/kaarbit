#include "desktop/desktop_controller.hpp"
#include "desktop/image_utils.hpp"
#include "desktop/media_preview.hpp"

#include <glaze/json.hpp>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <system_error>
#include <unordered_set>

namespace desktop {

namespace ws_event_detail {

struct WsPurchaseConfirmedPayload {
    std::string type;
    std::string event_kind;
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::string pack_title;
    std::int64_t amount_cents{0};
    std::int32_t download_count{1};
};

struct WsDownloadCompletedPayload {
    std::string type;
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::string pack_title;
    std::string file_name;
};

struct WsAdminMessagePayload {
    std::string type;
    std::string message_id;
    std::string target_user_id;
    bool is_broadcast{false};
    std::string title;
    std::string body;
    std::string created_at_utc;
};

struct WsWalletCreditedPayload {
    std::string type;
    std::string buyer_id;
    std::string provider;
    std::string reference;
    std::int64_t credited_cents{0};
    std::int64_t balance_cents{0};
    std::string currency;
    std::int64_t original_amount_minor{0};
};

} // namespace ws_event_detail

namespace {

std::string make_notice_content_key(std::string_view title, std::string_view body) {
    const std::string len_str = std::to_string(title.size());
    std::string key;
    key.reserve(8U + len_str.size() + 1U + title.size() + 1U + body.size());
    key.append("content:");
    key.append(len_str);
    key.push_back(':');
    key.append(title);
    key.push_back(':');
    key.append(body);
    return key;
}

bool is_notice_dismissed(
    const std::unordered_set<std::string>& dismissed_ids,
    const AdminNoticeEntry& notice) {
    if (!notice.id.empty() && dismissed_ids.contains(notice.id)) {
        return true;
    }
    return dismissed_ids.contains(make_notice_content_key(notice.title, notice.body));
}

void ensure_sodium_init_once() {
    static std::once_flag once;
    std::call_once(once, []() {
        (void)sodium_init();
    });
}

std::string lowercase_ext(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

bool is_supported_media_file(const std::filesystem::path& p) {
    static constexpr std::array<std::string_view, 15> kSupported = {
        ".wav", ".flac", ".mp3", ".ogg", ".aac", ".m4a",
        ".aiff", ".aif", ".opus", ".mp4", ".mov", ".mkv", ".webm", ".avi", ".m4v",
    };
    const std::string ext = lowercase_ext(p);
    for (const auto candidate : kSupported) {
        if (ext == candidate) {
            return true;
        }
    }
    return false;
}

std::string normalize_media_type_str(std::string_view raw) {
    if (raw.empty()) {
        return "MUSIC";
    }
    std::string out;
    out.reserve(raw.size());
    for (const char c : raw) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return (out == "MOVIE") ? "MOVIE" : "MUSIC";
}

std::string csv_escape(std::string_view field) {
    bool needs_quotes = false;
    for (const char c : field) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        return std::string(field);
    }
    std::string out;
    out.reserve(field.size() + 4U);
    out.push_back('"');
    for (const char c : field) {
        if (c == '"') {
            out.push_back('"');
        }
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string short_id(const std::string& id) {
    return id.size() <= 8U ? id : id.substr(0, 8U);
}

bool is_ascii_digit_char(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool natural_less(std::string_view a, std::string_view b) noexcept {
    std::size_t ia = 0;
    std::size_t ib = 0;
    while (ia < a.size() && ib < b.size()) {
        if (is_ascii_digit_char(a[ia]) && is_ascii_digit_char(b[ib])) {
            const std::size_t za = ia;
            const std::size_t zb = ib;
            while (ia < a.size() && a[ia] == '0') {
                ++ia;
            }
            while (ib < b.size() && b[ib] == '0') {
                ++ib;
            }
            const std::size_t da_start = ia;
            const std::size_t db_start = ib;
            while (ia < a.size() && is_ascii_digit_char(a[ia])) {
                ++ia;
            }
            while (ib < b.size() && is_ascii_digit_char(b[ib])) {
                ++ib;
            }
            const std::size_t da_len = ia - da_start;
            const std::size_t db_len = ib - db_start;
            if (da_len != db_len) {
                return da_len < db_len;
            }
            for (std::size_t k = 0; k < da_len; ++k) {
                if (a[da_start + k] != b[db_start + k]) {
                    return a[da_start + k] < b[db_start + k];
                }
            }
            const std::size_t total_a = ia - za;
            const std::size_t total_b = ib - zb;
            if (total_a != total_b) {
                return total_a < total_b;
            }
            continue;
        }
        const char ca = static_cast<char>(std::tolower(static_cast<unsigned char>(a[ia])));
        const char cb = static_cast<char>(std::tolower(static_cast<unsigned char>(b[ib])));
        if (ca != cb) {
            return ca < cb;
        }
        ++ia;
        ++ib;
    }
    return a.size() < b.size();
}

std::string to_lower_str(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool clean_and_validate_tags_client(
    const std::vector<std::string>& raw_tags,
    std::vector<std::string>& out_clean,
    std::string& out_error) {
    out_clean.clear();
    std::vector<std::string> seen_lower;
    for (const auto& raw : raw_tags) {
        std::string_view sv(raw);
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
            sv.remove_prefix(1);
        }
        while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
            sv.remove_suffix(1);
        }
        if (sv.empty()) {
            continue;
        }
        if (sv.size() > 32U) {
            out_error = "Each tag must be at most 32 characters";
            return false;
        }
        const std::string low = to_lower_str(sv);
        if (std::find(seen_lower.begin(), seen_lower.end(), low) != seen_lower.end()) {
            continue;
        }
        seen_lower.push_back(low);
        out_clean.emplace_back(sv);
        if (out_clean.size() > 5U) {
            out_error = "At most 5 tags are allowed per pack";
            return false;
        }
    }
    if (out_clean.empty()) {
        out_error = "At least 1 tag (max 5) is required to publish a pack";
        return false;
    }
    return true;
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
        return base / "KAARBIT";
    }
    return std::filesystem::current_path() / "kaarbit_data";
}

std::string DesktopController::sanitize_profile_name(std::string_view profile_name) {
    std::string out;
    out.reserve(profile_name.size());
    for (const char c : profile_name) {
        const auto uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc) || c == '-' || c == '_') {
            out.push_back(c);
        }
    }
    if (out.empty()) {
        return "default";
    }
    if (out.size() > 48U) {
        out.resize(48U);
    }
    return out;
}

std::filesystem::path DesktopController::profile_dir_for(std::string_view profile_name) {
    return default_storage_dir() / "profiles" / sanitize_profile_name(profile_name);
}

std::filesystem::path DesktopController::profile_state_path(std::string_view profile_name) {
    return profile_dir_for(profile_name) / "state.json";
}

std::filesystem::path DesktopController::default_download_dir_for(std::string_view profile_name) {
    return profile_dir_for(profile_name) / "downloads";
}

bool DesktopController::ensure_directory_writable(const std::filesystem::path& dir, std::string& out_error) {
    if (dir.empty()) {
        out_error = "Download directory path cannot be empty";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        out_error = "Cannot create download directory '" + dir.string() + "': " + ec.message();
        return false;
    }
    if (!std::filesystem::is_directory(dir, ec)) {
        out_error = "Download path is not a directory: " + dir.string();
        return false;
    }

    const auto probe = dir / (".kaarbit_write_probe_" + generate_uuid_v4() + ".tmp");
    {
        std::ofstream ofs(probe, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            out_error = "Download directory is not writable: " + dir.string();
            return false;
        }
        ofs.put('1');
        ofs.flush();
        if (!ofs) {
            std::filesystem::remove(probe, ec);
            out_error = "Failed writing to download directory: " + dir.string();
            return false;
        }
    }
    std::filesystem::remove(probe, ec);
    return true;
}

bool DesktopController::load_profile_state(
    const std::filesystem::path& state_path,
    PersistedProfileState& out_state,
    std::string& out_error) {
    std::error_code ec;
    if (state_path.empty() || !std::filesystem::exists(state_path, ec)) {
        out_error = "Profile state file does not exist";
        return false;
    }
    std::ifstream ifs(state_path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open profile state file: " + state_path.string();
        return false;
    }
    const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (raw.empty()) {
        out_error = "Profile state file is empty";
        return false;
    }

    PersistedProfileState parsed{};
    const auto err = glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, raw);
    if (err) {
        out_error = "Failed to parse profile state JSON";
        return false;
    }
    out_state = std::move(parsed);
    return true;
}

std::vector<PackMediaFile> DesktopController::scan_supported_media_files(const std::filesystem::path& folder_path) {
    std::vector<PackMediaFile> files;
    std::error_code ec;
    if (folder_path.empty() || !std::filesystem::exists(folder_path, ec)) {
        return files;
    }
    if (std::filesystem::is_regular_file(folder_path, ec)) {
        if (is_supported_media_file(folder_path)) {
            const auto sz = std::filesystem::file_size(folder_path, ec);
            files.push_back(PackMediaFile{
                .relative_path = folder_path.filename().string(),
                .size_bytes = ec ? 0ULL : sz,
            });
        }
        return files;
    }
    if (!std::filesystem::is_directory(folder_path, ec)) {
        return files;
    }

    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder_path, ec)) {
        if (ec || !entry.is_regular_file(ec)) {
            continue;
        }
        if (!is_supported_media_file(entry.path())) {
            continue;
        }
        std::error_code rel_ec;
        const auto rel = std::filesystem::relative(entry.path(), folder_path, rel_ec);
        const std::string rel_str = rel_ec ? entry.path().filename().string() : rel.generic_string();
        const auto sz = entry.file_size(rel_ec);
        files.push_back(PackMediaFile{
            .relative_path = rel_str,
            .size_bytes = rel_ec ? 0ULL : sz,
        });
    }

    std::sort(files.begin(), files.end(), [](const PackMediaFile& a, const PackMediaFile& b) {
        return natural_less(a.relative_path, b.relative_path);
    });
    return files;
}

bool DesktopController::read_pack_manifest(const std::filesystem::path& folder_path, PackManifest& out_manifest) {
    std::error_code ec;
    const auto manifest_dir = std::filesystem::is_directory(folder_path, ec)
        ? folder_path
        : folder_path.parent_path();
    const auto manifest_path = manifest_dir / "pack_manifest.json";
    if (!std::filesystem::exists(manifest_path, ec)) {
        return false;
    }
    std::ifstream ifs(manifest_path, std::ios::binary);
    if (!ifs) {
        return false;
    }
    const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    PackManifest parsed{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, raw)) {
        return false;
    }
    out_manifest = std::move(parsed);
    return true;
}

bool DesktopController::connect(const DesktopConfig& config, std::string& out_error) {
    disconnect();

    DesktopConfig normalized = config;
    normalized.profile_name = sanitize_profile_name(normalized.profile_name);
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
        normalized.storage_dir = profile_dir_for(normalized.profile_name);
    }
    if (normalized.dev_paddle_secret.empty()) {
        normalized.dev_paddle_secret = "dev_paddle_webhook_secret";
    }

    std::error_code ec;
    std::filesystem::create_directories(normalized.storage_dir, ec);
    if (ec) {
        out_error = "Failed to create storage directory: " + ec.message();
        return false;
    }

    // Load persisted profile state if state_file_path exists.
    PersistedProfileState loaded_state{};
    bool has_loaded_state = false;
    if (!normalized.state_file_path.empty()) {
        std::string load_err;
        has_loaded_state = load_profile_state(normalized.state_file_path, loaded_state, load_err);
    }

    if (normalized.download_dir.empty()) {
        if (has_loaded_state && !loaded_state.download_dir.empty()) {
            normalized.download_dir = std::filesystem::path(loaded_state.download_dir);
        } else {
            normalized.download_dir = normalized.storage_dir / "downloads";
        }
    }
    if (normalized.paystack_email.empty() && has_loaded_state && !loaded_state.paystack_email.empty()) {
        normalized.paystack_email = loaded_state.paystack_email;
    }

    std::string dl_dir_err;
    const bool dl_dir_writable = ensure_directory_writable(normalized.download_dir, dl_dir_err);

    ControlPlaneClient client(normalized.server_http_url);
    const std::string ws_url = client.derive_ws_url();
    const std::string storage_str = normalized.storage_dir.string();

    CoreNode* node = core_create(ws_url.c_str(), normalized.user_id.c_str(), storage_str.c_str());
    if (!node) {
        out_error = "core_create failed for " + ws_url;
        return false;
    }
    core_set_event_callback(node, &DesktopController::on_core_event, this);
    if (dl_dir_writable) {
        (void)core_set_download_dir(node, normalized.download_dir.string().c_str());
    }
    const std::string initial_store_name = normalized.user_handle;
    const std::string initial_store_icon = has_loaded_state ? loaded_state.store_icon_b64 : std::string{};
    (void)core_seller_set_store_meta(node, initial_store_name.c_str(), initial_store_icon.c_str());

    {
        std::lock_guard lock(state_mu_);
        config_ = std::move(normalized);
        api_client_ = std::move(client);
        core_node_ = node;
        store_open_.store(false, std::memory_order_release);
        mounted_packs_.clear();
        online_stores_.clear();
        owned_packs_ = BuyerOwnedApiResponse{};
        owned_packs_.buyer_id = config_.user_id;
        archived_library_packs_.clear();
        duplicate_warnings_.clear();
        wallet_balance_ = WalletBalanceInfo{};
        wallet_balance_.user_id = config_.user_id;
        seller_sales_ = SellerSalesApiResponse{};
        seller_sales_.seller_id = config_.user_id;
        buyer_invoices_ = BuyerInvoicesApiResponse{};
        buyer_invoices_.buyer_id = config_.user_id;
        relay_stats_ = RelayStats{};
        series_list_.clear();
        drop_notifications_ = NotificationsListApiResponse{};
        admin_notices_.clear();
        dismissed_notice_ids_.clear();
        if (has_loaded_state) {
            for (const auto& dismissed_id : loaded_state.dismissed_notice_ids) {
                if (!dismissed_id.empty()) {
                    dismissed_notice_ids_.insert(dismissed_id);
                }
            }
        }
        store_icon_path_ = has_loaded_state ? std::filesystem::path(loaded_state.store_icon_path) : std::filesystem::path{};
        store_icon_b64_ = has_loaded_state ? loaded_state.store_icon_b64 : std::string{};
        pack_meta_cache_.clear();
        store_events_.clear();
        last_store_event_json_.clear();
    }

    if (!dl_dir_writable) {
        push_toast("error", "Download Directory Not Writable", dl_dir_err, 8.0F);
    }

    // Establish persistent WS connection best-effort so live purchase/download toasts arrive immediately.
    (void)core_connect_presence(node);

    // Restore persisted mounted packs with duplicate pack UID detection.
    if (has_loaded_state) {
        std::unordered_map<std::string, std::string> seen_pack_folders;
        for (const auto& saved_pack : loaded_state.mounted_packs) {
            if (saved_pack.pack_id.empty() || saved_pack.folder_path.empty()) {
                continue;
            }
            const std::filesystem::path folder(saved_pack.folder_path);

            // Check pack_manifest.json inside folder in case the folder's manifest UID collides.
            std::string effective_pack_id = saved_pack.pack_id;
            PackManifest disk_manifest{};
            if (read_pack_manifest(folder, disk_manifest) && !disk_manifest.pack_id.empty()) {
                effective_pack_id = disk_manifest.pack_id;
            }

            if (const auto dup_it = seen_pack_folders.find(effective_pack_id); dup_it != seen_pack_folders.end()) {
                record_duplicate_warning(DuplicatePackWarning{
                    .pack_id = effective_pack_id,
                    .existing_folder = dup_it->second,
                    .duplicate_folder = folder.string(),
                    .detail = "Duplicate Pack UID detected on profile load; skipped duplicate registration.",
                });
                continue;
            }

            std::string mount_err;
            SellerMountPackRequest restore_req{
                .pack_id = effective_pack_id,
                .folder_path = folder,
                .title = saved_pack.title,
                .artist = saved_pack.artist,
                .price_cents = saved_pack.price_cents > 0 ? saved_pack.price_cents : 1000,
                .description = saved_pack.description,
                .media_type = saved_pack.media_type.empty() ? std::string("MUSIC") : saved_pack.media_type,
                .trailer_pack_id = saved_pack.trailer_pack_id,
                .trailer_file_path = saved_pack.trailer_file_path,
                .cover_art_path = saved_pack.cover_art_path,
                .cover_art_b64 = saved_pack.cover_art_b64,
                .tags = saved_pack.tags,
                .preview_track_rel_path = !saved_pack.preview_track_rel_path.empty()
                    ? saved_pack.preview_track_rel_path
                    : disk_manifest.preview_track_rel_path,
                .series_id = saved_pack.series_id,
                .episode_number = saved_pack.episode_number,
            };
            if (seller_mount_pack_internal(
                    restore_req,
                    false,
                    false,
                    false,
                    mount_err)) {
                seen_pack_folders[effective_pack_id] = folder.string();
            }
        }

        // Restore relay settings from profile state.
        if (loaded_state.relay.max_upload_kbps > 0U || loaded_state.relay.max_cache_gb > 0U || loaded_state.relay.enabled) {
            const std::uint32_t kbps = loaded_state.relay.max_upload_kbps > 0U ? loaded_state.relay.max_upload_kbps : 2000U;
            const std::uint32_t cache_gb = loaded_state.relay.max_cache_gb > 0U ? loaded_state.relay.max_cache_gb : 5U;
            if (loaded_state.relay.enabled) {
                std::string relay_err;
                (void)configure_relay(true, kbps, cache_gb, relay_err);
            } else {
                std::lock_guard lock(state_mu_);
                relay_stats_.enabled = false;
                relay_stats_.max_upload_kbps = kbps;
                relay_stats_.max_cache_gb = cache_gb;
            }
        }

        // Restore 5-band Equalizer settings from profile state.
        const EqualizerSettings restored_eq = clamp_eq_settings(EqualizerSettings{
            .enabled = loaded_state.equalizer.enabled,
            .preset_name = loaded_state.equalizer.preset_name.empty()
                ? std::string("Flat")
                : loaded_state.equalizer.preset_name,
            .band_gains_db = loaded_state.equalizer.band_gains_db,
        });
        {
            std::lock_guard lock(state_mu_);
            eq_settings_ = restored_eq;
        }
        audio_player_.set_equalizer_settings(restored_eq);
    } else {
        const EqualizerSettings def_eq{};
        {
            std::lock_guard lock(state_mu_);
            eq_settings_ = def_eq;
        }
        audio_player_.set_equalizer_settings(def_eq);
    }

    rescan_library();
    if (has_loaded_state && !loaded_state.local_library.empty()) {
        // Preserve any extra persisted local library paths outside default library/ if they still exist on disk.
        std::lock_guard lock(state_mu_);
        std::unordered_set<std::string> existing_paths;
        for (const auto& tr : library_tracks_) {
            existing_paths.insert(tr.full_path.string());
        }
        for (const auto& saved_tr : loaded_state.local_library) {
            if (saved_tr.full_path.empty() || existing_paths.contains(saved_tr.full_path)) {
                continue;
            }
            std::filesystem::path p(saved_tr.full_path);
            std::error_code stat_ec;
            if (std::filesystem::exists(p, stat_ec) && std::filesystem::is_regular_file(p, stat_ec)) {
                library_tracks_.push_back(LibraryTrack{
                    .pack_id = saved_tr.pack_id,
                    .file_name = saved_tr.file_name.empty() ? p.filename().string() : saved_tr.file_name,
                    .relative_path = saved_tr.relative_path.empty()
                        ? (saved_tr.file_name.empty() ? p.filename().generic_string() : saved_tr.file_name)
                        : saved_tr.relative_path,
                    .pack_title = saved_tr.pack_title,
                    .artist = saved_tr.artist,
                    .full_path = p,
                    .size_bytes = saved_tr.size_bytes > 0ULL ? saved_tr.size_bytes : std::filesystem::file_size(p, stat_ec),
                    .is_video = is_video_extension(p),
                });
                if (!saved_tr.pack_id.empty() && (!saved_tr.pack_title.empty() || !saved_tr.artist.empty())) {
                    auto& meta = pack_meta_cache_[saved_tr.pack_id];
                    if (meta.title.empty()) {
                        meta.title = saved_tr.pack_title;
                    }
                    if (meta.artist.empty()) {
                        meta.artist = saved_tr.artist;
                    }
                }
                existing_paths.insert(saved_tr.full_path);
            }
        }
        std::sort(library_tracks_.begin(), library_tracks_.end(), [](const LibraryTrack& a, const LibraryTrack& b) {
            if (a.pack_id != b.pack_id) {
                return a.pack_id < b.pack_id;
            }
            return natural_less(
                a.relative_path.empty() ? a.file_name : a.relative_path,
                b.relative_path.empty() ? b.file_name : b.relative_path);
        });
    }

    rescan_relay_cache();
    save_profile_state_best_effort();

    std::string init_err;
    (void)refresh_online_stores_now(init_err);
    (void)refresh_owned_packs_now(init_err);
    (void)refresh_wallet_balance_now(init_err);
    (void)refresh_sales_and_invoices_now(init_err);

    running_.store(true, std::memory_order_release);
    poller_thread_ = std::thread([this]() {
        poller_loop();
    });

    set_status_banner("Initialized node " + short_id(config_.user_id));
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

    mount_cancel_.store(true, std::memory_order_release);
    if (mount_thread_.joinable()) {
        mount_thread_.join();
    }

    audio_player_.stop();
    video_player_.unload();

    CoreNode* node_to_destroy = nullptr;
    {
        std::lock_guard lock(state_mu_);
        node_to_destroy = core_node_;
        core_node_ = nullptr;
        store_open_.store(false, std::memory_order_release);
        server_connected_.store(false, std::memory_order_release);
    }

    if (node_to_destroy) {
        core_set_event_callback(node_to_destroy, nullptr, nullptr);
        core_destroy(node_to_destroy);
    }
}

bool DesktopController::save_profile_state(std::string& out_error) const {
    std::filesystem::path state_path;
    PersistedProfileState snapshot{};
    {
        std::lock_guard lock(state_mu_);
        state_path = config_.state_file_path;
        if (state_path.empty()) {
            return true;
        }
        snapshot.profile_name = config_.profile_name;
        snapshot.server_http_url = config_.server_http_url;
        snapshot.user_id = config_.user_id;
        snapshot.user_handle = config_.user_handle;
        snapshot.dev_paddle_secret = config_.dev_paddle_secret;
        snapshot.paystack_email = config_.paystack_email;
        snapshot.download_dir = config_.download_dir.string();
        snapshot.store_icon_path = store_icon_path_.string();
        snapshot.store_icon_b64 = store_icon_b64_;
        snapshot.relay = PersistedRelayConfig{
            .enabled = relay_stats_.enabled,
            .max_upload_kbps = relay_stats_.max_upload_kbps,
            .max_cache_gb = relay_stats_.max_cache_gb,
        };
        snapshot.equalizer = PersistedEqualizerConfig{
            .enabled = eq_settings_.enabled,
            .preset_name = eq_settings_.preset_name,
            .band_gains_db = eq_settings_.band_gains_db,
        };
        snapshot.mounted_packs.reserve(mounted_packs_.size());
        for (const auto& mp : mounted_packs_) {
            snapshot.mounted_packs.push_back(PersistedMountedPack{
                .pack_id = mp.pack_id,
                .title = mp.title,
                .artist = mp.artist,
                .media_type = mp.media_type,
                .trailer_pack_id = mp.trailer_pack_id,
                .trailer_file_path = mp.trailer_file_path.string(),
                .preview_file_path = mp.preview_file_path.string(),
                .cover_art_path = mp.cover_art_path.string(),
                .cover_art_b64 = mp.cover_art_b64,
                .price_cents = mp.price_cents,
                .description = mp.description,
                .tags = mp.tags,
                .folder_path = mp.folder_path.string(),
                .media_files = mp.media_files,
                .preview_track_rel_path = mp.preview_track_rel_path,
                .series_id = mp.series_id,
                .episode_number = mp.episode_number,
            });
        }
        snapshot.local_library.reserve(library_tracks_.size());
        for (const auto& tr : library_tracks_) {
            snapshot.local_library.push_back(PersistedLibraryEntry{
                .pack_id = tr.pack_id,
                .file_name = tr.file_name,
                .relative_path = tr.relative_path,
                .pack_title = tr.pack_title,
                .artist = tr.artist,
                .full_path = tr.full_path.string(),
                .size_bytes = tr.size_bytes,
            });
        }
        snapshot.dismissed_notice_ids.reserve(dismissed_notice_ids_.size());
        for (const auto& dismissed_id : dismissed_notice_ids_) {
            if (!dismissed_id.empty()) {
                snapshot.dismissed_notice_ids.push_back(dismissed_id);
            }
        }
        std::sort(snapshot.dismissed_notice_ids.begin(), snapshot.dismissed_notice_ids.end());
    }

    std::error_code ec;
    if (state_path.has_parent_path()) {
        std::filesystem::create_directories(state_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create profile directory: " + ec.message();
            return false;
        }
    }

    std::string json_text;
    const auto write_err = glz::write<glz::opts{.prettify = true}>(snapshot, json_text);
    if (write_err) {
        out_error = "Failed to serialize profile state JSON";
        return false;
    }

    const auto tmp_path = state_path.string() + ".tmp";
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            out_error = "Failed to open profile state temp file for write";
            return false;
        }
        ofs.write(json_text.data(), static_cast<std::streamsize>(json_text.size()));
        ofs.put('\n');
        ofs.flush();
        if (!ofs) {
            out_error = "Failed to flush profile state temp file";
            return false;
        }
    }

    std::filesystem::rename(tmp_path, state_path, ec);
    if (ec) {
        std::error_code cp_ec;
        std::filesystem::copy_file(tmp_path, state_path, std::filesystem::copy_options::overwrite_existing, cp_ec);
        std::filesystem::remove(tmp_path, ec);
        if (cp_ec) {
            out_error = "Failed to finalize profile state file: " + cp_ec.message();
            return false;
        }
    }
    return true;
}

void DesktopController::save_profile_state_best_effort() const {
    std::string ignored_err;
    (void)save_profile_state(ignored_err);
}

bool DesktopController::reset_profile(std::string& out_error) {
    DesktopConfig next_cfg = config();
    disconnect();

    std::error_code ec;
    if (!next_cfg.state_file_path.empty()) {
        std::filesystem::remove(next_cfg.state_file_path, ec);
    }
    if (!next_cfg.storage_dir.empty()) {
        for (const char* sub : {"library", "downloads", "relay_cache", "seller_canonical", "seller_watermarked", "seller_previews"}) {
            std::filesystem::remove_all(next_cfg.storage_dir / sub, ec);
        }
    }

    {
        std::lock_guard lock(state_mu_);
        mounted_packs_.clear();
        owned_packs_ = BuyerOwnedApiResponse{};
        archived_library_packs_.clear();
        library_tracks_.clear();
        duplicate_warnings_.clear();
        toasts_.clear();
        series_list_.clear();
        drop_notifications_ = NotificationsListApiResponse{};
        seller_sales_ = SellerSalesApiResponse{};
        buyer_invoices_ = BuyerInvoicesApiResponse{};
        relay_stats_ = RelayStats{};
        eq_settings_ = EqualizerSettings{};
        store_icon_path_.clear();
        store_icon_b64_.clear();
    }
    {
        std::lock_guard lock(pull_mu_);
        pull_progress_ = PullProgressState{};
    }

    next_cfg.user_id = generate_uuid_v4();
    next_cfg.download_dir = next_cfg.storage_dir / "downloads";
    if (!connect(next_cfg, out_error)) {
        return false;
    }

    set_status_banner("Profile '" + next_cfg.profile_name + "' wiped. Fresh User ID: " + short_id(next_cfg.user_id));
    return true;
}

bool DesktopController::set_download_dir(const std::filesystem::path& dir, std::string& out_error) {
    std::filesystem::path target = dir;
    CoreNode* node = nullptr;
    {
        std::lock_guard lock(state_mu_);
        if (target.empty()) {
            target = config_.storage_dir / "downloads";
        }
        node = core_node_;
    }

    if (!ensure_directory_writable(target, out_error)) {
        push_toast("error", "Download Directory Error", out_error, 8.0F);
        return false;
    }

    if (node) {
        const int rc = core_set_download_dir(node, target.string().c_str());
        if (rc != 0) {
            out_error = "Download directory is not writable (code " + std::to_string(rc) + ")";
            push_toast("error", "Download Directory Error", out_error, 8.0F);
            return false;
        }
    }

    {
        std::lock_guard lock(state_mu_);
        config_.download_dir = target;
    }
    rescan_library();
    save_profile_state_best_effort();
    set_status_banner("Download directory set to " + target.string());
    return true;
}

DesktopConfig DesktopController::config() const {
    std::lock_guard lock(state_mu_);
    return config_;
}

std::uint32_t DesktopController::active_p2p_connections() const {
    CoreNode* node = nullptr;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
    }
    return node ? core_get_active_connections(node) : 0U;
}

std::string DesktopController::peer_id() const {
    CoreNode* node = nullptr;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
    }
    if (!node) {
        return {};
    }
    const char* pid = core_get_peer_id(node);
    return pid ? std::string(pid) : std::string{};
}

bool DesktopController::seller_mount_pack(
    const std::string& pack_id,
    const std::filesystem::path& folder_path,
    const std::string& title,
    const std::string& artist,
    std::int64_t price_cents,
    const std::string& description,
    std::string& out_error) {
    return seller_mount_pack(
        SellerMountPackRequest{
            .pack_id = pack_id,
            .folder_path = folder_path,
            .title = title,
            .artist = artist,
            .price_cents = price_cents,
            .description = description,
            .media_type = "MUSIC",
            .tags = {"Electronic"},
        },
        out_error);
}

bool DesktopController::seller_mount_pack(
    const SellerMountPackRequest& req,
    std::string& out_error) {
    return seller_mount_pack_internal(req, true, true, true, out_error);
}

bool DesktopController::start_seller_mount_pack_async(
    const SellerMountPackRequest& req,
    std::string& out_error) {
    {
        std::lock_guard lock(mount_mu_);
        if (mount_progress_.active) {
            out_error = "Another pack upload / preview job is already in progress";
            return false;
        }
    }

    if (mount_thread_.joinable()) {
        mount_thread_.join();
    }

    mount_cancel_.store(false, std::memory_order_release);
    {
        std::lock_guard lock(mount_mu_);
        mount_progress_ = MountProgressState{
            .active = true,
            .cancelling = false,
            .succeeded = false,
            .failed = false,
            .cancelled = false,
            .pack_id = req.pack_id,
            .media_type = normalize_media_type_str(req.media_type),
            .stage_message = "Preparing media pack...",
            .error_message = {},
        };
    }

    mount_thread_ = std::thread([this, req]() {
        auto on_stage = [this](std::string_view stage) {
            std::lock_guard lock(mount_mu_);
            mount_progress_.stage_message = std::string(stage);
        };

        std::string err;
        const bool ok = seller_mount_pack_internal(
            req,
            true,
            true,
            true,
            err,
            &mount_cancel_,
            on_stage);
        const bool was_cancelled = mount_cancel_.load(std::memory_order_acquire);

        const std::string label = req.title.empty() ? req.pack_id : req.title;
        if (ok) {
            push_toast(
                "pack_mounted",
                "Pack Mounted",
                label + " (" + normalize_media_type_str(req.media_type) + ") is ready.",
                5.0F);
        } else if (was_cancelled) {
            push_toast("info", "Pack Mount Cancelled", "Cancelled mounting " + label + ".", 5.0F);
        } else {
            push_toast(
                "error",
                "Pack Upload / Preview Failed",
                err.empty() ? ("Failed to mount " + label) : err,
                8.0F);
        }

        {
            std::lock_guard lock(mount_mu_);
            mount_progress_.active = false;
            mount_progress_.cancelling = false;
            if (ok) {
                mount_progress_.succeeded = true;
                mount_progress_.failed = false;
                mount_progress_.cancelled = false;
                mount_progress_.stage_message = "Pack mounted & published";
                mount_progress_.error_message.clear();
            } else if (was_cancelled) {
                mount_progress_.succeeded = false;
                mount_progress_.failed = false;
                mount_progress_.cancelled = true;
                mount_progress_.stage_message = "Pack mount cancelled";
                mount_progress_.error_message = err;
            } else {
                mount_progress_.succeeded = false;
                mount_progress_.failed = true;
                mount_progress_.cancelled = false;
                mount_progress_.stage_message = "Pack mount failed";
                mount_progress_.error_message = err;
            }
        }
        mount_cv_.notify_all();
    });

    return true;
}

void DesktopController::cancel_seller_mount() {
    mount_cancel_.store(true, std::memory_order_release);
    std::lock_guard lock(mount_mu_);
    if (mount_progress_.active) {
        mount_progress_.cancelling = true;
        mount_progress_.stage_message = "Cancelling...";
    }
}

MountProgressState DesktopController::mount_progress() const {
    std::lock_guard lock(mount_mu_);
    return mount_progress_;
}

bool DesktopController::wait_for_mount_completion(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mount_mu_);
    return mount_cv_.wait_for(lock, timeout, [&]() {
        return !mount_progress_.active;
    });
}

std::filesystem::path DesktopController::find_local_preview_file(
    const std::string& pack_id,
    const std::string& trailer_pack_id,
    bool want_video) const {
    std::error_code ec;
    std::vector<LibraryTrack> tracks_copy;
    std::vector<MountedPackView> mounted_copy;
    std::filesystem::path dl_dir;
    {
        std::lock_guard lock(state_mu_);
        tracks_copy = library_tracks_;
        mounted_copy = mounted_packs_;
        dl_dir = config_.download_dir;
    }

    if (!trailer_pack_id.empty()) {
        for (const auto& tr : tracks_copy) {
            if (tr.pack_id == trailer_pack_id && tr.is_video == want_video &&
                !tr.full_path.empty() &&
                std::filesystem::exists(tr.full_path, ec) &&
                std::filesystem::is_regular_file(tr.full_path, ec)) {
                return tr.full_path;
            }
        }
    }

    for (const auto& mp : mounted_copy) {
        const bool match = (!pack_id.empty() && mp.pack_id == pack_id) ||
                           (!trailer_pack_id.empty() && mp.trailer_pack_id == trailer_pack_id);
        if (match && !mp.preview_file_path.empty() &&
            std::filesystem::exists(mp.preview_file_path, ec) &&
            std::filesystem::is_regular_file(mp.preview_file_path, ec)) {
            if (is_video_extension(mp.preview_file_path) == want_video) {
                return mp.preview_file_path;
            }
        }
    }

    if (!trailer_pack_id.empty() && !dl_dir.empty()) {
        const auto tr_dir = dl_dir / trailer_pack_id;
        if (std::filesystem::exists(tr_dir, ec) && std::filesystem::is_directory(tr_dir, ec)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(tr_dir, ec)) {
                if (ec || !entry.is_regular_file(ec)) {
                    continue;
                }
                if (is_supported_media_file(entry.path()) &&
                    is_video_extension(entry.path()) == want_video) {
                    return entry.path();
                }
            }
        }
    }

    return {};
}

bool DesktopController::set_store_icon(const std::filesystem::path& image_path, std::string& out_error) {
    std::string b64;
    if (!encode_image_file_to_thumbnail_b64(image_path, b64, out_error)) {
        return false;
    }
    {
        std::lock_guard lock(state_mu_);
        store_icon_path_ = image_path;
        store_icon_b64_ = std::move(b64);
    }
    save_profile_state_best_effort();
    set_status_banner("Store icon updated.");
    return true;
}

void DesktopController::set_store_icon_b64(std::string b64) {
    CoreNode* node = nullptr;
    std::string handle;
    {
        std::lock_guard lock(state_mu_);
        store_icon_b64_ = std::move(b64);
        node = core_node_;
        handle = config_.user_handle;
    }
    if (node) {
        (void)core_seller_set_store_meta(node, handle.c_str(), store_icon_b64().c_str());
    }
    save_profile_state_best_effort();
}

std::string DesktopController::store_icon_b64() const {
    std::lock_guard lock(state_mu_);
    return store_icon_b64_;
}

bool DesktopController::seller_mount_pack_internal(
    const SellerMountPackRequest& req,
    bool write_manifest,
    bool publish_to_server,
    bool persist_after,
    std::string& out_error,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::string_view)>& on_stage) {
    auto report_stage = [&](std::string_view stage) {
        if (on_stage) {
            on_stage(stage);
        }
    };
    auto check_cancelled = [&]() -> bool {
        if (cancel_flag != nullptr && cancel_flag->load(std::memory_order_acquire)) {
            out_error = "Pack mount cancelled";
            return true;
        }
        return false;
    };

    if (check_cancelled()) {
        return false;
    }

    const std::string& pack_id = req.pack_id;
    const std::filesystem::path& folder_path = req.folder_path;
    const std::string media_type = normalize_media_type_str(req.media_type);

    if (pack_id.empty()) {
        out_error = "Pack ID cannot be empty";
        return false;
    }
    if (folder_path.empty()) {
        out_error = "Folder path cannot be empty";
        return false;
    }
    if (req.price_cents <= 0) {
        out_error = "Price must be greater than $0.00";
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(folder_path, ec)) {
        out_error = "Selected path does not exist: " + folder_path.string();
        return false;
    }

    // Duplicate Pack UID Guard: prevent registering a pack_id that is already mounted.
    {
        std::lock_guard lock(state_mu_);
        for (const auto& existing : mounted_packs_) {
            if (existing.pack_id == pack_id) {
                duplicate_warnings_.push_back(DuplicatePackWarning{
                    .pack_id = pack_id,
                    .existing_folder = existing.folder_path.string(),
                    .duplicate_folder = folder_path.string(),
                    .detail = "Pack UID is already registered. Generate a new Pack UUID or remove the existing pack.",
                });
                out_error = "Duplicate Pack UID detected: " + pack_id + " is already mounted from " +
                            existing.folder_path.string();
                return false;
            }
        }
    }

    // Scan ALL supported media files inside folder (not just the first .wav).
    report_stage("Scanning media files...");
    std::vector<PackMediaFile> media_files = scan_supported_media_files(folder_path);
    if (media_files.empty()) {
        out_error = "No supported media files (.wav, .flac, .mp3, .ogg, .aac, .m4a, .aiff, .opus, .mp4, .mov, .mkv, .webm) found in selected folder";
        return false;
    }
    if (check_cancelled()) {
        return false;
    }

    std::vector<std::string> clean_tags;
    if (publish_to_server) {
        if (!clean_and_validate_tags_client(req.tags, clean_tags, out_error)) {
            return false;
        }
    } else {
        std::string ignored_tag_err;
        (void)clean_and_validate_tags_client(req.tags, clean_tags, ignored_tag_err);
    }

    std::string trailer_pack_id = req.trailer_pack_id;
    std::filesystem::path preview_file_path;
    if (media_type == "MOVIE") {
        bool has_video = false;
        for (const auto& mf : media_files) {
            if (is_video_extension(std::filesystem::path(mf.relative_path))) {
                has_video = true;
                break;
            }
        }
        if (!has_video) {
            out_error = "MOVIE pack folder must contain at least one video file (.mp4, .mov, .mkv, .webm)";
            return false;
        }
        if (req.trailer_file_path.empty() ||
            !std::filesystem::exists(req.trailer_file_path, ec) ||
            !std::filesystem::is_regular_file(req.trailer_file_path, ec) ||
            !is_video_extension(req.trailer_file_path)) {
            out_error = "MOVIE listings require both a Main Movie and a valid Trailer video file (.mp4, .mov, .mkv, .webm)";
            return false;
        }
        if (trailer_pack_id.empty()) {
            trailer_pack_id = generate_uuid_v4();
        }
    } else {
        if (trailer_pack_id.empty()) {
            trailer_pack_id = generate_uuid_v4();
        }
    }

    std::string cover_art_b64 = req.cover_art_b64;
    if (cover_art_b64.empty() && !req.cover_art_path.empty()) {
        report_stage("Encoding cover art...");
        std::string img_err;
        if (!encode_image_file_to_thumbnail_b64(req.cover_art_path, cover_art_b64, img_err)) {
            out_error = "Cover art error: " + img_err;
            return false;
        }
    }
    if (check_cancelled()) {
        return false;
    }

    CoreNode* node = nullptr;
    ControlPlaneClient client;
    std::string seller_id;
    std::string store_name;
    std::string store_icon;
    std::filesystem::path storage_dir;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        seller_id = config_.user_id;
        store_name = config_.user_handle;
        store_icon = store_icon_b64_;
        storage_dir = config_.storage_dir;
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }

    const std::string effective_title = req.title.empty() ? pack_id : req.title;
    const auto seller_previews_dir = storage_dir / "seller_previews";
    std::filesystem::create_directories(seller_previews_dir, ec);

    std::string effective_preview_track_rel_path;
    // Generate / cap preview asset BEFORE publishing & mounting:
    // - MOVIE: hard-cap video preview to <= 120s via libavformat stream-copy (+faststart)
    // - MUSIC: generate <= 30s audio preview (or <= 120s if a video file is chosen)
    if (media_type == "MOVIE") {
        report_stage("Validating & clipping 120s max video preview...");
        std::string tr_ext = lowercase_ext(req.trailer_file_path);
        if (tr_ext.empty()) {
            tr_ext = ".mp4";
        }
        preview_file_path = seller_previews_dir / (trailer_pack_id + tr_ext);
        bool needs_clip = publish_to_server || !std::filesystem::exists(preview_file_path, ec);
        if (!needs_clip) {
            double existing_dur = 0.0;
            std::string dur_err;
            if (!probe_media_duration_seconds(preview_file_path, existing_dur, dur_err) ||
                existing_dur <= 0.0 ||
                existing_dur > kMaxVideoPreviewSeconds + 1.0) {
                needs_clip = true;
            }
        }
        if (needs_clip) {
            bool was_trimmed = false;
            std::string trim_err;
            if (!clip_video_preview_120s(
                    req.trailer_file_path,
                    preview_file_path,
                    was_trimmed,
                    trim_err,
                    kMaxVideoPreviewSeconds,
                    cancel_flag)) {
                out_error = "Failed to cap video preview to 120s: " + trim_err;
                return false;
            }
        }
    } else {
        report_stage("Generating 30s audio preview...");
        std::filesystem::path src_audio;
        if (!req.preview_track_rel_path.empty()) {
            const std::filesystem::path candidate = std::filesystem::is_directory(folder_path, ec)
                ? (folder_path / req.preview_track_rel_path)
                : folder_path;
            if (std::filesystem::exists(candidate, ec) && std::filesystem::is_regular_file(candidate, ec)) {
                src_audio = candidate;
                effective_preview_track_rel_path = req.preview_track_rel_path;
            }
        }
        if (src_audio.empty() && !media_files.empty()) {
            src_audio = std::filesystem::is_directory(folder_path, ec)
                ? (folder_path / media_files[0].relative_path)
                : folder_path;
            effective_preview_track_rel_path = media_files[0].relative_path;
        }
        if (!src_audio.empty() && std::filesystem::exists(src_audio, ec)) {
            const std::string src_ext = lowercase_ext(src_audio);
            if (is_video_extension(src_audio)) {
                preview_file_path = seller_previews_dir / (trailer_pack_id + src_ext);
                bool needs_clip = publish_to_server || !std::filesystem::exists(preview_file_path, ec);
                if (!needs_clip) {
                    double existing_dur = 0.0;
                    std::string dur_err;
                    if (!probe_media_duration_seconds(preview_file_path, existing_dur, dur_err) ||
                        existing_dur <= 0.0 ||
                        existing_dur > kMaxVideoPreviewSeconds + 1.0) {
                        needs_clip = true;
                    }
                }
                if (needs_clip) {
                    bool was_trimmed = false;
                    std::string trim_err;
                    if (!clip_video_preview_120s(
                            src_audio,
                            preview_file_path,
                            was_trimmed,
                            trim_err,
                            kMaxVideoPreviewSeconds,
                            cancel_flag)) {
                        if (check_cancelled()) {
                            return false;
                        }
                        preview_file_path.clear();
                    }
                }
            } else {
                const std::string prev_ext = (src_ext == ".wav" || src_ext == ".mp3" || src_ext == ".flac" ||
                                              src_ext == ".ogg" || src_ext == ".aac" || src_ext == ".m4a")
                    ? src_ext
                    : std::string(".wav");
                preview_file_path = seller_previews_dir / (trailer_pack_id + prev_ext);
                if (publish_to_server || !std::filesystem::exists(preview_file_path, ec)) {
                    std::string prev_err;
                    if (!generate_music_preview_30s(
                            src_audio,
                            preview_file_path,
                            prev_err,
                            kMaxMusicPreviewSeconds,
                            cancel_flag)) {
                        if (check_cancelled()) {
                            return false;
                        }
                        // Fallback to .wav slice if stream-copy failed on non-wav container
                        preview_file_path = seller_previews_dir / (trailer_pack_id + ".wav");
                        if (!generate_music_preview_30s(
                                src_audio,
                                preview_file_path,
                                prev_err,
                                kMaxMusicPreviewSeconds,
                                cancel_flag)) {
                            if (check_cancelled()) {
                                return false;
                            }
                            preview_file_path.clear();
                        }
                    }
                }
            }
        }
    }
    if (check_cancelled()) {
        if (!preview_file_path.empty()) {
            std::filesystem::remove(preview_file_path, ec);
        }
        return false;
    }

    const bool has_preview_asset = !preview_file_path.empty() && std::filesystem::exists(preview_file_path, ec);

    if (publish_to_server) {
        report_stage("Publishing pack metadata...");
        std::vector<std::string> track_names;
        track_names.reserve(std::min<std::size_t>(media_files.size(), 200U));
        for (std::size_t idx = 0; idx < media_files.size() && idx < 200U; ++idx) {
            track_names.push_back(media_files[idx].relative_path);
        }
        const std::string primary_file_name = !media_files.empty()
            ? media_files.front().relative_path
            : std::string{};
        PublishPackApiResponse pub_res{};
        std::string pub_err;
        const bool pub_ok = client.publish_pack(
            PublishPackApiRequest{
                .pack_id = pack_id,
                .seller_id = seller_id,
                .title = effective_title,
                .artist = req.artist,
                .media_type = media_type,
                .is_trailer = false,
                .trailer_pack_id = (media_type == "MOVIE" || has_preview_asset) ? trailer_pack_id : std::string{},
                .price_cents = req.price_cents,
                .description = req.description,
                .cover_art_b64 = cover_art_b64,
                .has_inline_trailer = (media_type == "MOVIE" || has_preview_asset),
                .trailer_title = (media_type == "MOVIE")
                    ? (effective_title + " (Trailer)")
                    : (has_preview_asset ? (effective_title + " (30s Preview)") : std::string{}),
                .tags = clean_tags,
                .series_id = req.series_id,
                .episode_number = req.episode_number,
                .preview_track_rel_path = effective_preview_track_rel_path,
                .file_name = primary_file_name,
                .file_count = static_cast<std::uint32_t>(std::max<std::size_t>(media_files.size(), 1U)),
                .track_names = std::move(track_names),
            },
            pub_res,
            pub_err);
        if (!pub_ok) {
            if (!preview_file_path.empty()) {
                std::filesystem::remove(preview_file_path, ec);
            }
            out_error = pub_err.empty()
                ? "Failed to publish pack to Control Plane"
                : pub_err;
            return false;
        }
    }

    if (check_cancelled()) {
        if (!preview_file_path.empty()) {
            std::filesystem::remove(preview_file_path, ec);
        }
        return false;
    }

    report_stage("Mounting & hashing pack files...");
    const auto seller_manifests_dir = storage_dir / "seller_manifests";
    std::filesystem::create_directories(seller_manifests_dir, ec);

    // Mount preview/trailer pack FIRST so libcore announces it before the main pack.
    if (has_preview_asset) {
        const PackManifest trailer_manifest{
            .pack_id = trailer_pack_id,
            .title = effective_title + (media_type == "MOVIE" ? " (Trailer)" : " (30s Preview)"),
            .artist = req.artist,
            .media_type = media_type,
            .is_trailer = true,
            .trailer_pack_id = {},
            .cover_art_b64 = cover_art_b64,
            .store_name = store_name,
            .store_icon_b64 = store_icon,
            .price_cents = 0,
            .description = (media_type == "MOVIE" ? "Trailer for " : "30s Preview for ") + effective_title,
            .tags = clean_tags,
            .files = {PackMediaFile{
                .relative_path = preview_file_path.filename().string(),
                .size_bytes = std::filesystem::file_size(preview_file_path, ec),
            }},
        };
        std::string tr_json;
        (void)glz::write<glz::opts{.prettify = true}>(trailer_manifest, tr_json);
        std::ofstream tfs(seller_manifests_dir / (trailer_pack_id + ".json"), std::ios::binary | std::ios::trunc);
        if (!tfs) {
            out_error = "Failed to write preview/trailer manifest";
            return false;
        }
        tfs.write(tr_json.data(), static_cast<std::streamsize>(tr_json.size()));
        tfs.close();

        const int tr_rc = core_seller_mount_folder(
            node, trailer_pack_id.c_str(), preview_file_path.string().c_str());
        if (tr_rc != 0) {
            out_error = "core_seller_mount_folder(preview/trailer) failed (code " + std::to_string(tr_rc) + ")";
            return false;
        }
    }

    const std::filesystem::path manifest_dir =
        std::filesystem::is_directory(folder_path, ec) ? folder_path : folder_path.parent_path();
    const PackManifest manifest{
        .pack_id = pack_id,
        .title = effective_title,
        .artist = req.artist,
        .media_type = media_type,
        .is_trailer = false,
        .trailer_pack_id = (media_type == "MOVIE" || has_preview_asset) ? trailer_pack_id : std::string{},
        .cover_art_b64 = cover_art_b64,
        .store_name = store_name,
        .store_icon_b64 = store_icon,
        .price_cents = req.price_cents,
        .description = req.description,
        .tags = clean_tags,
        .files = media_files,
        .preview_track_rel_path = effective_preview_track_rel_path,
        .series_id = req.series_id,
        .episode_number = req.episode_number,
    };

    {
        std::string json_text;
        (void)glz::write<glz::opts{.prettify = true}>(manifest, json_text);
        std::ofstream sfs(seller_manifests_dir / (pack_id + ".json"), std::ios::binary | std::ios::trunc);
        if (sfs) {
            sfs.write(json_text.data(), static_cast<std::streamsize>(json_text.size()));
        }
        if (write_manifest || !std::filesystem::exists(manifest_dir / "pack_manifest.json", ec)) {
            std::ofstream ofs(manifest_dir / "pack_manifest.json", std::ios::binary | std::ios::trunc);
            if (!ofs) {
                out_error = "Failed to write pack_manifest.json";
                return false;
            }
            ofs.write(json_text.data(), static_cast<std::streamsize>(json_text.size()));
        }
    }

    const int rc = core_seller_mount_folder(node, pack_id.c_str(), folder_path.string().c_str());
    if (rc != 0) {
        out_error = (rc == -2)
            ? "No supported media file found in selected folder"
            : ("core_seller_mount_folder failed (code " + std::to_string(rc) + ")");
        return false;
    }

    {
        std::lock_guard lock(state_mu_);
        mounted_packs_.push_back(MountedPackView{
            .pack_id = pack_id,
            .title = manifest.title,
            .artist = manifest.artist,
            .media_type = media_type,
            .trailer_pack_id = (media_type == "MOVIE" || has_preview_asset) ? trailer_pack_id : std::string{},
            .trailer_file_path = req.trailer_file_path,
            .preview_file_path = preview_file_path,
            .cover_art_path = req.cover_art_path,
            .cover_art_b64 = cover_art_b64,
            .price_cents = manifest.price_cents,
            .description = manifest.description,
            .tags = clean_tags,
            .folder_path = folder_path,
            .media_files = std::move(media_files),
            .preview_track_rel_path = effective_preview_track_rel_path,
            .series_id = req.series_id,
            .episode_number = req.episode_number,
        });
    }

    if (persist_after) {
        save_profile_state_best_effort();
    }
    rescan_library();
    if (publish_to_server) {
        std::string own_err;
        (void)refresh_owned_packs_now(own_err);
    }

    set_status_banner("Mounted " + media_type + " pack: " + manifest.title);
    return true;
}

bool DesktopController::seller_update_pack(
    const SellerUpdatePackRequest& req,
    std::string& out_error) {
    if (req.pack_id.empty()) {
        out_error = "Pack ID cannot be empty";
        return false;
    }

    CoreNode* node = nullptr;
    ControlPlaneClient client;
    std::string seller_id;
    std::string store_name;
    std::string store_icon;
    std::filesystem::path storage_dir;
    MountedPackView existing{};
    bool found = false;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        seller_id = config_.user_id;
        store_name = config_.user_handle;
        store_icon = store_icon_b64_;
        storage_dir = config_.storage_dir;
        for (const auto& mp : mounted_packs_) {
            if (mp.pack_id == req.pack_id) {
                existing = mp;
                found = true;
                break;
            }
        }
    }

    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }
    if (!found) {
        out_error = "Pack is not currently mounted: " + req.pack_id;
        return false;
    }

    MountedPackView updated = existing;
    if (req.title.has_value()) {
        updated.title = *req.title;
    }
    if (updated.title.empty()) {
        out_error = "Pack title cannot be empty";
        return false;
    }
    if (req.artist.has_value()) {
        updated.artist = *req.artist;
    }
    if (req.price_cents.has_value()) {
        updated.price_cents = *req.price_cents;
    }
    if (updated.price_cents <= 0) {
        out_error = "Price must be greater than $0.00";
        return false;
    }
    if (req.description.has_value()) {
        updated.description = *req.description;
    }
    if (req.series_id.has_value()) {
        updated.series_id = *req.series_id;
    }
    if (req.episode_number.has_value()) {
        updated.episode_number = *req.episode_number;
    }

    std::vector<std::string> clean_tags;
    if (!clean_and_validate_tags_client(
            req.tags.has_value() ? *req.tags : existing.tags,
            clean_tags,
            out_error)) {
        return false;
    }
    updated.tags = std::move(clean_tags);

    if (req.cover_art_path.has_value()) {
        updated.cover_art_path = *req.cover_art_path;
        if (!updated.cover_art_path.empty() && !req.cover_art_b64.has_value()) {
            std::string img_err;
            if (!encode_image_file_to_thumbnail_b64(updated.cover_art_path, updated.cover_art_b64, img_err)) {
                out_error = "Cover art error: " + img_err;
                return false;
            }
        }
    }
    if (req.cover_art_b64.has_value()) {
        updated.cover_art_b64 = *req.cover_art_b64;
    }

    std::error_code ec;
    const std::filesystem::path folder_path = updated.folder_path;
    if (folder_path.empty() || !std::filesystem::exists(folder_path, ec)) {
        out_error = "Pack folder no longer exists: " + folder_path.string();
        return false;
    }

    std::vector<PackMediaFile> media_files = scan_supported_media_files(folder_path);
    if (media_files.empty()) {
        out_error = "No supported media files found in pack folder";
        return false;
    }
    updated.media_files = media_files;

    const std::string media_type = normalize_media_type_str(updated.media_type);
    const auto seller_previews_dir = storage_dir / "seller_previews";
    const auto seller_manifests_dir = storage_dir / "seller_manifests";
    std::filesystem::create_directories(seller_previews_dir, ec);
    std::filesystem::create_directories(seller_manifests_dir, ec);

    const std::string old_trailer_pack_id = existing.trailer_pack_id;
    const std::filesystem::path old_preview_file_path = existing.preview_file_path;
    bool regen_preview = false;

    if (media_type == "MOVIE") {
        if (req.trailer_file_path.has_value() && !req.trailer_file_path->empty() &&
            *req.trailer_file_path != existing.trailer_file_path) {
            if (!std::filesystem::exists(*req.trailer_file_path, ec) ||
                !std::filesystem::is_regular_file(*req.trailer_file_path, ec) ||
                !is_video_extension(*req.trailer_file_path)) {
                out_error = "Invalid trailer video file";
                return false;
            }
            updated.trailer_file_path = *req.trailer_file_path;
            regen_preview = true;
        } else if (updated.preview_file_path.empty() || !std::filesystem::exists(updated.preview_file_path, ec)) {
            if (!updated.trailer_file_path.empty() && std::filesystem::exists(updated.trailer_file_path, ec)) {
                regen_preview = true;
            }
        }
    } else {
        if (req.preview_track_rel_path.has_value()) {
            const std::string requested_rel = *req.preview_track_rel_path;
            if (!requested_rel.empty() && requested_rel != existing.preview_track_rel_path) {
                const std::filesystem::path candidate = std::filesystem::is_directory(folder_path, ec)
                    ? (folder_path / requested_rel)
                    : folder_path;
                if (!std::filesystem::exists(candidate, ec) || !std::filesystem::is_regular_file(candidate, ec)) {
                    out_error = "Selected preview track not found in pack folder: " + requested_rel;
                    return false;
                }
                updated.preview_track_rel_path = requested_rel;
                regen_preview = true;
            }
        }
        if (updated.preview_track_rel_path.empty() && !media_files.empty()) {
            updated.preview_track_rel_path = media_files[0].relative_path;
            regen_preview = true;
        }
        if (!regen_preview && (updated.preview_file_path.empty() || !std::filesystem::exists(updated.preview_file_path, ec))) {
            regen_preview = true;
        }
    }

    if (regen_preview) {
        const std::string new_trailer_id = generate_uuid_v4();
        std::filesystem::path new_preview_path;
        if (media_type == "MOVIE") {
            std::string tr_ext = lowercase_ext(updated.trailer_file_path);
            if (tr_ext.empty()) tr_ext = ".mp4";
            new_preview_path = seller_previews_dir / (new_trailer_id + tr_ext);
            bool was_trimmed = false;
            std::string trim_err;
            if (!clip_video_preview_120s(
                    updated.trailer_file_path,
                    new_preview_path,
                    was_trimmed,
                    trim_err,
                    kMaxVideoPreviewSeconds)) {
                out_error = "Failed to cap updated video preview to 120s: " + trim_err;
                return false;
            }
        } else {
            const std::filesystem::path src_audio = std::filesystem::is_directory(folder_path, ec)
                ? (folder_path / updated.preview_track_rel_path)
                : folder_path;
            const std::string src_ext = lowercase_ext(src_audio);
            const std::string prev_ext = (src_ext == ".wav" || src_ext == ".mp3" || src_ext == ".flac" ||
                                          src_ext == ".ogg" || src_ext == ".aac" || src_ext == ".m4a")
                ? src_ext
                : std::string(".wav");
            new_preview_path = seller_previews_dir / (new_trailer_id + prev_ext);
            std::string prev_err;
            if (!generate_music_preview_30s(src_audio, new_preview_path, prev_err, kMaxMusicPreviewSeconds)) {
                new_preview_path = seller_previews_dir / (new_trailer_id + ".wav");
                if (!generate_music_preview_30s(src_audio, new_preview_path, prev_err, kMaxMusicPreviewSeconds)) {
                    out_error = "Failed to generate updated 30s preview: " + prev_err;
                    return false;
                }
            }
        }
        updated.trailer_pack_id = new_trailer_id;
        updated.preview_file_path = new_preview_path;
    }

    const bool has_preview_asset = !updated.preview_file_path.empty() &&
                                   std::filesystem::exists(updated.preview_file_path, ec);
    if (has_preview_asset && !updated.trailer_pack_id.empty()) {
        const PackManifest trailer_manifest{
            .pack_id = updated.trailer_pack_id,
            .title = updated.title + (media_type == "MOVIE" ? " (Trailer)" : " (30s Preview)"),
            .artist = updated.artist,
            .media_type = media_type,
            .is_trailer = true,
            .trailer_pack_id = {},
            .cover_art_b64 = updated.cover_art_b64,
            .store_name = store_name,
            .store_icon_b64 = store_icon,
            .price_cents = 0,
            .description = (media_type == "MOVIE" ? "Trailer for " : "30s Preview for ") + updated.title,
            .tags = updated.tags,
            .files = {PackMediaFile{
                .relative_path = updated.preview_file_path.filename().string(),
                .size_bytes = std::filesystem::file_size(updated.preview_file_path, ec),
            }},
        };
        std::string tr_json;
        (void)glz::write<glz::opts{.prettify = true}>(trailer_manifest, tr_json);
        std::ofstream tfs(seller_manifests_dir / (updated.trailer_pack_id + ".json"), std::ios::binary | std::ios::trunc);
        if (!tfs) {
            out_error = "Failed to write updated preview/trailer manifest";
            return false;
        }
        tfs.write(tr_json.data(), static_cast<std::streamsize>(tr_json.size()));
        tfs.close();

        const int tr_rc = core_seller_mount_folder(
            node, updated.trailer_pack_id.c_str(), updated.preview_file_path.string().c_str());
        if (tr_rc != 0) {
            out_error = "core_seller_mount_folder(updated preview) failed (code " + std::to_string(tr_rc) + ")";
            return false;
        }
    }

    if (regen_preview && !old_trailer_pack_id.empty() && old_trailer_pack_id != updated.trailer_pack_id) {
        (void)core_seller_unmount_pack(node, old_trailer_pack_id.c_str());
        std::filesystem::remove(seller_manifests_dir / (old_trailer_pack_id + ".json"), ec);
        if (!old_preview_file_path.empty() && old_preview_file_path != updated.preview_file_path) {
            std::filesystem::remove(old_preview_file_path, ec);
        }
    }

    const std::filesystem::path manifest_dir =
        std::filesystem::is_directory(folder_path, ec) ? folder_path : folder_path.parent_path();
    const PackManifest manifest{
        .pack_id = updated.pack_id,
        .title = updated.title,
        .artist = updated.artist,
        .media_type = media_type,
        .is_trailer = false,
        .trailer_pack_id = has_preview_asset ? updated.trailer_pack_id : std::string{},
        .cover_art_b64 = updated.cover_art_b64,
        .store_name = store_name,
        .store_icon_b64 = store_icon,
        .price_cents = updated.price_cents,
        .description = updated.description,
        .tags = updated.tags,
        .files = updated.media_files,
        .preview_track_rel_path = updated.preview_track_rel_path,
        .series_id = updated.series_id,
        .episode_number = updated.episode_number,
    };
    {
        std::string json_text;
        (void)glz::write<glz::opts{.prettify = true}>(manifest, json_text);
        std::ofstream sfs(seller_manifests_dir / (updated.pack_id + ".json"), std::ios::binary | std::ios::trunc);
        if (sfs) {
            sfs.write(json_text.data(), static_cast<std::streamsize>(json_text.size()));
        }
        std::ofstream ofs(manifest_dir / "pack_manifest.json", std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(json_text.data(), static_cast<std::streamsize>(json_text.size()));
        }
    }

    // Re-mount main pack in-place (no unmount, store remains open).
    const int rc = core_seller_mount_folder(node, updated.pack_id.c_str(), folder_path.string().c_str());
    if (rc != 0) {
        out_error = "core_seller_mount_folder(update) failed (code " + std::to_string(rc) + ")";
        return false;
    }

    std::vector<std::string> track_names;
    track_names.reserve(std::min<std::size_t>(updated.media_files.size(), 200U));
    for (std::size_t idx = 0; idx < updated.media_files.size() && idx < 200U; ++idx) {
        track_names.push_back(updated.media_files[idx].relative_path);
    }
    const std::string primary_file_name = !updated.media_files.empty()
        ? updated.media_files.front().relative_path
        : std::string{};

    UpdatePackApiResponse cp_res{};
    std::string cp_err;
    if (!client.update_pack(
            UpdatePackApiRequest{
                .pack_id = updated.pack_id,
                .seller_id = seller_id,
                .title = updated.title,
                .artist = updated.artist,
                .media_type = media_type,
                .price_cents = updated.price_cents,
                .description = updated.description,
                .cover_art_b64 = updated.cover_art_b64,
                .tags = updated.tags,
                .trailer_pack_id = has_preview_asset ? updated.trailer_pack_id : std::string{},
                .old_trailer_pack_id = old_trailer_pack_id,
                .has_inline_trailer = has_preview_asset,
                .trailer_title = (media_type == "MOVIE")
                    ? (updated.title + " (Trailer)")
                    : (has_preview_asset ? (updated.title + " (30s Preview)") : std::string{}),
                .preview_track_rel_path = updated.preview_track_rel_path,
                .series_id = updated.series_id,
                .episode_number = updated.episode_number,
                .file_name = primary_file_name,
                .file_count = static_cast<std::uint32_t>(std::max<std::size_t>(updated.media_files.size(), 1U)),
                .track_names = std::move(track_names),
            },
            cp_res,
            cp_err)) {
        out_error = cp_err;
        return false;
    }

    {
        std::lock_guard lock(state_mu_);
        for (auto& mp : mounted_packs_) {
            if (mp.pack_id == updated.pack_id) {
                mp = updated;
                break;
            }
        }
    }

    save_profile_state_best_effort();
    rescan_library();
    std::string refresh_err;
    (void)refresh_online_stores_now(refresh_err);
    set_status_banner("Updated pack in-place: " + updated.title);
    return true;
}

bool DesktopController::seller_unmount_pack(const std::string& pack_id, std::string& out_error) {
    if (pack_id.empty()) {
        out_error = "Pack ID cannot be empty";
        return false;
    }

    CoreNode* node = nullptr;
    ControlPlaneClient client;
    std::string seller_id;
    std::filesystem::path storage_dir;
    std::string trailer_pack_id;
    std::string removed_title;
    bool found = false;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        seller_id = config_.user_id;
        storage_dir = config_.storage_dir;
        for (auto it = mounted_packs_.begin(); it != mounted_packs_.end(); ++it) {
            if (it->pack_id == pack_id) {
                trailer_pack_id = it->trailer_pack_id;
                removed_title = it->title;
                mounted_packs_.erase(it);
                found = true;
                break;
            }
        }
    }

    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }

    (void)core_seller_unmount_pack(node, pack_id.c_str());
    if (!trailer_pack_id.empty()) {
        (void)core_seller_unmount_pack(node, trailer_pack_id.c_str());
    }

    std::string cp_err;
    (void)client.unmount_pack(seller_id, pack_id, trailer_pack_id, cp_err);

    std::error_code ec;
    if (!storage_dir.empty()) {
        std::filesystem::remove(storage_dir / "seller_manifests" / (pack_id + ".json"), ec);
        if (!trailer_pack_id.empty()) {
            std::filesystem::remove(storage_dir / "seller_manifests" / (trailer_pack_id + ".json"), ec);
        }
    }

    save_profile_state_best_effort();
    rescan_library();

    std::string refresh_err;
    (void)refresh_online_stores_now(refresh_err);

    if (found) {
        set_status_banner("Unmounted pack: " + (removed_title.empty() ? pack_id : removed_title));
    } else {
        set_status_banner("Unmounted pack: " + pack_id);
    }
    return true;
}

bool DesktopController::seller_set_store_open(bool is_open, std::string& out_error) {
    CoreNode* node = nullptr;
    ControlPlaneClient client;
    std::string seller_id;
    std::string store_name;
    std::string store_icon;
    std::vector<MountedPackView> mounted_snapshot;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        seller_id = config_.user_id;
        store_name = config_.user_handle;
        store_icon = store_icon_b64_;
        mounted_snapshot = mounted_packs_;
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }

    if (is_open && !seller_id.empty()) {
        std::string open_err;
        if (!client.open_store(seller_id, seller_id, store_name, store_icon, open_err)) {
            out_error = open_err.empty() ? "Failed to open store on Control Plane" : open_err;
            return false;
        }
    }

    const int rc = core_seller_set_store_open(node, is_open ? 1 : 0);
    if (rc != 0) {
        out_error = "core_seller_set_store_open failed (code " + std::to_string(rc) + ")";
        return false;
    }

    store_open_.store(is_open, std::memory_order_release);

    if (!is_open && !seller_id.empty()) {
        std::string close_err;
        (void)client.close_store(seller_id, seller_id, close_err);
    }

    // Ensure every currently mounted pack is published to PostgreSQL and marked active/online
    // in the Control Plane's live registry (handles Mount-Before-Open & clean/reset DB flows).
    if (is_open && !seller_id.empty()) {
        for (const auto& mp : mounted_snapshot) {
            if (mp.pack_id.empty()) {
                continue;
            }
            const std::string media_type = normalize_media_type_str(mp.media_type);
            std::vector<std::string> tags = mp.tags;
            if (tags.empty()) {
                tags.push_back(media_type == "MOVIE" ? "Short Film" : "Electronic");
            }
            std::vector<std::string> track_names;
            track_names.reserve(std::min<std::size_t>(mp.media_files.size(), 200U));
            for (std::size_t idx = 0; idx < mp.media_files.size() && idx < 200U; ++idx) {
                track_names.push_back(mp.media_files[idx].relative_path);
            }
            const std::string primary_file_name = !mp.media_files.empty()
                ? mp.media_files.front().relative_path
                : std::string{};
            const bool has_inline_trailer = !mp.trailer_pack_id.empty();
            const std::string effective_title = mp.title.empty() ? mp.pack_id : mp.title;
            PublishPackApiRequest pub_req{
                .pack_id = mp.pack_id,
                .seller_id = seller_id,
                .title = effective_title,
                .artist = mp.artist,
                .media_type = media_type,
                .is_trailer = false,
                .trailer_pack_id = has_inline_trailer ? mp.trailer_pack_id : std::string{},
                .price_cents = mp.price_cents > 0 ? mp.price_cents : 1000,
                .description = mp.description,
                .cover_art_b64 = mp.cover_art_b64,
                .has_inline_trailer = has_inline_trailer,
                .trailer_title = has_inline_trailer
                    ? (effective_title + (media_type == "MOVIE" ? " (Trailer)" : " (30s Preview)"))
                    : std::string{},
                .tags = std::move(tags),
                .series_id = mp.series_id,
                .episode_number = mp.episode_number,
                .preview_track_rel_path = mp.preview_track_rel_path,
                .file_name = primary_file_name,
                .file_count = static_cast<std::uint32_t>(std::max<std::size_t>(mp.media_files.size(), 1U)),
                .track_names = std::move(track_names),
            };
            PublishPackApiResponse pub_res{};
            std::string pub_err;
            if (!client.publish_pack(pub_req, pub_res, pub_err)) {
                if (pub_err.find("session_invalidated") != std::string::npos) {
                    (void)core_seller_set_store_open(node, 0);
                    store_open_.store(false, std::memory_order_release);
                    out_error = pub_err;
                    return false;
                }
                if (!pub_req.series_id.empty() &&
                    pub_err.find("series_id") != std::string::npos) {
                    // Clean DB may not contain a series created in a previous DB; publish without series link.
                    pub_req.series_id.clear();
                    pub_req.episode_number = 0;
                    pub_err.clear();
                    (void)client.publish_pack(pub_req, pub_res, pub_err);
                }
            }
        }
    }

    set_status_banner(is_open ? "Store is now OPEN (live presence active)" : "Store is now CLOSED");
    std::string refresh_err;
    (void)refresh_online_stores_now(refresh_err);
    if (is_open) {
        (void)refresh_owned_packs_now(refresh_err);
    }
    return true;
}

std::vector<MountedPackView> DesktopController::mounted_packs() const {
    std::lock_guard lock(state_mu_);
    return mounted_packs_;
}

bool DesktopController::has_mounted_pack_id(const std::string& pack_id) const {
    std::lock_guard lock(state_mu_);
    for (const auto& mp : mounted_packs_) {
        if (mp.pack_id == pack_id) {
            return true;
        }
    }
    return false;
}

bool DesktopController::check_folder_duplicate_uid(
    const std::filesystem::path& folder_path,
    DuplicatePackWarning& out_warning) const {
    PackManifest existing_manifest{};
    if (!read_pack_manifest(folder_path, existing_manifest) || existing_manifest.pack_id.empty()) {
        return false;
    }
    std::lock_guard lock(state_mu_);
    for (const auto& mp : mounted_packs_) {
        if (mp.pack_id == existing_manifest.pack_id) {
            out_warning = DuplicatePackWarning{
                .pack_id = existing_manifest.pack_id,
                .existing_folder = mp.folder_path.string(),
                .duplicate_folder = folder_path.string(),
                .detail = "Selected folder contains pack_manifest.json with a Pack UID that is already registered.",
            };
            return true;
        }
    }
    return false;
}

std::vector<DuplicatePackWarning> DesktopController::duplicate_warnings() const {
    std::lock_guard lock(state_mu_);
    return duplicate_warnings_;
}

void DesktopController::record_duplicate_warning(DuplicatePackWarning warning) {
    std::lock_guard lock(state_mu_);
    duplicate_warnings_.push_back(std::move(warning));
}

void DesktopController::clear_duplicate_warnings() {
    std::lock_guard lock(state_mu_);
    duplicate_warnings_.clear();
}

bool DesktopController::refresh_online_stores_now(std::string& out_error) {
    ControlPlaneClient client;
    std::string buyer_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        buyer_id = config_.user_id;
    }

    std::vector<OnlineStoreEntry> stores;
    if (!client.fetch_online_stores(stores, out_error, {}, {}, {}, false, buyer_id)) {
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

bool DesktopController::refresh_owned_packs_now(std::string& out_error) {
    ControlPlaneClient client;
    std::string buyer_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        buyer_id = config_.user_id;
    }
    if (buyer_id.empty()) {
        return true;
    }

    BuyerOwnedApiResponse owned{};
    LibraryApiResponse active_lib{};
    if (client.fetch_library(buyer_id, false, active_lib, out_error)) {
        owned.buyer_id = std::move(active_lib.user_id);
        owned.owned_pack_ids = std::move(active_lib.pack_ids);
        owned.owned_packs = std::move(active_lib.items);
    } else if (!client.fetch_buyer_owned(buyer_id, owned, out_error)) {
        return false;
    }

    LibraryApiResponse archived_lib{};
    std::string archived_err;
    const bool archived_ok = client.fetch_library(buyer_id, true, archived_lib, archived_err);

    bool archived_changed = false;
    {
        std::lock_guard lock(state_mu_);
        owned_packs_ = std::move(owned);
        if (archived_ok) {
            if (archived_library_packs_.size() != archived_lib.items.size()) {
                archived_changed = true;
            } else {
                for (std::size_t i = 0; i < archived_library_packs_.size(); ++i) {
                    if (archived_library_packs_[i].pack_id != archived_lib.items[i].pack_id) {
                        archived_changed = true;
                        break;
                    }
                }
            }
            archived_library_packs_ = std::move(archived_lib.items);
        }
    }
    if (archived_changed) {
        rescan_library();
    }
    return true;
}

BuyerOwnedApiResponse DesktopController::owned_packs() const {
    std::lock_guard lock(state_mu_);
    return owned_packs_;
}

std::vector<OwnedPackEntry> DesktopController::archived_library_packs() const {
    std::lock_guard lock(state_mu_);
    return archived_library_packs_;
}

bool DesktopController::has_local_downloaded_copy(const std::string& pack_id) const {
    if (pack_id.empty()) {
        return false;
    }
    std::filesystem::path dl_dir;
    std::filesystem::path legacy_lib_dir;
    {
        std::lock_guard lock(state_mu_);
        dl_dir = config_.download_dir;
        legacy_lib_dir = config_.storage_dir / "library";
    }
    std::error_code ec;
    const auto has_files = [&](const std::filesystem::path& dir) -> bool {
        if (dir.empty() || !std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
            return false;
        }
        for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
            if (!ec && entry.is_regular_file(ec)) {
                return true;
            }
        }
        return false;
    };
    return has_files(dl_dir / pack_id) || has_files(legacy_lib_dir / pack_id);
}

bool DesktopController::delete_library_pack(
    const std::string& pack_id,
    bool remove_local_files,
    std::string& out_error) {
    if (pack_id.empty()) {
        out_error = "Missing pack_id";
        return false;
    }

    ControlPlaneClient client;
    std::string user_id;
    std::filesystem::path dl_dir;
    std::filesystem::path legacy_lib_dir;
    bool is_currently_mounted = false;
    {
        std::lock_guard lock(state_mu_);
        const auto norm_lower = [](std::string_view sv) {
            std::string out;
            out.reserve(sv.size());
            for (const char c : sv) {
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            }
            return out;
        };
        const std::string target_low = norm_lower(pack_id);
        for (const auto& mp : mounted_packs_) {
            if (norm_lower(mp.pack_id) == target_low) {
                is_currently_mounted = true;
                break;
            }
        }
        client = api_client_;
        user_id = config_.user_id;
        dl_dir = config_.download_dir;
        legacy_lib_dir = config_.storage_dir / "library";
    }

    if (is_currently_mounted) {
        out_error = "Unmount this pack in Publish Pack before removing it from your library.";
        return false;
    }

    LibraryMutationApiResponse resp{};
    if (!client.delete_library_pack(user_id, pack_id, resp, out_error)) {
        return false;
    }

    if (remove_local_files) {
        const auto is_inside_pack_cache = [&](const std::filesystem::path& p) -> bool {
            if (p.empty()) {
                return false;
            }
            const std::filesystem::path norm = p.lexically_normal();
            const std::filesystem::path d1 = (dl_dir / pack_id).lexically_normal();
            const std::filesystem::path d2 = (legacy_lib_dir / pack_id).lexically_normal();
            auto starts_with_path = [](const std::filesystem::path& full, const std::filesystem::path& prefix) {
                if (prefix.empty()) {
                    return false;
                }
                const std::string fs = full.string();
                const std::string ps = prefix.string();
                return fs.size() >= ps.size() && fs.compare(0, ps.size(), ps) == 0;
            };
            return (!dl_dir.empty() && starts_with_path(norm, d1)) ||
                   (!legacy_lib_dir.empty() && starts_with_path(norm, d2));
        };

        const auto a_st = audio_player_.status();
        if (a_st.loaded && is_inside_pack_cache(a_st.current_path)) {
            audio_player_.stop();
        }
        const auto v_st = video_player_.status();
        if (v_st.loaded && is_inside_pack_cache(v_st.current_path)) {
            video_player_.unload();
        }

        std::error_code ec;
        if (!dl_dir.empty()) {
            std::filesystem::remove_all(dl_dir / pack_id, ec);
        }
        if (!legacy_lib_dir.empty()) {
            std::filesystem::remove_all(legacy_lib_dir / pack_id, ec);
        }
    }

    std::string refresh_err;
    (void)refresh_owned_packs_now(refresh_err);
    rescan_library();
    save_profile_state_best_effort();
    (void)refresh_online_stores_now(refresh_err);
    push_toast(
        "info",
        "Moved to Library Trash",
        remove_local_files
            ? "Pack archived and local cached files removed."
            : "Pack archived. You can restore it anytime from Deleted / Trash.",
        5.0F);
    return true;
}

bool DesktopController::restore_library_pack(
    const std::string& pack_id,
    std::string& out_error) {
    if (pack_id.empty()) {
        out_error = "Missing pack_id";
        return false;
    }

    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }

    LibraryMutationApiResponse resp{};
    if (!client.restore_library_pack(user_id, pack_id, resp, out_error)) {
        return false;
    }

    std::string refresh_err;
    (void)refresh_owned_packs_now(refresh_err);
    rescan_library();
    (void)refresh_online_stores_now(refresh_err);
    push_toast("info", "Restored to Library", "Pack is back in your active Library.", 5.0F);
    return true;
}

OwnedPackStatus DesktopController::get_pack_ownership_status(const std::string& pack_id) const {
    OwnedPackStatus status{};
    if (pack_id.empty()) {
        return status;
    }

    std::vector<LibraryTrack> candidate_tracks;
    {
        std::lock_guard lock(state_mu_);
        for (const auto& op : owned_packs_.owned_packs) {
            if (op.pack_id == pack_id) {
                status.is_owned = true;
                status.is_creator = op.is_creator || (op.source == "creator");
                status.is_archived = op.is_archived;
                status.source = op.source;
                status.download_count = op.download_count;
                status.remaining_free_downloads = op.remaining_free_downloads;
                status.next_redownload_fee_cents = op.next_redownload_fee_cents;
                status.seeder_online = op.seeder_online;
                status.seeder_role = op.seeder_role;
                break;
            }
        }
        if (!status.is_owned) {
            for (const auto& op : archived_library_packs_) {
                if (op.pack_id == pack_id) {
                    status.is_owned = true;
                    status.is_creator = op.is_creator || (op.source == "creator");
                    status.is_archived = true;
                    status.source = op.source;
                    status.download_count = op.download_count;
                    status.remaining_free_downloads = op.remaining_free_downloads;
                    status.next_redownload_fee_cents = op.next_redownload_fee_cents;
                    status.seeder_online = op.seeder_online;
                    status.seeder_role = op.seeder_role;
                    break;
                }
            }
        }
        for (const auto& mp : mounted_packs_) {
            if (mp.pack_id == pack_id) {
                status.is_owned = true;
                status.is_creator = true;
                if (status.source.empty()) {
                    status.source = "creator";
                }
                status.seeder_online = true;
                if (status.seeder_role.empty()) {
                    status.seeder_role = "seller";
                }
                break;
            }
        }
        if (!status.is_owned) {
            for (const auto& inv : buyer_invoices_.invoices) {
                if (inv.pack_id == pack_id && inv.event_type == "PACK_PURCHASE") {
                    status.is_owned = true;
                    status.source = "purchase";
                    status.download_count = inv.download_count;
                    status.remaining_free_downloads = inv.remaining_free_downloads;
                    status.next_redownload_fee_cents = (inv.remaining_free_downloads > 0)
                        ? 0LL
                        : std::max<std::int64_t>(10LL, (inv.amount_cents * 10LL) / 100LL);
                    break;
                }
            }
        }
        for (const auto& st : online_stores_) {
            for (const auto& pk : st.packs) {
                if (pk.pack_id == pack_id) {
                    if (pk.is_owned) {
                        status.is_owned = true;
                        if (pk.is_creator) {
                            status.is_creator = true;
                            status.source = "creator";
                        }
                        if (pk.is_archived) {
                            status.is_archived = true;
                        }
                        if (status.remaining_free_downloads == 0 && pk.remaining_free_downloads > 0) {
                            status.remaining_free_downloads = pk.remaining_free_downloads;
                        }
                        if (status.next_redownload_fee_cents == 0 && pk.next_redownload_fee_cents > 0) {
                            status.next_redownload_fee_cents = pk.next_redownload_fee_cents;
                        }
                    }
                    status.seeder_online = true;
                    if (status.seeder_role.empty()) {
                        status.seeder_role = "seller";
                    }
                    break;
                }
            }
        }
        for (const auto& tr : library_tracks_) {
            if (tr.pack_id == pack_id) {
                candidate_tracks.push_back(tr);
            }
        }
    }

    std::error_code ec;
    for (auto& tr : candidate_tracks) {
        if (!tr.full_path.empty() &&
            std::filesystem::exists(tr.full_path, ec) &&
            std::filesystem::is_regular_file(tr.full_path, ec)) {
            status.local_tracks.push_back(std::move(tr));
        }
    }
    status.local_copy_present = !status.local_tracks.empty();
    return status;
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

bool DesktopController::refresh_sales_and_invoices_now(std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }

    SellerSalesApiResponse sales{};
    BuyerInvoicesApiResponse invoices{};
    std::string sales_err;
    std::string inv_err;
    const bool sales_ok = client.fetch_seller_sales(user_id, sales, sales_err);
    const bool inv_ok = client.fetch_buyer_invoices(user_id, invoices, inv_err);

    if (!sales_ok && !inv_ok) {
        out_error = !sales_err.empty() ? sales_err : inv_err;
        return false;
    }

    {
        std::lock_guard lock(state_mu_);
        if (sales_ok) {
            seller_sales_ = std::move(sales);
        }
        if (inv_ok) {
            buyer_invoices_ = std::move(invoices);
        }
    }
    if (!sales_ok) {
        out_error = sales_err;
        return false;
    }
    if (!inv_ok) {
        out_error = inv_err;
        return false;
    }
    return true;
}

SellerSalesApiResponse DesktopController::seller_sales() const {
    std::lock_guard lock(state_mu_);
    return seller_sales_;
}

BuyerInvoicesApiResponse DesktopController::buyer_invoices() const {
    std::lock_guard lock(state_mu_);
    return buyer_invoices_;
}

bool DesktopController::export_ledger_csv(
    const std::filesystem::path& output_path,
    std::string& out_error) const {
    if (output_path.empty()) {
        out_error = "Export CSV path cannot be empty";
        return false;
    }

    SellerSalesApiResponse sales_copy;
    BuyerInvoicesApiResponse invoices_copy;
    {
        std::lock_guard lock(state_mu_);
        sales_copy = seller_sales_;
        invoices_copy = buyer_invoices_;
    }

    std::error_code ec;
    if (output_path.has_parent_path()) {
        std::filesystem::create_directories(output_path.parent_path(), ec);
    }

    std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open CSV file for write: " + output_path.string();
        return false;
    }

    ofs << "ledger_section,event_type,created_at_utc,receipt_id,pack_id,pack_title,"
           "counterparty_id,gross_or_paid_cents,gross_or_paid_usd,seller_payable_cents,"
           "platform_fee_cents,download_count,remaining_free_downloads\n";

    for (const auto& s : sales_copy.sales) {
        ofs << "SELLER_SALE,"
            << csv_escape(s.event_type) << ','
            << csv_escape(s.created_at_utc) << ','
            << csv_escape(s.receipt_id) << ','
            << csv_escape(s.pack_id) << ','
            << csv_escape(s.pack_title) << ','
            << csv_escape(s.buyer_id) << ','
            << s.gross_amount_cents << ','
            << csv_escape(format_usd_cents(s.gross_amount_cents)) << ','
            << s.seller_payable_cents << ','
            << s.platform_fee_cents << ','
            << s.download_count << ','
            << "0\n";
    }

    for (const auto& inv : invoices_copy.invoices) {
        ofs << "BUYER_INVOICE,"
            << csv_escape(inv.event_type) << ','
            << csv_escape(inv.created_at_utc) << ','
            << csv_escape(inv.receipt_id) << ','
            << csv_escape(inv.pack_id) << ','
            << csv_escape(inv.pack_title) << ','
            << csv_escape(inv.seller_id) << ','
            << inv.amount_cents << ','
            << csv_escape(format_usd_cents(inv.amount_cents)) << ','
            << "0,0,"
            << inv.download_count << ','
            << inv.remaining_free_downloads << '\n';
    }

    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush CSV export file";
        return false;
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

bool DesktopController::set_paystack_email(const std::string& email, std::string& out_error) {
    std::string trimmed = email;
    while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t' || trimmed.front() == '\r' || trimmed.front() == '\n')) {
        trimmed.erase(trimmed.begin());
    }
    while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t' || trimmed.back() == '\r' || trimmed.back() == '\n')) {
        trimmed.pop_back();
    }
    {
        std::lock_guard lock(state_mu_);
        config_.paystack_email = std::move(trimmed);
    }
    return save_profile_state(out_error);
}

std::string DesktopController::build_paystack_checkout_url(
    int tier_usd,
    const std::string& email_override) const {
    const int valid_tier =
        (tier_usd == 5 || tier_usd == 10 || tier_usd == 25 || tier_usd == 50) ? tier_usd : 10;

    std::string base_url;
    std::string user_id;
    std::string saved_email;
    {
        std::lock_guard lock(state_mu_);
        base_url = config_.server_http_url;
        user_id = config_.user_id;
        saved_email = config_.paystack_email;
    }

    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }

    std::string email = email_override.empty() ? saved_email : email_override;
    while (!email.empty() && (email.front() == ' ' || email.front() == '\t' || email.front() == '\r' || email.front() == '\n')) {
        email.erase(email.begin());
    }
    while (!email.empty() && (email.back() == ' ' || email.back() == '\t' || email.back() == '\r' || email.back() == '\n')) {
        email.pop_back();
    }
    if (email.empty()) {
        email = "buyer@kaarbit.local";
    }

    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string encoded_email;
    encoded_email.reserve(email.size() * 3U);
    for (const unsigned char uc : email) {
        const bool unreserved =
            (uc >= 'A' && uc <= 'Z') ||
            (uc >= 'a' && uc <= 'z') ||
            (uc >= '0' && uc <= '9') ||
            uc == '-' || uc == '.' || uc == '_' || uc == '~';
        if (unreserved) {
            encoded_email.push_back(static_cast<char>(uc));
        } else {
            encoded_email.push_back('%');
            encoded_email.push_back(kHex[(uc >> 4U) & 0x0FU]);
            encoded_email.push_back(kHex[uc & 0x0FU]);
        }
    }

    return base_url + "/checkout/paystack?buyer_id=" + user_id +
           "&tier=" + std::to_string(valid_tier) +
           "&email=" + encoded_email;
}

bool DesktopController::start_buy_and_pull(
    const std::string& seller_id,
    const std::string& pack_id,
    std::int64_t amount_cents,
    std::string& out_error,
    const std::string& pack_title) {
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
    std::filesystem::path dl_dir;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        buyer_id = config_.user_id;
        dl_dir = config_.download_dir;
        std::string resolved_title = pack_title;
        std::string resolved_artist;
        for (const auto& st : online_stores_) {
            for (const auto& pk : st.packs) {
                if (pk.pack_id == pack_id) {
                    if (resolved_title.empty()) {
                        resolved_title = pk.title;
                    }
                    resolved_artist = !pk.artist.empty() ? pk.artist : st.store_name;
                    break;
                }
            }
        }
        if (!resolved_title.empty() || !resolved_artist.empty()) {
            auto& meta = pack_meta_cache_[pack_id];
            if (!resolved_title.empty()) {
                meta.title = resolved_title;
            }
            if (!resolved_artist.empty()) {
                meta.artist = resolved_artist;
            }
        }
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }
    if (!dl_dir.empty() && !ensure_directory_writable(dl_dir, out_error)) {
        push_toast("error", "Download Folder Not Writable", out_error, 8.0F);
        return false;
    }

    {
        std::lock_guard lock(pull_mu_);
        pull_started_at_ = std::chrono::steady_clock::now();
        pull_progress_ = PullProgressState{
            .job_id = next_pull_job_id_.fetch_add(1ULL, std::memory_order_relaxed),
            .active = true,
            .pack_id = pack_id,
            .chunks_done = 0,
            .chunks_total = 0,
            .speed_kbps = 0.0,
            .status_code = 0,
            .status_message = "Purchasing license on Control Plane...",
            .final_path = {},
            .succeeded = false,
            .failed = false,
        };
    }

    pull_thread_ = std::thread([this, node, client, buyer_id, seller_id, pack_id, amount_cents, pack_title]() {
        BuyApiRequest buy_req{
            .buyer_id = buyer_id,
            .seller_id = seller_id,
            .pack_id = pack_id,
            .amount_cents = amount_cents,
            .fx_rate_ngn = "1600.0000",
            .pack_title = pack_title,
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
            pull_progress_.status_message = "Connecting directly to creator...";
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
            save_profile_state_best_effort();
            std::string bal_err;
            (void)refresh_wallet_balance_now(bal_err);
            (void)refresh_owned_packs_now(bal_err);
            (void)refresh_sales_and_invoices_now(bal_err);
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
                    pull_progress_.status_message = "Direct download failed (code " + std::to_string(rc) + ")";
                }
            }
        }
        pull_cv_.notify_all();

        if (rc == 0) {
            set_status_banner("Pack pulled & verified: " + short_id(pack_id));
        } else {
            set_status_banner("Pack pull failed (code " + std::to_string(rc) + ")");
        }
    });

    return true;
}

bool DesktopController::start_redownload_and_pull(
    const std::string& pack_id,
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
    std::filesystem::path dl_dir;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        buyer_id = config_.user_id;
        dl_dir = config_.download_dir;
        for (const auto& inv : buyer_invoices_.invoices) {
            if (inv.pack_id == pack_id && !inv.pack_title.empty()) {
                pack_meta_cache_[pack_id].title = inv.pack_title;
                break;
            }
        }
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }
    if (!dl_dir.empty() && !ensure_directory_writable(dl_dir, out_error)) {
        push_toast("error", "Download Folder Not Writable", out_error, 8.0F);
        return false;
    }

    {
        std::lock_guard lock(pull_mu_);
        pull_started_at_ = std::chrono::steady_clock::now();
        pull_progress_ = PullProgressState{
            .job_id = next_pull_job_id_.fetch_add(1ULL, std::memory_order_relaxed),
            .active = true,
            .pack_id = pack_id,
            .chunks_done = 0,
            .chunks_total = 0,
            .speed_kbps = 0.0,
            .status_code = 0,
            .status_message = "Requesting fresh re-download token...",
            .final_path = {},
            .succeeded = false,
            .failed = false,
        };
    }

    pull_thread_ = std::thread([this, node, client, buyer_id, pack_id]() {
        const RedownloadApiRequest req{
            .buyer_id = buyer_id,
            .pack_id = pack_id,
            .fx_rate_ngn = "1600.0000",
        };
        RedownloadApiResponse res{};
        std::string receipt_json;
        std::string err;

        if (!client.redownload_pack(req, res, receipt_json, err)) {
            std::lock_guard lock(pull_mu_);
            pull_progress_.active = false;
            pull_progress_.failed = true;
            pull_progress_.status_code = -101;
            pull_progress_.status_message = err;
            pull_cv_.notify_all();
            set_status_banner("Re-download failed: " + err);
            return;
        }

        {
            std::lock_guard lock(state_mu_);
            wallet_balance_.wallet_balance_cents = res.buyer_balance_cents;
        }

        {
            std::lock_guard lock(pull_mu_);
            pull_progress_.status_message =
                (res.fee_cents == 0)
                    ? ("Re-download #" + std::to_string(res.download_count) + " (FREE) - connecting directly to creator...")
                    : ("Re-download #" + std::to_string(res.download_count) + " (" + format_usd_cents(res.fee_cents) + " fee) - connecting...");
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
            save_profile_state_best_effort();
            std::string bal_err;
            (void)refresh_wallet_balance_now(bal_err);
            (void)refresh_owned_packs_now(bal_err);
            (void)refresh_sales_and_invoices_now(bal_err);
        }

        {
            std::lock_guard lock(pull_mu_);
            pull_progress_.active = false;
            if (rc == 0) {
                pull_progress_.succeeded = true;
                pull_progress_.failed = false;
            } else {
                pull_progress_.succeeded = false;
                pull_progress_.failed = true;
                pull_progress_.status_code = rc;
                if (pull_progress_.status_message.empty()) {
                    pull_progress_.status_message = "Re-download failed (code " + std::to_string(rc) + ")";
                }
            }
        }
        pull_cv_.notify_all();
    });

    return true;
}

bool DesktopController::start_trailer_pull(
    const std::string& seller_id,
    const std::string& trailer_pack_id,
    const std::string& pack_title,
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
    std::filesystem::path dl_dir;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        client = api_client_;
        buyer_id = config_.user_id;
        dl_dir = config_.download_dir;
        if (!pack_title.empty()) {
            pack_meta_cache_[trailer_pack_id].title = pack_title;
        }
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }
    if (!dl_dir.empty() && !ensure_directory_writable(dl_dir, out_error)) {
        push_toast("error", "Download Folder Not Writable", out_error, 8.0F);
        return false;
    }

    {
        std::lock_guard lock(pull_mu_);
        pull_started_at_ = std::chrono::steady_clock::now();
        pull_progress_ = PullProgressState{
            .job_id = next_pull_job_id_.fetch_add(1ULL, std::memory_order_relaxed),
            .active = true,
            .pack_id = trailer_pack_id,
            .chunks_done = 0,
            .chunks_total = 0,
            .speed_kbps = 0.0,
            .status_code = 0,
            .status_message = "Requesting trailer pull...",
            .final_path = {},
            .succeeded = false,
            .failed = false,
        };
    }

    pull_thread_ = std::thread([this, node, client, buyer_id, seller_id, trailer_pack_id, pack_title]() {
        const TrailerPullApiRequest req{
            .buyer_id = buyer_id,
            .seller_id = seller_id,
            .trailer_pack_id = trailer_pack_id,
            .fx_rate_ngn = "1600.0000",
            .pack_title = pack_title,
        };
        TrailerPullApiResponse res{};
        std::string receipt_json;
        std::string err;

        if (!client.pull_trailer(req, res, receipt_json, err)) {
            std::lock_guard lock(pull_mu_);
            pull_progress_.active = false;
            pull_progress_.failed = true;
            pull_progress_.status_code = -102;
            pull_progress_.status_message = err;
            pull_cv_.notify_all();
            set_status_banner("Trailer pull failed: " + err);
            return;
        }

        {
            std::lock_guard lock(state_mu_);
            wallet_balance_.wallet_balance_cents = res.buyer_balance_cents;
        }

        {
            std::lock_guard lock(pull_mu_);
            pull_progress_.status_message =
                (res.fee_cents == 0)
                    ? "Trailer Pull #1 (FREE) - connecting directly to creator..."
                    : ("Trailer Pull #" + std::to_string(res.pull_count) + " ($0.10 fee) - connecting...");
        }

        const int rc = core_buyer_pull_pack(
            node,
            trailer_pack_id.c_str(),
            reinterpret_cast<const uint8_t*>(receipt_json.data()),
            receipt_json.size(),
            &DesktopController::on_core_progress,
            &DesktopController::on_core_status,
            this);

        if (rc == 0) {
            rescan_library();
            rescan_relay_cache();
            save_profile_state_best_effort();
            std::string bal_err;
            (void)refresh_wallet_balance_now(bal_err);
            (void)refresh_owned_packs_now(bal_err);
            (void)refresh_sales_and_invoices_now(bal_err);
        }

        {
            std::lock_guard lock(pull_mu_);
            pull_progress_.active = false;
            if (rc == 0) {
                pull_progress_.succeeded = true;
                pull_progress_.failed = false;
            } else {
                pull_progress_.succeeded = false;
                pull_progress_.failed = true;
                pull_progress_.status_code = rc;
                if (pull_progress_.status_message.empty()) {
                    pull_progress_.status_message = "Trailer download failed (code " + std::to_string(rc) + ")";
                }
            }
        }
        pull_cv_.notify_all();
    });

    return true;
}

bool DesktopController::start_pull_with_receipt(
    const std::string& pack_id,
    const std::string& receipt_token_json,
    std::string& out_error,
    const std::string& pack_title) {
    if (pack_id.empty()) {
        out_error = "pack_id is required";
        return false;
    }
    if (receipt_token_json.empty()) {
        out_error = "receipt_token_json is required";
        return false;
    }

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
    std::filesystem::path dl_dir;
    {
        std::lock_guard lock(state_mu_);
        node = core_node_;
        dl_dir = config_.download_dir;
        if (!pack_title.empty()) {
            pack_meta_cache_[pack_id].title = pack_title;
        }
    }
    if (!node) {
        out_error = "CoreNode is not connected";
        return false;
    }
    if (!dl_dir.empty() && !ensure_directory_writable(dl_dir, out_error)) {
        push_toast("error", "Download Folder Not Writable", out_error, 8.0F);
        return false;
    }

    {
        std::lock_guard lock(pull_mu_);
        pull_started_at_ = std::chrono::steady_clock::now();
        pull_progress_ = PullProgressState{
            .job_id = next_pull_job_id_.fetch_add(1ULL, std::memory_order_relaxed),
            .active = true,
            .pack_id = pack_id,
            .chunks_done = 0,
            .chunks_total = 0,
            .speed_kbps = 0.0,
            .status_code = 0,
            .status_message = "Connecting directly to creator...",
            .final_path = {},
            .succeeded = false,
            .failed = false,
        };
    }

    pull_thread_ = std::thread([this, node, pack_id, receipt_token_json]() {
        const int rc = core_buyer_pull_pack(
            node,
            pack_id.c_str(),
            reinterpret_cast<const uint8_t*>(receipt_token_json.data()),
            receipt_token_json.size(),
            &DesktopController::on_core_progress,
            &DesktopController::on_core_status,
            this);

        if (rc == 0) {
            rescan_library();
            rescan_relay_cache();
            save_profile_state_best_effort();
            std::string bal_err;
            (void)refresh_wallet_balance_now(bal_err);
            (void)refresh_owned_packs_now(bal_err);
            (void)refresh_sales_and_invoices_now(bal_err);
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
                    pull_progress_.status_message = "Direct download failed (code " + std::to_string(rc) + ")";
                }
            }
        }
        pull_cv_.notify_all();

        if (rc == 0) {
            set_status_banner("Pack pulled & verified: " + short_id(pack_id));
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

void DesktopController::clear_pull_progress(const std::string& pack_id) {
    std::lock_guard lock(pull_mu_);
    if (pull_progress_.active) {
        return;
    }
    if (pack_id.empty() ||
        pull_progress_.pack_id == pack_id ||
        std::to_string(pull_progress_.job_id) == pack_id) {
        pull_progress_ = PullProgressState{};
    }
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
    constexpr std::uint64_t kChunkBytes = 64ULL * 1024ULL;
    self->pull_progress_.downloaded_bytes = static_cast<std::uint64_t>(chunks_done) * kChunkBytes;
    self->pull_progress_.total_bytes = static_cast<std::uint64_t>(chunks_total) * kChunkBytes;
    if (chunks_total > 0U) {
        self->pull_progress_.percent = std::clamp(
            (static_cast<double>(chunks_done) * 100.0) / static_cast<double>(chunks_total),
            0.0,
            100.0);
    } else {
        self->pull_progress_.percent = 0.0;
    }
    if (self->pull_started_at_.time_since_epoch().count() > 0) {
        const auto elapsed = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - self->pull_started_at_).count();
        if (elapsed >= 0.02) {
            self->pull_progress_.speed_kbps = (static_cast<double>(chunks_done) * 64.0) / elapsed;
            self->pull_progress_.speed_mbps = self->pull_progress_.speed_kbps / 1024.0;
        }
    }
    self->pull_progress_.status_message =
        "Downloading " + std::to_string(static_cast<int>(std::round(self->pull_progress_.percent))) +
        "% (" + std::to_string(chunks_done) + "/" + std::to_string(chunks_total) + " chunks)";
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
        self->pull_progress_.percent = 100.0;
        if (self->pull_progress_.chunks_total > 0U) {
            self->pull_progress_.chunks_done = self->pull_progress_.chunks_total;
        }
        std::error_code sz_ec;
        const std::filesystem::path fin_p(message);
        if (std::filesystem::is_regular_file(fin_p, sz_ec)) {
            const auto fsz = std::filesystem::file_size(fin_p, sz_ec);
            if (!sz_ec && fsz > 0ULL) {
                self->pull_progress_.downloaded_bytes = fsz;
                self->pull_progress_.total_bytes = fsz;
            }
        }
        self->pull_progress_.status_message = "Completed: " + fin_p.filename().string();
    } else if (message) {
        self->pull_progress_.status_message = message;
    }
}

void DesktopController::on_core_event(const char* event_type, const char* json_payload, void* user_data) {
    auto* self = static_cast<DesktopController*>(user_data);
    if (!self || !event_type || !json_payload) {
        return;
    }

    const std::string_view type_sv(event_type);
    const std::string_view json_sv(json_payload);

    std::string my_user_id;
    {
        std::lock_guard lock(self->state_mu_);
        my_user_id = self->config_.user_id;
    }

    if (type_sv == "store_updated" || type_sv == "pack_mounted" ||
        type_sv == "pack_updated" || type_sv == "pack_unmounted" ||
        type_sv == "session_invalidated") {
        const std::uint64_t seq = self->store_event_seq_.fetch_add(1ULL, std::memory_order_acq_rel) + 1ULL;
        {
            std::lock_guard lock(self->state_mu_);
            self->last_store_event_json_ = std::string(json_sv);
            self->store_events_.emplace_back(seq, std::string(json_sv));
            while (self->store_events_.size() > 64U) {
                self->store_events_.pop_front();
            }
        }
        self->poller_cv_.notify_all();
        return;
    }

    if (type_sv == "purchase_confirmed") {
        ws_event_detail::WsPurchaseConfirmedPayload ev{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, json_sv)) {
            const std::string pack_label = !ev.pack_title.empty() ? ev.pack_title : short_id(ev.pack_id);
            const bool is_redownload = (ev.event_kind == "redownload");
            const bool am_seller = (!my_user_id.empty() && ev.seller_id == my_user_id);

            std::string title = is_redownload
                ? (am_seller ? "Re-download Confirmed (Seller)" : "Re-download Confirmed")
                : (am_seller ? "New Sale Confirmed!" : "Purchase Confirmed");

            std::string body = "Pack: " + pack_label;
            if (is_redownload) {
                body += " | DL #" + std::to_string(ev.download_count);
                body += (ev.amount_cents == 0)
                    ? " (FREE)"
                    : (" (" + format_usd_cents(ev.amount_cents) + " fee)");
            } else {
                body += " | " + format_usd_cents(ev.amount_cents);
            }
            self->push_toast("purchase_confirmed", std::move(title), std::move(body));
            self->force_refresh_ledger_.store(true, std::memory_order_release);
            self->poller_cv_.notify_all();
        }
        return;
    }

    if (type_sv == "download_completed") {
        ws_event_detail::WsDownloadCompletedPayload ev{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, json_sv)) {
            const std::string pack_label = !ev.pack_title.empty()
                ? ev.pack_title
                : (!ev.file_name.empty() ? ev.file_name : short_id(ev.pack_id));
            const bool am_seller = (!my_user_id.empty() && ev.seller_id == my_user_id);

            std::string title = am_seller ? "Buyer Download Completed" : "Download Completed";
            std::string body = "Pack: " + pack_label;
            if (!ev.file_name.empty()) {
                body += " (" + ev.file_name + ")";
            }
            self->push_toast("download_completed", std::move(title), std::move(body));
            self->force_refresh_ledger_.store(true, std::memory_order_release);
            self->poller_cv_.notify_all();
        }
        return;
    }

    if (type_sv == "admin_message") {
        ws_event_detail::WsAdminMessagePayload ev{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, json_sv)) {
            if (!ev.title.empty() && !ev.body.empty()) {
                AdminNoticeEntry incoming{
                    .id = ev.message_id,
                    .target_user_id = ev.target_user_id,
                    .is_broadcast = ev.is_broadcast,
                    .title = ev.title,
                    .body = ev.body,
                    .created_at_utc = ev.created_at_utc,
                };
                bool should_toast = false;
                {
                    std::lock_guard lock(self->state_mu_);
                    const bool dismissed = is_notice_dismissed(self->dismissed_notice_ids_, incoming);
                    if (!dismissed) {
                        bool exists = false;
                        for (const auto& existing : self->admin_notices_) {
                            if ((!incoming.id.empty() && existing.id == incoming.id) ||
                                (existing.title == incoming.title && existing.body == incoming.body)) {
                                exists = true;
                                break;
                            }
                        }
                        if (!exists) {
                            self->admin_notices_.insert(
                                self->admin_notices_.begin(),
                                std::move(incoming));
                            if (self->admin_notices_.size() > 10U) {
                                self->admin_notices_.resize(10U);
                            }
                            should_toast = true;
                        }
                    }
                }
                if (should_toast) {
                    const std::string toast_title =
                        std::string(ev.is_broadcast ? "[ADMIN BROADCAST] " : "[ADMIN NOTICE] ") + ev.title;
                    self->push_toast("admin_message", toast_title, ev.body, 12.0F);
                }
            }
        }
        return;
    }

    if (type_sv == "wallet_credited") {
        ws_event_detail::WsWalletCreditedPayload ev{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, json_sv)) {
            if (ev.buyer_id.empty() || ev.buyer_id == my_user_id) {
                if (ev.balance_cents >= 0) {
                    std::lock_guard lock(self->state_mu_);
                    self->wallet_balance_.wallet_balance_cents = ev.balance_cents;
                }
                const std::string provider_label =
                    (ev.provider == "paystack") ? "Paystack" : (ev.provider.empty() ? "Wallet" : ev.provider);
                const std::string title = "Wallet Credited (" + provider_label + ")";
                const std::string body =
                    "+" + format_usd_cents(ev.credited_cents) +
                    " added | Balance: " + format_usd_cents(ev.balance_cents);
                self->push_toast("wallet_credited", title, body, 8.0F);
                self->set_status_banner("Wallet credited +" + format_usd_cents(ev.credited_cents));
                self->force_refresh_ledger_.store(true, std::memory_order_release);
                self->poller_cv_.notify_all();
            }
        }
    }
}

void DesktopController::push_toast(
    std::string event_type,
    std::string title,
    std::string message,
    float duration_seconds) {
    std::lock_guard lock(state_mu_);
    const auto now = std::chrono::steady_clock::now();
    // Prune expired toasts and cap queue length.
    toasts_.erase(
        std::remove_if(toasts_.begin(), toasts_.end(), [&](const ToastNotification& t) {
            const float elapsed = std::chrono::duration<float>(now - t.created_at).count();
            return elapsed >= t.duration_seconds;
        }),
        toasts_.end());
    if (toasts_.size() >= 8U) {
        toasts_.erase(toasts_.begin());
    }
    toasts_.push_back(ToastNotification{
        .id = next_toast_id_++,
        .event_type = std::move(event_type),
        .title = std::move(title),
        .message = std::move(message),
        .created_at = now,
        .duration_seconds = duration_seconds,
    });
}

std::vector<ToastNotification> DesktopController::active_toasts() const {
    std::lock_guard lock(state_mu_);
    const auto now = std::chrono::steady_clock::now();
    std::vector<ToastNotification> live;
    live.reserve(toasts_.size());
    for (const auto& t : toasts_) {
        const float elapsed = std::chrono::duration<float>(now - t.created_at).count();
        if (elapsed < t.duration_seconds) {
            live.push_back(t);
        }
    }
    return live;
}

void DesktopController::dismiss_toast(std::uint64_t toast_id) {
    std::lock_guard lock(state_mu_);
    toasts_.erase(
        std::remove_if(toasts_.begin(), toasts_.end(), [&](const ToastNotification& t) {
            return t.id == toast_id;
        }),
        toasts_.end());
}

bool DesktopController::submit_rating(
    const std::string& receipt_id,
    std::int32_t stars,
    const std::string& comment,
    std::string& out_error) {
    ControlPlaneClient client;
    std::string buyer_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        buyer_id = config_.user_id;
    }
    CreateRatingApiResponse resp{};
    if (!client.submit_rating(
            CreateRatingApiRequest{
                .receipt_id = receipt_id,
                .buyer_id = buyer_id,
                .stars = stars,
                .comment = comment,
            },
            resp,
            out_error)) {
        return false;
    }
    std::string err_ignored;
    (void)refresh_online_stores_now(err_ignored);
    return true;
}

bool DesktopController::submit_abuse_report(
    const std::string& target_user_id,
    const std::string& pack_id,
    const std::string& receipt_id,
    const std::string& category,
    const std::string& details,
    std::string& out_error) {
    ControlPlaneClient client;
    std::string reporter_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        reporter_id = config_.user_id;
    }
    CreateReportApiResponse resp{};
    if (!client.submit_abuse_report(
            CreateReportApiRequest{
                .reporter_id = reporter_id,
                .target_user_id = target_user_id,
                .pack_id = pack_id,
                .receipt_id = receipt_id,
                .category = category,
                .details = details,
            },
            resp,
            out_error)) {
        return false;
    }
    std::string err_ignored;
    (void)refresh_online_stores_now(err_ignored);
    return true;
}

bool DesktopController::refresh_admin_messages_now(std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }
    if (user_id.empty()) {
        return true;
    }
    UserMessagesApiResponse resp{};
    if (!client.fetch_user_messages(user_id, resp, out_error)) {
        return false;
    }

    std::lock_guard lock(state_mu_);
    std::vector<AdminNoticeEntry> filtered;
    filtered.reserve(resp.messages.size());
    std::unordered_set<std::string> seen_ids;
    std::unordered_set<std::string> seen_content;
    for (auto& msg : resp.messages) {
        if (is_notice_dismissed(dismissed_notice_ids_, msg)) {
            continue;
        }
        if (!msg.id.empty() && !seen_ids.insert(msg.id).second) {
            continue;
        }
        if (!seen_content.insert(make_notice_content_key(msg.title, msg.body)).second) {
            continue;
        }
        filtered.push_back(std::move(msg));
        if (filtered.size() >= 5U) {
            break;
        }
    }
    admin_notices_ = std::move(filtered);
    return true;
}

std::vector<AdminNoticeEntry> DesktopController::active_admin_notices() const {
    std::lock_guard lock(state_mu_);
    return admin_notices_;
}

void DesktopController::dismiss_admin_notice(const std::string& notice_id) {
    {
        std::lock_guard lock(state_mu_);
        if (!notice_id.empty()) {
            dismissed_notice_ids_.insert(notice_id);
        }
        for (const auto& n : admin_notices_) {
            const std::string content_key = make_notice_content_key(n.title, n.body);
            if ((!notice_id.empty() && n.id == notice_id) || content_key == notice_id) {
                dismissed_notice_ids_.insert(content_key);
                if (!n.id.empty()) {
                    dismissed_notice_ids_.insert(n.id);
                }
            }
        }
        admin_notices_.erase(
            std::remove_if(admin_notices_.begin(), admin_notices_.end(), [&](const AdminNoticeEntry& n) {
                return is_notice_dismissed(dismissed_notice_ids_, n);
            }),
            admin_notices_.end());
    }
    save_profile_state_best_effort();
}

bool DesktopController::refresh_series_now(std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }
    std::vector<SeriesEntry> fetched;
    if (!client.fetch_series(fetched, out_error, user_id)) {
        return false;
    }
    std::lock_guard lock(state_mu_);
    series_list_ = std::move(fetched);
    return true;
}

std::vector<SeriesEntry> DesktopController::series_list() const {
    std::lock_guard lock(state_mu_);
    return series_list_;
}

bool DesktopController::create_series(
    const std::string& title,
    const std::string& description,
    const std::filesystem::path& cover_art_path,
    const std::string& media_type,
    SeriesEntry& out_series,
    std::string& out_error) {
    std::string cover_b64;
    if (!cover_art_path.empty()) {
        if (!encode_image_file_to_thumbnail_b64(cover_art_path, cover_b64, out_error)) {
            return false;
        }
    }

    ControlPlaneClient client;
    std::string creator_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        creator_id = config_.user_id;
    }

    CreateSeriesApiResponse resp{};
    if (!client.create_series(
            CreateSeriesApiRequest{
                .creator_id = creator_id,
                .title = title,
                .description = description,
                .cover_url = cover_b64,
                .media_type = media_type,
            },
            resp,
            out_error)) {
        return false;
    }
    out_series = resp.series;
    std::string err_ignored;
    (void)refresh_series_now(err_ignored);
    return true;
}

bool DesktopController::set_series_follow(
    const std::string& series_id,
    bool follow,
    std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }

    SeriesFollowApiResponse resp{};
    if (!client.set_series_follow(series_id, user_id, follow, resp, out_error)) {
        return false;
    }
    {
        std::lock_guard lock(state_mu_);
        for (auto& s : series_list_) {
            if (s.id == series_id) {
                s.is_following = resp.is_following;
                s.follower_count = resp.follower_count;
                break;
            }
        }
    }
    return true;
}

bool DesktopController::refresh_notifications_now(std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }
    if (user_id.empty()) {
        return true;
    }
    NotificationsListApiResponse resp{};
    if (!client.fetch_notifications(user_id, resp, out_error, false)) {
        return false;
    }
    std::lock_guard lock(state_mu_);
    drop_notifications_ = std::move(resp);
    return true;
}

NotificationsListApiResponse DesktopController::drop_notifications() const {
    std::lock_guard lock(state_mu_);
    return drop_notifications_;
}

bool DesktopController::mark_notifications_read(const std::string& notification_id, std::string& out_error) {
    ControlPlaneClient client;
    std::string user_id;
    {
        std::lock_guard lock(state_mu_);
        client = api_client_;
        user_id = config_.user_id;
    }
    MarkNotificationsReadApiResponse resp{};
    if (!client.mark_notifications_read(user_id, notification_id, resp, out_error)) {
        return false;
    }
    {
        std::lock_guard lock(state_mu_);
        drop_notifications_.unread_count = resp.unread_count;
        for (auto& n : drop_notifications_.notifications) {
            if (notification_id.empty() || n.id == notification_id) {
                n.is_read = true;
            }
        }
    }
    return true;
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
    std::filesystem::path dl_dir;
    std::filesystem::path legacy_lib_dir;
    std::unordered_map<std::string, PackMetaCacheEntry> meta_lookup;
    std::unordered_set<std::string> archived_pack_ids;
    std::vector<MountedPackView> mounted_copy;
    {
        std::lock_guard lock(state_mu_);
        dl_dir = config_.download_dir;
        legacy_lib_dir = config_.storage_dir / "library";
        meta_lookup = pack_meta_cache_;
        mounted_copy = mounted_packs_;
        for (const auto& ap : archived_library_packs_) {
            if (!ap.pack_id.empty()) {
                archived_pack_ids.insert(ap.pack_id);
            }
        }
        for (const auto& mp : mounted_packs_) {
            if (!mp.pack_id.empty()) {
                auto& m = meta_lookup[mp.pack_id];
                if (m.title.empty() && !mp.title.empty()) {
                    m.title = mp.title;
                }
                if (m.artist.empty()) {
                    m.artist = !mp.artist.empty() ? mp.artist : config_.user_handle;
                }
            }
        }
        for (const auto& tr : library_tracks_) {
            if (!tr.pack_id.empty() && (!tr.pack_title.empty() || !tr.artist.empty())) {
                auto& m = meta_lookup[tr.pack_id];
                if (m.title.empty()) {
                    m.title = tr.pack_title;
                }
                if (m.artist.empty()) {
                    m.artist = tr.artist;
                }
            }
        }
        for (const auto& st : online_stores_) {
            for (const auto& pk : st.packs) {
                auto& m = meta_lookup[pk.pack_id];
                if (m.title.empty() && !pk.title.empty()) {
                    m.title = pk.title;
                }
                if (m.artist.empty()) {
                    m.artist = !pk.artist.empty() ? pk.artist : st.store_name;
                }
            }
        }
        for (const auto& inv : buyer_invoices_.invoices) {
            if (!inv.pack_id.empty() && !inv.pack_title.empty()) {
                auto& m = meta_lookup[inv.pack_id];
                if (m.title.empty()) {
                    m.title = inv.pack_title;
                }
            }
        }
    }

    std::vector<std::filesystem::path> roots;
    if (!dl_dir.empty()) {
        roots.push_back(dl_dir);
    }
    if (!legacy_lib_dir.empty() && legacy_lib_dir != dl_dir) {
        roots.push_back(legacy_lib_dir);
    }

    std::vector<LibraryTrack> found;
    std::unordered_set<std::string> seen_paths;
    std::error_code ec;

    for (const auto& root : roots) {
        if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
            continue;
        }
        for (auto it = std::filesystem::recursive_directory_iterator(root, ec);
             !ec && it != std::filesystem::recursive_directory_iterator();
             it.increment(ec)) {
            if (it->is_directory(ec)) {
                const std::string dir_name = it->path().filename().string();
                if (dir_name == ".part") {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (!it->is_regular_file(ec) || !is_supported_media_file(it->path())) {
                continue;
            }
            const std::string norm_full = it->path().lexically_normal().string();
            if (!seen_paths.insert(norm_full).second) {
                continue;
            }

            std::error_code rel_ec;
            const auto rel = std::filesystem::relative(it->path(), root, rel_ec);
            std::string pack_id;
            std::string rel_track_path;
            if (!rel_ec && !rel.empty()) {
                auto seg_it = rel.begin();
                if (seg_it != rel.end()) {
                    pack_id = seg_it->string();
                    ++seg_it;
                    std::filesystem::path rest;
                    for (; seg_it != rel.end(); ++seg_it) {
                        rest /= *seg_it;
                    }
                    rel_track_path = rest.empty()
                        ? it->path().filename().generic_string()
                        : rest.generic_string();
                }
            }
            if (pack_id.empty()) {
                pack_id = it->path().parent_path().filename().string();
            }
            if (archived_pack_ids.contains(pack_id)) {
                continue;
            }
            if (rel_track_path.empty()) {
                rel_track_path = it->path().filename().generic_string();
            }

            const auto sz = it->file_size(ec);
            std::string p_title;
            std::string p_artist;
            if (const auto mit = meta_lookup.find(pack_id); mit != meta_lookup.end()) {
                p_title = mit->second.title;
                p_artist = mit->second.artist;
            }

            found.push_back(LibraryTrack{
                .pack_id = std::move(pack_id),
                .file_name = it->path().filename().string(),
                .relative_path = std::move(rel_track_path),
                .pack_title = std::move(p_title),
                .artist = std::move(p_artist),
                .full_path = it->path(),
                .size_bytes = ec ? 0ULL : sz,
                .is_video = is_video_extension(it->path()),
            });
        }
    }

    for (const auto& mp : mounted_copy) {
        if (mp.pack_id.empty() || mp.folder_path.empty() || archived_pack_ids.contains(mp.pack_id)) {
            continue;
        }
        const std::string p_title = !mp.title.empty() ? mp.title : mp.pack_id;
        const std::string p_artist = !mp.artist.empty() ? mp.artist : std::string("You");
        const bool is_single_file = std::filesystem::is_regular_file(mp.folder_path, ec);
        for (const auto& mf : mp.media_files) {
            const std::filesystem::path full_p = is_single_file
                ? mp.folder_path
                : (mp.folder_path / mf.relative_path);
            if (!std::filesystem::exists(full_p, ec) || !std::filesystem::is_regular_file(full_p, ec)) {
                continue;
            }
            const std::string norm_full = full_p.lexically_normal().string();
            if (!seen_paths.insert(norm_full).second) {
                continue;
            }
            std::uint64_t fsize = mf.size_bytes;
            if (fsize == 0ULL) {
                const auto measured = std::filesystem::file_size(full_p, ec);
                fsize = ec ? 0ULL : measured;
            }
            found.push_back(LibraryTrack{
                .pack_id = mp.pack_id,
                .file_name = full_p.filename().string(),
                .relative_path = mf.relative_path.empty() ? full_p.filename().generic_string() : mf.relative_path,
                .pack_title = p_title,
                .artist = p_artist,
                .full_path = full_p,
                .size_bytes = fsize,
                .is_video = is_video_extension(full_p),
            });
        }
    }

    std::sort(found.begin(), found.end(), [](const LibraryTrack& a, const LibraryTrack& b) {
        if (a.pack_id != b.pack_id) {
            return a.pack_id < b.pack_id;
        }
        return natural_less(
            a.relative_path.empty() ? a.file_name : a.relative_path,
            b.relative_path.empty() ? b.file_name : b.relative_path);
    });

    std::lock_guard lock(state_mu_);
    library_tracks_ = std::move(found);
}

std::vector<LibraryTrack> DesktopController::library_tracks() const {
    std::lock_guard lock(state_mu_);
    return library_tracks_;
}

EqualizerSettings DesktopController::equalizer_settings() const {
    std::lock_guard lock(state_mu_);
    return eq_settings_;
}

void DesktopController::set_equalizer_settings(const EqualizerSettings& settings, bool persist) {
    const EqualizerSettings clamped = clamp_eq_settings(settings);
    {
        std::lock_guard lock(state_mu_);
        eq_settings_ = clamped;
    }
    audio_player_.set_equalizer_settings(clamped);
    if (persist) {
        save_profile_state_best_effort();
    }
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
    save_profile_state_best_effort();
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

WatermarkCheckResult DesktopController::verify_watermark(const std::filesystem::path& media_path) const {
    WatermarkCheckResult out{};
    out.checked = true;
    out.file_path = media_path.string();

    if (media_path.empty()) {
        out.verified = false;
        out.detail = "No media file selected";
        return out;
    }

    std::error_code ec;
    if (!std::filesystem::exists(media_path, ec) || !std::filesystem::is_regular_file(media_path, ec)) {
        out.verified = false;
        out.detail = "Media file does not exist";
        return out;
    }

    const std::string ext = lowercase_ext(media_path);
    const bool is_video = is_video_extension(media_path);

    char receipt_buf[64]{};
    const int rc = core_verify_watermark(out.file_path.c_str(), receipt_buf, sizeof(receipt_buf));
    if (rc == 0) {
        out.verified = true;
        out.receipt_id = receipt_buf;
        if (ext == ".wav") {
            out.detail = "Verified 128-bit ReceiptID watermark (Audio PCM DSP)";
        } else if (is_video) {
            out.detail = "Verified 128-bit ReceiptID watermark (Video Container Fingerprint)";
        } else {
            out.detail = "Verified 128-bit ReceiptID watermark (Audio Provenance Fingerprint)";
        }
        return out;
    }

    // Fallback: inspect container/stream metadata & decoded audio track PCM via FFmpeg.
    std::string ff_receipt;
    std::string ff_method;
    std::string ff_err;
    if (verify_media_watermark_with_ffmpeg(media_path, ff_receipt, ff_method, ff_err)) {
        out.verified = true;
        out.receipt_id = ff_receipt;
        out.detail = "Verified 128-bit ReceiptID watermark (" + ff_method + ")";
        return out;
    }

    out.verified = false;
    out.detail = is_supported_media_file(media_path)
        ? "Unverified / No Watermark found in media file"
        : ("Unsupported or unverified media file (" + ext + ")");
    return out;
}

std::string DesktopController::last_status_banner() const {
    std::lock_guard lock(state_mu_);
    return last_status_banner_;
}

std::string DesktopController::last_store_event_json() const {
    std::lock_guard lock(state_mu_);
    return last_store_event_json_;
}

std::vector<std::string> DesktopController::take_store_events_since(std::uint64_t& in_out_seq) const {
    std::vector<std::string> out;
    std::lock_guard lock(state_mu_);
    for (const auto& [seq, payload] : store_events_) {
        if (seq > in_out_seq) {
            out.push_back(payload);
            in_out_seq = seq;
        }
    }
    return out;
}

void DesktopController::reset_identity() {
    disconnect();
    std::filesystem::path state_path;
    {
        std::lock_guard lock(state_mu_);
        state_path = config_.state_file_path;
        config_.user_id.clear();
        config_.user_handle.clear();
        store_icon_b64_.clear();
        store_icon_path_.clear();
        mounted_packs_.clear();
        online_stores_.clear();
        owned_packs_ = BuyerOwnedApiResponse{};
        archived_library_packs_.clear();
        store_events_.clear();
        last_store_event_json_.clear();
    }
    if (!state_path.empty()) {
        std::error_code ec;
        std::filesystem::remove(state_path, ec);
    }
}

void DesktopController::set_status_banner(std::string msg) {
    std::lock_guard lock(state_mu_);
    last_status_banner_ = std::move(msg);
}

void DesktopController::poller_loop() {
    std::uint32_t tick = 0;
    while (running_.load(std::memory_order_acquire)) {
        if ((tick % 2U) == 0U) {
            CoreNode* node = nullptr;
            {
                std::lock_guard lock(state_mu_);
                node = core_node_;
            }
            if (node) {
                (void)core_connect_presence(node);
            }
        }
        std::string err;
        (void)refresh_online_stores_now(err);
        const bool forced = force_refresh_ledger_.exchange(false, std::memory_order_acq_rel);
        if (forced || (tick % 2U) == 0U) {
            (void)refresh_wallet_balance_now(err);
            (void)refresh_owned_packs_now(err);
        }
        if (forced || (tick % 4U) == 0U) {
            (void)refresh_sales_and_invoices_now(err);
            (void)refresh_series_now(err);
            (void)refresh_notifications_now(err);
        }
        if (forced || (tick % 8U) == 0U) {
            (void)refresh_admin_messages_now(err);
        }
        ++tick;

        std::unique_lock lock(poller_mu_);
        poller_cv_.wait_for(lock, std::chrono::seconds{1}, [&]() {
            return !running_.load(std::memory_order_acquire) ||
                   force_refresh_ledger_.load(std::memory_order_acquire);
        });
    }
}

} // namespace desktop
