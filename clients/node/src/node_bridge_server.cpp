#include "node/node_bridge_server.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http/field.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <boost/beast/websocket/rfc6455.hpp>
#include <boost/beast/websocket/stream.hpp>
#include <glaze/json.hpp>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#endif

namespace node_bridge {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

namespace detail {

// JSON DTOs (external linkage required by Glaze reflection on MSVC)
struct ErrorDto {
    bool ok{false};
    std::string error;
    std::string reason;
    std::string detail;
};

struct MountedPackDto {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type;
    std::int64_t price_cents{0};
    std::string folder_path;
    std::string trailer_pack_id;
    std::string description;
    std::string preview_track_rel_path;
    std::string cover_art_b64;
    std::vector<std::string> tags;
    std::string series_id;
    std::int32_t episode_number{0};
    std::uint32_t file_count{1};
    std::vector<desktop::PackMediaFile> media_files;
};

struct NodeStatusDto {
    bool ok{true};
    bool configured{false};
    std::string peer_id;
    std::string user_id;
    std::string user_handle;
    std::string server_url;
    std::string download_dir;
    bool store_open{false};
    bool server_connected{false};
    std::uint32_t active_connections{0};
    bool relay_enabled{false};
    std::uint32_t relay_max_upload_kbps{2000};
    std::uint32_t relay_max_cache_gb{5};
    std::size_t relay_cached_blobs{0};
    std::uint64_t relay_cached_bytes{0};
    std::size_t mounted_packs_count{0};
    std::vector<MountedPackDto> mounted_packs;
    desktop::PullProgressState pull_progress{};
    desktop::MountProgressState mount_progress{};
};

struct ConfigureRequestDto {
    std::string server_url;
    std::string user_id;
    std::string user_handle;
    std::string download_dir;
    std::string storage_dir;
    std::string store_icon_b64;
};

struct StoreOpenRequestDto {
    std::string store_icon_b64;
};

struct MountPackRequestDto {
    std::string pack_id;
    std::string folder_path;
    std::string title;
    std::string artist;
    std::int64_t price_cents{1000};
    std::string description;
    std::string media_type{"MUSIC"};
    std::string trailer_file_path;
    std::string cover_art_path;
    std::string cover_art_b64;
    std::vector<std::string> tags;
    std::string preview_track_rel_path;
    std::string series_id;
    std::int32_t episode_number{0};
};

struct MountPackResponseDto {
    bool ok{true};
    MountedPackDto mounted_pack{};
    std::size_t mounted_packs_count{0};
};

struct UpdatePackRequestDto {
    std::string pack_id;
    std::optional<std::string> title;
    std::optional<std::string> artist;
    std::optional<std::int64_t> price_cents;
    std::optional<std::string> description;
    std::optional<std::string> trailer_file_path;
    std::optional<std::string> cover_art_path;
    std::optional<std::string> cover_art_b64;
    std::optional<std::vector<std::string>> tags;
    std::optional<std::string> preview_track_rel_path;
    std::optional<std::string> series_id;
    std::optional<std::int32_t> episode_number;
};

struct DismissDownloadResponseDto {
    bool ok{true};
    std::string pack_id;
};

struct UnmountPackRequestDto {
    std::string pack_id;
};

struct UnmountPackResponseDto {
    bool ok{true};
    std::string pack_id;
    bool store_open{false};
    std::size_t mounted_packs_count{0};
    std::vector<MountedPackDto> mounted_packs;
};

struct LibraryDeleteRequestDto {
    std::string pack_id;
    bool remove_local_files{false};
};

struct LibraryDeleteResponseDto {
    bool ok{true};
    std::string pack_id;
    std::string status{"archived"};
};

struct DownloadRequestDto {
    std::string pack_id;
    std::string mode{"receipt"};
    std::string receipt_token_json;
    glz::raw_json receipt_token{};
    std::string seller_id;
    std::int64_t amount_cents{0};
    std::string pack_title;
    std::string download_dir;
};

struct DownloadResponseDto {
    bool ok{true};
    desktop::PullProgressState pull_progress{};
};

struct RelayToggleRequestDto {
    std::optional<bool> enabled;
    std::optional<std::uint32_t> max_upload_kbps;
    std::optional<std::uint32_t> max_cache_gb;
};

struct RelayToggleResponseDto {
    bool ok{true};
    bool relay_enabled{false};
    std::uint32_t max_upload_kbps{2000};
    std::uint32_t max_cache_gb{5};
    std::size_t cached_blobs{0};
    std::uint64_t cached_bytes{0};
};

struct WatermarkVerifyRequestDto {
    std::string file_path;
};

struct ShutdownResponseDto {
    bool ok{true};
    std::string status{"shutting_down"};
};

struct PullEventDto {
    std::string type{"pull_progress"};
    desktop::PullProgressState pull_progress{};
    std::uint32_t active_connections{0};
    bool store_open{false};
};

} // namespace detail

using namespace detail;

namespace {

std::string generate_hex_token(std::size_t num_bytes = 32U) {
    if (sodium_init() < 0) {
        return {};
    }
    std::vector<std::uint8_t> raw(num_bytes);
    randombytes_buf(raw.data(), raw.size());
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(num_bytes * 2U);
    for (const std::uint8_t b : raw) {
        out.push_back(kHex[(b >> 4U) & 0x0FU]);
        out.push_back(kHex[b & 0x0FU]);
    }
    return out;
}

bool constant_time_equals(std::string_view a, std::string_view b) noexcept {
    if (a.empty() || a.size() != b.size()) {
        return false;
    }
    return sodium_memcmp(a.data(), b.data(), a.size()) == 0;
}

std::string trim_copy(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

std::string extract_query_param(std::string_view target, std::string_view key) {
    const auto qpos = target.find('?');
    if (qpos == std::string_view::npos) {
        return {};
    }
    std::string_view query = target.substr(qpos + 1);
    while (!query.empty()) {
        const auto amp = query.find('&');
        const std::string_view pair = (amp == std::string_view::npos) ? query : query.substr(0, amp);
        const auto eq = pair.find('=');
        if (eq != std::string_view::npos && pair.substr(0, eq) == key) {
            return std::string(pair.substr(eq + 1));
        }
        if (amp == std::string_view::npos) {
            break;
        }
        query.remove_prefix(amp + 1);
    }
    return {};
}

std::string_view strip_query(std::string_view target) noexcept {
    const auto qpos = target.find('?');
    return (qpos == std::string_view::npos) ? target : target.substr(0, qpos);
}

bool is_request_authorized(const http::request<http::string_body>& req, std::string_view expected_token) {
    if (const auto it = req.find("X-Node-Token"); it != req.end()) {
        if (constant_time_equals(trim_copy(it->value()), expected_token)) {
            return true;
        }
    }
    if (const auto it = req.find(http::field::authorization); it != req.end()) {
        std::string auth = trim_copy(it->value());
        constexpr std::string_view kBearer = "Bearer ";
        if (auth.size() > kBearer.size() &&
            std::equal(kBearer.begin(), kBearer.end(), auth.begin(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) ==
                       std::tolower(static_cast<unsigned char>(b));
            })) {
            if (constant_time_equals(trim_copy(std::string_view(auth).substr(kBearer.size())), expected_token)) {
                return true;
            }
        }
    }
    const std::string qtok = extract_query_param(req.target(), "token");
    if (!qtok.empty() && constant_time_equals(qtok, expected_token)) {
        return true;
    }
    return false;
}

template <typename T>
std::string to_json(const T& obj) {
    std::string out;
    (void)glz::write_json(obj, out);
    return out;
}

http::response<http::string_body> make_json_response(
    http::status status,
    std::string body,
    unsigned version,
    bool keep_alive) {
    http::response<http::string_body> res{status, version};
    res.set(http::field::content_type, "application/json");
    res.set(http::field::cache_control, "no-store");
    res.keep_alive(keep_alive);
    res.body() = std::move(body);
    res.prepare_payload();
    return res;
}

http::response<http::string_body> make_node_error_response(
    const std::string& err,
    unsigned version,
    bool keep_alive) {
    if (err.find("session_invalidated") != std::string::npos) {
        return make_json_response(
            http::status::unauthorized,
            to_json(ErrorDto{
                .ok = false,
                .error = "session_invalidated",
                .reason = "user_not_found",
                .detail = err,
            }),
            version,
            keep_alive);
    }
    return make_json_response(
        http::status::bad_request,
        to_json(ErrorDto{.ok = false, .error = err}),
        version,
        keep_alive);
}

} // namespace

struct NodeBridgeServer::Impl {
    asio::io_context accept_ioc{1};
    tcp::acceptor acceptor{accept_ioc};
    asio::thread_pool workers{6};
    std::thread accept_thread;
    std::uint16_t bound_port{0};
};

NodeBridgeServer::NodeBridgeServer(NodeBridgeConfig config)
    : config_(std::move(config)),
      impl_(std::make_unique<Impl>()) {
    if (config_.auth_token.empty()) {
        config_.auth_token = generate_hex_token(32U);
    }
}

NodeBridgeServer::~NodeBridgeServer() {
    stop();
}

void NodeBridgeServer::set_shutdown_callback(std::function<void()> cb) {
    std::lock_guard lock(shutdown_cb_mu_);
    shutdown_cb_ = std::move(cb);
}

std::uint16_t NodeBridgeServer::bound_port() const noexcept {
    return impl_ ? impl_->bound_port : 0;
}

bool NodeBridgeServer::start(std::string& out_error) {
    if (running_.load(std::memory_order_acquire)) {
        return true;
    }

    if (sodium_init() < 0) {
        out_error = "sodium_init failed";
        return false;
    }

    if (!config_.initial_config.user_id.empty()) {
        std::string conn_err;
        if (!controller_.connect(config_.initial_config, conn_err)) {
            out_error = "Initial DesktopController connect failed: " + conn_err;
            return false;
        }
        configured_.store(true, std::memory_order_release);
    }

    auto try_bind_port = [&](std::uint16_t target_port, std::string& bind_err) -> bool {
        try {
            const auto addr = asio::ip::make_address("127.0.0.1");
            const tcp::endpoint ep{addr, target_port};

            impl_->acceptor.open(ep.protocol());
#ifdef _WIN32
            // On Windows, SO_REUSEADDR allows two processes to bind the same port simultaneously!
            // Enforce SO_EXCLUSIVEADDRUSE so a second local kaarbit-node instance gets WSAEADDRINUSE
            // and cleanly falls back to an ephemeral loopback port.
            const BOOL exclusive = TRUE;
            ::setsockopt(
                impl_->acceptor.native_handle(),
                SOL_SOCKET,
                SO_EXCLUSIVEADDRUSE,
                reinterpret_cast<const char*>(&exclusive),
                sizeof(exclusive));
#else
            impl_->acceptor.set_option(asio::socket_base::reuse_address(true));
#endif
            impl_->acceptor.bind(ep);
            impl_->acceptor.listen(asio::socket_base::max_listen_connections);
            impl_->bound_port = impl_->acceptor.local_endpoint().port();
            return true;
        } catch (const std::exception& ex) {
            boost::system::error_code ec;
            impl_->acceptor.close(ec);
            bind_err = std::string("Failed to bind 127.0.0.1:") + std::to_string(target_port) + ": " + ex.what();
            return false;
        }
    };

    std::string bind_err;
    if (!try_bind_port(config_.port, bind_err)) {
        if (config_.allow_ephemeral_fallback && config_.port != 0) {
            if (!try_bind_port(0, bind_err)) {
                out_error = bind_err;
                return false;
            }
        } else {
            out_error = bind_err;
            return false;
        }
    }

    running_.store(true, std::memory_order_release);
    impl_->accept_thread = std::thread([this]() {
        while (running_.load(std::memory_order_acquire)) {
            boost::system::error_code ec;
            tcp::socket sock(impl_->accept_ioc);
            impl_->acceptor.accept(sock, ec);
            if (ec) {
                if (!running_.load(std::memory_order_acquire)) {
                    break;
                }
                continue;
            }

            auto shared_sock = std::make_shared<tcp::socket>(std::move(sock));
            asio::post(impl_->workers, [this, shared_sock]() {
                beast::flat_buffer buffer;
                http::request<http::string_body> req;
                boost::system::error_code read_ec;
                http::read(*shared_sock, buffer, req, read_ec);
                if (read_ec) {
                    boost::system::error_code close_ec;
                    shared_sock->shutdown(tcp::socket::shutdown_both, close_ec);
                    shared_sock->close(close_ec);
                    return;
                }

                if (!is_request_authorized(req, config_.auth_token)) {
                    auto res = make_json_response(
                        http::status::unauthorized,
                        to_json(ErrorDto{.ok = false, .error = "unauthorized"}),
                        req.version(),
                        false);
                    boost::system::error_code write_ec;
                    http::write(*shared_sock, res, write_ec);
                    boost::system::error_code close_ec;
                    shared_sock->shutdown(tcp::socket::shutdown_both, close_ec);
                    shared_sock->close(close_ec);
                    return;
                }

                const std::string_view path = strip_query(req.target());
                if (path == "/node/events" && websocket::is_upgrade(req)) {
                    try {
                        websocket::stream<tcp::socket> ws(std::move(*shared_sock));
                        ws.accept(req);
                        ws.text(true);

                        std::string last_payload;
                        std::uint64_t last_store_seq = controller_.store_event_seq();
                        auto last_hb = std::chrono::steady_clock::now();
                        while (running_.load(std::memory_order_acquire)) {
                            const auto store_evs = controller_.take_store_events_since(last_store_seq);
                            bool ws_failed = false;
                            for (const auto& store_ev : store_evs) {
                                if (!store_ev.empty()) {
                                    boost::system::error_code ws_ec;
                                    ws.write(asio::buffer(store_ev), ws_ec);
                                    if (ws_ec) {
                                        ws_failed = true;
                                        break;
                                    }
                                }
                            }
                            if (ws_failed) {
                                break;
                            }
                            PullEventDto ev{
                                .type = "pull_progress",
                                .pull_progress = controller_.pull_progress(),
                                .active_connections = controller_.active_p2p_connections(),
                                .store_open = controller_.is_store_open(),
                            };
                            const std::string payload = to_json(ev);
                            const auto now = std::chrono::steady_clock::now();
                            if (payload != last_payload ||
                                (now - last_hb) >= std::chrono::seconds{2}) {
                                boost::system::error_code ws_ec;
                                ws.write(asio::buffer(payload), ws_ec);
                                if (ws_ec) {
                                    break;
                                }
                                last_payload = payload;
                                last_hb = now;
                            }
                            std::this_thread::sleep_for(std::chrono::milliseconds{100});
                        }
                        boost::system::error_code close_ec;
                        ws.close(websocket::close_code::normal, close_ec);
                    } catch (...) {
                    }
                    return;
                }

                const auto build_status_dto = [&]() -> NodeStatusDto {
                    const auto cfg = controller_.config();
                    const auto rs = controller_.relay_stats();
                    const auto mounted = controller_.mounted_packs();
                    NodeStatusDto dto;
                    dto.ok = true;
                    dto.configured = configured_.load(std::memory_order_acquire);
                    dto.peer_id = controller_.peer_id();
                    dto.user_id = cfg.user_id;
                    dto.user_handle = cfg.user_handle;
                    dto.server_url = cfg.server_http_url;
                    dto.download_dir = cfg.download_dir.string();
                    dto.store_open = controller_.is_store_open();
                    dto.server_connected = controller_.is_server_connected();
                    dto.active_connections = controller_.active_p2p_connections();
                    dto.relay_enabled = rs.enabled;
                    dto.relay_max_upload_kbps = rs.max_upload_kbps;
                    dto.relay_max_cache_gb = rs.max_cache_gb;
                    dto.relay_cached_blobs = rs.cached_blobs;
                    dto.relay_cached_bytes = rs.cached_bytes;
                    dto.mounted_packs_count = mounted.size();
                    dto.mounted_packs.reserve(mounted.size());
                    for (const auto& mp : mounted) {
                        dto.mounted_packs.push_back(MountedPackDto{
                            .pack_id = mp.pack_id,
                            .title = mp.title,
                            .artist = mp.artist,
                            .media_type = mp.media_type,
                            .price_cents = mp.price_cents,
                            .folder_path = mp.folder_path.string(),
                            .trailer_pack_id = mp.trailer_pack_id,
                            .description = mp.description,
                            .preview_track_rel_path = mp.preview_track_rel_path,
                            .cover_art_b64 = mp.cover_art_b64,
                            .tags = mp.tags,
                            .series_id = mp.series_id,
                            .episode_number = mp.episode_number,
                            .file_count = static_cast<std::uint32_t>(std::max<std::size_t>(mp.media_files.size(), 1U)),
                            .media_files = mp.media_files,
                        });
                    }
                    dto.pull_progress = controller_.pull_progress();
                    dto.mount_progress = controller_.mount_progress();
                    return dto;
                };

                http::response<http::string_body> res;
                if (req.method() == http::verb::get && path == "/node/status") {
                    res = make_json_response(
                        http::status::ok, to_json(build_status_dto()), req.version(), false);
                } else if (req.method() == http::verb::post && path == "/node/configure") {
                    ConfigureRequestDto body{};
                    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else if (body.user_id.empty()) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "user_id is required"}),
                            req.version(),
                            false);
                    } else {
                        std::lock_guard cfg_lock(config_mu_);
                        const auto cur = controller_.config();
                        const std::string target_server = body.server_url.empty()
                            ? (cur.server_http_url.empty() ? std::string("http://127.0.0.1:8080") : cur.server_http_url)
                            : body.server_url;
                        const bool already_same = configured_.load(std::memory_order_acquire) &&
                                                  cur.user_id == body.user_id &&
                                                  cur.server_http_url == target_server;
                        std::string err;
                        bool ok = true;
                        if (already_same) {
                            if (!body.download_dir.empty() &&
                                std::filesystem::path(body.download_dir) != cur.download_dir) {
                                ok = controller_.set_download_dir(std::filesystem::path(body.download_dir), err);
                            }
                            if (ok && !body.store_icon_b64.empty()) {
                                controller_.set_store_icon_b64(body.store_icon_b64);
                            } else if (ok && !body.user_handle.empty() && body.user_handle != cur.user_handle) {
                                controller_.set_store_icon_b64(controller_.store_icon_b64());
                            }
                        } else {
                            desktop::DesktopConfig dcfg = config_.initial_config;
                            dcfg.server_http_url = target_server;
                            dcfg.user_id = body.user_id;
                            dcfg.user_handle = body.user_handle.empty() ? std::string("Creator") : body.user_handle;
                            if (!body.storage_dir.empty()) {
                                dcfg.storage_dir = std::filesystem::path(body.storage_dir);
                            } else if (dcfg.storage_dir.empty()) {
                                dcfg.storage_dir = desktop::DesktopController::default_storage_dir() / ("node_" + body.user_id.substr(0, 8));
                            }
                            if (!body.download_dir.empty()) {
                                dcfg.download_dir = std::filesystem::path(body.download_dir);
                            } else if (dcfg.download_dir.empty()) {
                                dcfg.download_dir = dcfg.storage_dir / "downloads";
                            }
                            if (dcfg.state_file_path.empty()) {
                                dcfg.state_file_path = dcfg.storage_dir / "state.json";
                            }
                            ok = controller_.connect(dcfg, err);
                            if (ok) {
                                configured_.store(true, std::memory_order_release);
                                if (!body.store_icon_b64.empty()) {
                                    controller_.set_store_icon_b64(body.store_icon_b64);
                                }
                            }
                        }

                        if (!ok) {
                            res = make_json_response(
                                http::status::bad_request,
                                to_json(ErrorDto{.ok = false, .error = err}),
                                req.version(),
                                false);
                        } else {
                            res = make_json_response(
                                http::status::ok, to_json(build_status_dto()), req.version(), false);
                        }
                    }
                } else if (req.method() == http::verb::post && path == "/node/store/open") {
                    if (!req.body().empty()) {
                        StoreOpenRequestDto body{};
                        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body()) &&
                            !body.store_icon_b64.empty()) {
                            controller_.set_store_icon_b64(body.store_icon_b64);
                        }
                    }
                    std::string err;
                    if (!controller_.seller_set_store_open(true, err)) {
                        res = make_node_error_response(err, req.version(), false);
                    } else {
                        res = make_json_response(
                            http::status::ok, to_json(build_status_dto()), req.version(), false);
                    }
                } else if (req.method() == http::verb::post && path == "/node/store/close") {
                    std::string err;
                    if (!controller_.seller_set_store_open(false, err)) {
                        res = make_node_error_response(err, req.version(), false);
                    } else {
                        res = make_json_response(
                            http::status::ok, to_json(build_status_dto()), req.version(), false);
                    }
                } else if (req.method() == http::verb::post && path == "/node/packs/mount") {
                    MountPackRequestDto body{};
                    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else {
                        const std::string effective_pack_id = body.pack_id.empty()
                            ? desktop::DesktopController::generate_uuid_v4()
                            : body.pack_id;
                        desktop::SellerMountPackRequest mreq{
                            .pack_id = effective_pack_id,
                            .folder_path = std::filesystem::path(body.folder_path),
                            .title = body.title,
                            .artist = body.artist,
                            .price_cents = body.price_cents,
                            .description = body.description,
                            .media_type = body.media_type.empty() ? std::string("MUSIC") : body.media_type,
                            .trailer_pack_id = {},
                            .trailer_file_path = std::filesystem::path(body.trailer_file_path),
                            .cover_art_path = std::filesystem::path(body.cover_art_path),
                            .cover_art_b64 = body.cover_art_b64,
                            .tags = body.tags,
                            .preview_track_rel_path = body.preview_track_rel_path,
                            .series_id = body.series_id,
                            .episode_number = body.episode_number,
                        };
                        std::string err;
                        if (!controller_.seller_mount_pack(mreq, err)) {
                            res = make_node_error_response(err, req.version(), false);
                        } else {
                            const auto mounted = controller_.mounted_packs();
                            MountedPackDto mounted_dto{};
                            for (const auto& mp : mounted) {
                                if (mp.pack_id == effective_pack_id) {
                                    mounted_dto = MountedPackDto{
                                        .pack_id = mp.pack_id,
                                        .title = mp.title,
                                        .artist = mp.artist,
                                        .media_type = mp.media_type,
                                        .price_cents = mp.price_cents,
                                        .folder_path = mp.folder_path.string(),
                                        .trailer_pack_id = mp.trailer_pack_id,
                                        .description = mp.description,
                                        .preview_track_rel_path = mp.preview_track_rel_path,
                                        .cover_art_b64 = mp.cover_art_b64,
                                        .tags = mp.tags,
                                        .series_id = mp.series_id,
                                        .episode_number = mp.episode_number,
                                        .file_count = static_cast<std::uint32_t>(std::max<std::size_t>(mp.media_files.size(), 1U)),
                                        .media_files = mp.media_files,
                                    };
                                    break;
                                }
                            }
                            res = make_json_response(
                                http::status::ok,
                                to_json(MountPackResponseDto{
                                    .ok = true,
                                    .mounted_pack = std::move(mounted_dto),
                                    .mounted_packs_count = mounted.size(),
                                }),
                                req.version(),
                                false);
                        }
                    }
                } else if ((req.method() == http::verb::put && path.starts_with("/node/packs/") &&
                            path.size() > std::string_view("/node/packs/").size()) ||
                           (req.method() == http::verb::post && path == "/node/packs/update")) {
                    UpdatePackRequestDto body{};
                    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else {
                        std::string effective_pack_id = body.pack_id;
                        if (req.method() == http::verb::put) {
                            const std::string_view suffix = path.substr(std::string_view("/node/packs/").size());
                            if (!suffix.empty() && suffix.find('/') == std::string_view::npos) {
                                effective_pack_id = std::string(suffix);
                            }
                        }
                        desktop::SellerUpdatePackRequest ureq{
                            .pack_id = effective_pack_id,
                            .title = body.title,
                            .artist = body.artist,
                            .price_cents = body.price_cents,
                            .description = body.description,
                            .cover_art_path = body.cover_art_path.has_value()
                                ? std::optional<std::filesystem::path>(std::filesystem::path(*body.cover_art_path))
                                : std::nullopt,
                            .cover_art_b64 = body.cover_art_b64,
                            .tags = body.tags,
                            .preview_track_rel_path = body.preview_track_rel_path,
                            .trailer_file_path = body.trailer_file_path.has_value()
                                ? std::optional<std::filesystem::path>(std::filesystem::path(*body.trailer_file_path))
                                : std::nullopt,
                            .series_id = body.series_id,
                            .episode_number = body.episode_number,
                        };
                        std::string err;
                        if (!controller_.seller_update_pack(ureq, err)) {
                            res = make_node_error_response(err, req.version(), false);
                        } else {
                            const auto mounted = controller_.mounted_packs();
                            MountedPackDto mounted_dto{};
                            for (const auto& mp : mounted) {
                                if (mp.pack_id == effective_pack_id) {
                                    mounted_dto = MountedPackDto{
                                        .pack_id = mp.pack_id,
                                        .title = mp.title,
                                        .artist = mp.artist,
                                        .media_type = mp.media_type,
                                        .price_cents = mp.price_cents,
                                        .folder_path = mp.folder_path.string(),
                                        .trailer_pack_id = mp.trailer_pack_id,
                                        .description = mp.description,
                                        .preview_track_rel_path = mp.preview_track_rel_path,
                                        .cover_art_b64 = mp.cover_art_b64,
                                        .tags = mp.tags,
                                        .series_id = mp.series_id,
                                        .episode_number = mp.episode_number,
                                        .file_count = static_cast<std::uint32_t>(std::max<std::size_t>(mp.media_files.size(), 1U)),
                                        .media_files = mp.media_files,
                                    };
                                    break;
                                }
                            }
                            res = make_json_response(
                                http::status::ok,
                                to_json(MountPackResponseDto{
                                    .ok = true,
                                    .mounted_pack = std::move(mounted_dto),
                                    .mounted_packs_count = mounted.size(),
                                }),
                                req.version(),
                                false);
                        }
                    }
                } else if (req.method() == http::verb::post &&
                           (path == "/node/downloads/dismiss" ||
                            (path.starts_with("/node/downloads/") && path.ends_with("/dismiss")))) {
                    std::string pack_id;
                    if (path != "/node/downloads/dismiss") {
                        const auto rest = path.substr(std::string_view("/node/downloads/").size());
                        if (rest.size() > std::string_view("/dismiss").size()) {
                            pack_id = std::string(rest.substr(0, rest.size() - std::string_view("/dismiss").size()));
                        }
                    }
                    controller_.clear_pull_progress(pack_id);
                    res = make_json_response(
                        http::status::ok,
                        to_json(DismissDownloadResponseDto{
                            .ok = true,
                            .pack_id = std::move(pack_id),
                        }),
                        req.version(),
                        false);
                } else if (req.method() == http::verb::post && path == "/node/packs/unmount") {
                    UnmountPackRequestDto body{};
                    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else if (body.pack_id.empty()) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "pack_id is required"}),
                            req.version(),
                            false);
                    } else {
                        std::string err;
                        if (!controller_.seller_unmount_pack(body.pack_id, err)) {
                            res = make_node_error_response(err, req.version(), false);
                        } else {
                            const auto status_dto = build_status_dto();
                            res = make_json_response(
                                http::status::ok,
                                to_json(UnmountPackResponseDto{
                                    .ok = true,
                                    .pack_id = body.pack_id,
                                    .store_open = status_dto.store_open,
                                    .mounted_packs_count = status_dto.mounted_packs_count,
                                    .mounted_packs = status_dto.mounted_packs,
                                }),
                                req.version(),
                                false);
                        }
                    }
                } else if (req.method() == http::verb::post &&
                           (path == "/node/library/delete" ||
                            (path.starts_with("/node/library/") && path.ends_with("/delete")))) {
                    LibraryDeleteRequestDto body{};
                    if (!req.body().empty() &&
                        glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else {
                        std::string effective_pack_id = body.pack_id;
                        if (path != "/node/library/delete") {
                            const auto rest = path.substr(std::string_view("/node/library/").size());
                            if (rest.size() > std::string_view("/delete").size()) {
                                effective_pack_id = std::string(
                                    rest.substr(0, rest.size() - std::string_view("/delete").size()));
                            }
                        }
                        if (effective_pack_id.empty()) {
                            res = make_json_response(
                                http::status::bad_request,
                                to_json(ErrorDto{.ok = false, .error = "pack_id is required"}),
                                req.version(),
                                false);
                        } else {
                            std::string err;
                            if (!controller_.delete_library_pack(
                                    effective_pack_id, body.remove_local_files, err)) {
                                if (err.find("Unmount this pack") != std::string::npos) {
                                    res = make_json_response(
                                        http::status::conflict,
                                        to_json(ErrorDto{
                                            .ok = false,
                                            .error = "pack_mounted",
                                            .detail = err,
                                        }),
                                        req.version(),
                                        false);
                                } else {
                                    res = make_node_error_response(err, req.version(), false);
                                }
                            } else {
                                res = make_json_response(
                                    http::status::ok,
                                    to_json(LibraryDeleteResponseDto{
                                        .ok = true,
                                        .pack_id = std::move(effective_pack_id),
                                        .status = "archived",
                                    }),
                                    req.version(),
                                    false);
                            }
                        }
                    }
                } else if (req.method() == http::verb::post && path == "/node/packs/download") {
                    DownloadRequestDto body{};
                    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else if (body.pack_id.empty()) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "pack_id is required"}),
                            req.version(),
                            false);
                    } else {
                        std::string err;
                        bool ok = true;
                        if (!body.download_dir.empty()) {
                            const auto cur = controller_.config();
                            if (std::filesystem::path(body.download_dir) != cur.download_dir) {
                                ok = controller_.set_download_dir(std::filesystem::path(body.download_dir), err);
                            }
                        }

                        if (ok) {
                            std::string receipt_json = body.receipt_token_json;
                            if (receipt_json.empty() && !body.receipt_token.str.empty() &&
                                body.receipt_token.str != "null") {
                                receipt_json = body.receipt_token.str;
                            }

                            if (!receipt_json.empty()) {
                                ok = controller_.start_pull_with_receipt(
                                    body.pack_id, receipt_json, err, body.pack_title);
                            } else if (body.mode == "buy") {
                                ok = controller_.start_buy_and_pull(
                                    body.seller_id,
                                    body.pack_id,
                                    body.amount_cents,
                                    err,
                                    body.pack_title);
                            } else if (body.mode == "trailer") {
                                ok = controller_.start_trailer_pull(
                                    body.seller_id, body.pack_id, body.pack_title, err);
                            } else {
                                ok = controller_.start_redownload_and_pull(body.pack_id, err);
                            }
                        }

                        if (!ok) {
                            res = make_json_response(
                                http::status::bad_request,
                                to_json(ErrorDto{.ok = false, .error = err}),
                                req.version(),
                                false);
                        } else {
                            res = make_json_response(
                                http::status::ok,
                                to_json(DownloadResponseDto{
                                    .ok = true,
                                    .pull_progress = controller_.pull_progress(),
                                }),
                                req.version(),
                                false);
                        }
                    }
                } else if (req.method() == http::verb::post && path == "/node/relay/toggle") {
                    RelayToggleRequestDto body{};
                    if (!req.body().empty() &&
                        glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else {
                        const auto cur = controller_.relay_stats();
                        const bool next_enabled = body.enabled.value_or(!cur.enabled);
                        const std::uint32_t next_kbps = body.max_upload_kbps.value_or(
                            cur.max_upload_kbps > 0U ? cur.max_upload_kbps : 2000U);
                        const std::uint32_t next_cache_gb = body.max_cache_gb.value_or(
                            cur.max_cache_gb > 0U ? cur.max_cache_gb : 5U);
                        std::string err;
                        if (!controller_.configure_relay(next_enabled, next_kbps, next_cache_gb, err)) {
                            res = make_json_response(
                                http::status::bad_request,
                                to_json(ErrorDto{.ok = false, .error = err}),
                                req.version(),
                                false);
                        } else {
                            const auto updated = controller_.relay_stats();
                            res = make_json_response(
                                http::status::ok,
                                to_json(RelayToggleResponseDto{
                                    .ok = true,
                                    .relay_enabled = updated.enabled,
                                    .max_upload_kbps = updated.max_upload_kbps,
                                    .max_cache_gb = updated.max_cache_gb,
                                    .cached_blobs = updated.cached_blobs,
                                    .cached_bytes = updated.cached_bytes,
                                }),
                                req.version(),
                                false);
                        }
                    }
                } else if (req.method() == http::verb::post && path == "/node/watermark/verify") {
                    WatermarkVerifyRequestDto body{};
                    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body())) {
                        res = make_json_response(
                            http::status::bad_request,
                            to_json(ErrorDto{.ok = false, .error = "invalid_json"}),
                            req.version(),
                            false);
                    } else {
                        const auto result = controller_.verify_watermark(std::filesystem::path(body.file_path));
                        res = make_json_response(http::status::ok, to_json(result), req.version(), false);
                    }
                } else if (req.method() == http::verb::post && path == "/node/reset") {
                    std::lock_guard cfg_lock(config_mu_);
                    controller_.reset_identity();
                    configured_.store(false, std::memory_order_release);
                    res = make_json_response(
                        http::status::ok,
                        to_json(build_status_dto()),
                        req.version(),
                        false);
                } else if (req.method() == http::verb::post && path == "/node/shutdown") {
                    res = make_json_response(
                        http::status::ok, to_json(ShutdownResponseDto{}), req.version(), false);
                    boost::system::error_code write_ec;
                    http::write(*shared_sock, res, write_ec);
                    boost::system::error_code close_ec;
                    shared_sock->shutdown(tcp::socket::shutdown_both, close_ec);
                    shared_sock->close(close_ec);
                    std::function<void()> cb;
                    {
                        std::lock_guard lock(shutdown_cb_mu_);
                        cb = shutdown_cb_;
                    }
                    if (cb) {
                        cb();
                    }
                    return;
                } else {
                    res = make_json_response(
                        http::status::not_found,
                        to_json(ErrorDto{.ok = false, .error = "not_found"}),
                        req.version(),
                        false);
                }

                boost::system::error_code write_ec;
                http::write(*shared_sock, res, write_ec);
                boost::system::error_code close_ec;
                shared_sock->shutdown(tcp::socket::shutdown_both, close_ec);
                shared_sock->close(close_ec);
            });
        }
    });

    return true;
}

void NodeBridgeServer::stop() {
    const bool was_running = running_.exchange(false, std::memory_order_acq_rel);
    if (impl_) {
        boost::system::error_code ec;
        impl_->acceptor.close(ec);
        if (was_running && impl_->accept_thread.joinable()) {
            impl_->accept_thread.join();
        }
        impl_->workers.stop();
        impl_->workers.join();
    }
    controller_.disconnect();
    configured_.store(false, std::memory_order_release);
}

} // namespace node_bridge
