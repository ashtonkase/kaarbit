#include "p2p_session.hpp"

#include "chunk_store.hpp"
#include "pack_bundle.hpp"
#include "protocol.hpp"
#include "watermark.hpp"

#include <glaze/json.hpp>
#include <rtc/rtc.hpp>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace p2p::core {

namespace wire_detail {

struct ReceiptTokenJson {
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::int64_t issued_at_unix{0};
    std::string signature_hex;
    std::string public_key_hex;
};

struct WsOutboundRegister {
    std::string type{"register"};
    std::string peer_id;
    std::string role;
};

struct WsOutboundHeartbeat {
    std::string type{"heartbeat"};
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::string store_icon_b64;
};

struct WsOutboundStoreClose {
    std::string type{"store_close"};
    std::string store_id;
};

struct WsOutboundAnnouncePack {
    std::string type{"announce_pack"};
    std::string pack_id;
    std::string peer_id;
    std::string seller_id;
    std::string store_id;
    std::string role;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::string preview_track_rel_path;
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
    std::vector<std::string> tags;
};

struct WsOutboundDownloadCompleted {
    std::string type{"download_completed"};
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::string file_name;
};

struct PackManifestJson {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::string store_name;
    std::string store_icon_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::string preview_track_rel_path;
    std::vector<std::string> tags;
};

struct WsOutboundUnannouncePack {
    std::string type{"unannounce_pack"};
    std::string pack_id;
    std::string peer_id;
    std::string seller_id;
    std::string store_id;
    std::string role;
};

struct WsOutboundPublishRelayKey {
    std::string type{"publish_relay_key"};
    std::string pack_id;
    std::string canonical_key_hex;
};

struct WsOutboundFindSeeder {
    std::string type{"find_seeder"};
    std::string pack_id;
    std::string seller_id;
};

struct WsOutboundRelayKeyReq {
    std::string type{"relay_key_req"};
    std::string pack_id;
    std::string receipt_id;
    ReceiptTokenJson receipt_token{};
};

struct WsOutboundSignal {
    std::string type;
    std::string target_peer_id;
    std::string sdp;
    std::string candidate;
    std::string sdp_mid;
    std::int32_t sdp_mline_index{0};
    std::string pack_id;
    std::string receipt_id;
};

struct WsInboundFrame {
    std::string type;
    std::string status;
    std::string error;
    std::string reason;
    std::string detail;
    std::string public_key_hex;
    std::string from_peer_id;
    std::string target_peer_id;
    std::string peer_id;
    std::string role;
    std::string sdp;
    std::string candidate;
    std::string sdp_mid;
    std::int32_t sdp_mline_index{0};
    std::string pack_id;
    std::string receipt_id;
    std::string canonical_key_hex;
};

} // namespace wire_detail

namespace {

using wire_detail::ReceiptTokenJson;
using wire_detail::WsInboundFrame;
using wire_detail::WsOutboundAnnouncePack;
using wire_detail::WsOutboundDownloadCompleted;
using wire_detail::WsOutboundFindSeeder;
using wire_detail::WsOutboundHeartbeat;
using wire_detail::WsOutboundPublishRelayKey;
using wire_detail::WsOutboundRegister;
using wire_detail::WsOutboundRelayKeyReq;
using wire_detail::WsOutboundSignal;
using wire_detail::WsOutboundStoreClose;
using wire_detail::WsOutboundUnannouncePack;

template <class T>
std::string to_json(const T& obj) {
    std::string out;
    (void)glz::write_json(obj, out);
    return out;
}

void write_le32(std::uint8_t* dst, std::uint32_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    dst[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    dst[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

void write_le64(std::uint8_t* dst, std::uint64_t v) noexcept {
    for (std::size_t i = 0; i < 8U; ++i) {
        dst[i] = static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFULL);
    }
}

std::uint32_t read_le32(const std::uint8_t* src) noexcept {
    return static_cast<std::uint32_t>(src[0]) |
           (static_cast<std::uint32_t>(src[1]) << 8U) |
           (static_cast<std::uint32_t>(src[2]) << 16U) |
           (static_cast<std::uint32_t>(src[3]) << 24U);
}

std::uint64_t read_le64(const std::uint8_t* src) noexcept {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < 8U; ++i) {
        v |= static_cast<std::uint64_t>(src[i]) << (i * 8U);
    }
    return v;
}

rtc::binary encode_packet(
    p2p::MsgType type,
    std::uint8_t flags,
    std::uint32_t chunk_index,
    std::span<const std::uint8_t> payload) {
    static_assert(sizeof(p2p::PacketHeader) == 10, "PacketHeader must be exactly 10 bytes");
    rtc::binary buf(sizeof(p2p::PacketHeader) + payload.size());
    auto* raw = reinterpret_cast<std::uint8_t*>(buf.data());
    raw[0] = static_cast<std::uint8_t>(type);
    raw[1] = flags;
    write_le32(raw + 2, chunk_index);
    write_le32(raw + 6, static_cast<std::uint32_t>(payload.size()));
    if (!payload.empty()) {
        std::memcpy(raw + sizeof(p2p::PacketHeader), payload.data(), payload.size());
    }
    return buf;
}

bool decode_packet(
    std::span<const std::uint8_t> raw,
    p2p::PacketHeader& out_hdr,
    std::span<const std::uint8_t>& out_payload) noexcept {
    if (raw.size() < sizeof(p2p::PacketHeader)) {
        return false;
    }
    out_hdr.msg_type = raw[0];
    out_hdr.flags = raw[1];
    out_hdr.chunk_index = read_le32(raw.data() + 2);
    out_hdr.payload_len = read_le32(raw.data() + 6);
    if (raw.size() != sizeof(p2p::PacketHeader) + static_cast<std::size_t>(out_hdr.payload_len)) {
        return false;
    }
    out_payload = raw.subspan(sizeof(p2p::PacketHeader), out_hdr.payload_len);
    return true;
}

std::vector<std::uint8_t> serialize_manifest(const ChunkManifest& m) {
    const std::size_t hashes_bytes = m.chunk_hashes.size() * kBlake3HashSize;
    const std::size_t total_len = 4U + m.file_name.size() + 8U + 4U + 4U + kBlake3HashSize + hashes_bytes;
    std::vector<std::uint8_t> out(total_len);
    std::size_t pos = 0;

    write_le32(out.data() + pos, static_cast<std::uint32_t>(m.file_name.size()));
    pos += 4U;
    if (!m.file_name.empty()) {
        std::memcpy(out.data() + pos, m.file_name.data(), m.file_name.size());
        pos += m.file_name.size();
    }
    write_le64(out.data() + pos, m.total_bytes);
    pos += 8U;
    write_le32(out.data() + pos, m.chunk_size);
    pos += 4U;
    write_le32(out.data() + pos, m.chunk_count);
    pos += 4U;
    std::memcpy(out.data() + pos, m.merkle_root.data(), kBlake3HashSize);
    pos += kBlake3HashSize;
    for (const auto& h : m.chunk_hashes) {
        std::memcpy(out.data() + pos, h.data(), kBlake3HashSize);
        pos += kBlake3HashSize;
    }
    return out;
}

bool deserialize_manifest(
    std::span<const std::uint8_t> payload,
    std::uint8_t flags,
    ChunkManifest& out_manifest) {
    if (payload.size() < 4U + 8U + 4U + 4U + kBlake3HashSize) {
        return false;
    }
    std::size_t pos = 0;
    const std::uint32_t name_len = read_le32(payload.data() + pos);
    pos += 4U;
    if (name_len == 0U || name_len > 1024U || pos + name_len + 8U + 4U + 4U + kBlake3HashSize > payload.size()) {
        return false;
    }

    ChunkManifest m{};
    m.file_name.assign(reinterpret_cast<const char*>(payload.data() + pos), name_len);
    pos += name_len;
    m.total_bytes = read_le64(payload.data() + pos);
    pos += 8U;
    m.chunk_size = read_le32(payload.data() + pos);
    pos += 4U;
    m.chunk_count = read_le32(payload.data() + pos);
    pos += 4U;
    m.flags = flags;
    std::memcpy(m.merkle_root.data(), payload.data() + pos, kBlake3HashSize);
    pos += kBlake3HashSize;

    const std::size_t expected_hashes_bytes = static_cast<std::size_t>(m.chunk_count) * kBlake3HashSize;
    if (payload.size() - pos != expected_hashes_bytes) {
        return false;
    }

    m.chunk_hashes.resize(m.chunk_count);
    for (std::uint32_t i = 0; i < m.chunk_count; ++i) {
        std::memcpy(m.chunk_hashes[i].data(), payload.data() + pos, kBlake3HashSize);
        pos += kBlake3HashSize;
    }

    if (!verify_manifest_consistency(m)) {
        return false;
    }

    out_manifest = std::move(m);
    return true;
}

std::string serialize_receipt_signing_message(const ReceiptTokenJson& tok) {
    std::string msg;
    msg.reserve(192U);
    msg.append("KAARBIT_RECEIPT_V1|");
    msg.append(tok.receipt_id);
    msg.push_back('|');
    msg.append(tok.buyer_id);
    msg.push_back('|');
    msg.append(tok.seller_id);
    msg.push_back('|');
    msg.append(tok.pack_id);
    msg.push_back('|');
    msg.append(std::to_string(tok.amount_cents));
    msg.push_back('|');
    msg.append(std::to_string(tok.issued_at_unix));
    return msg;
}

bool verify_receipt_token_offline(
    const ReceiptTokenJson& tok,
    const std::array<std::uint8_t, 32>& trusted_pubkey) noexcept {
    try {
        ensure_sodium_initialized();
        const auto sig_bytes = hex_to_bytes(tok.signature_hex);
        if (!sig_bytes || sig_bytes->size() != 64U) {
            return false;
        }
        if (!tok.public_key_hex.empty()) {
            const auto pk_bytes = hex_to_bytes(tok.public_key_hex);
            if (!pk_bytes || pk_bytes->size() != 32U) {
                return false;
            }
            if (sodium_memcmp(pk_bytes->data(), trusted_pubkey.data(), 32U) != 0) {
                return false;
            }
        }
        const std::string msg = serialize_receipt_signing_message(tok);
        return crypto_sign_ed25519_verify_detached(
                   sig_bytes->data(),
                   reinterpret_cast<const unsigned char*>(msg.data()),
                   static_cast<unsigned long long>(msg.size()),
                   trusted_pubkey.data()) == 0;
    } catch (...) {
        return false;
    }
}

void ensure_rtc_logger() {
    static std::once_flag once;
    std::call_once(once, []() {
        rtc::InitLogger(rtc::LogLevel::Error);
    });
}

rtc::Configuration make_rtc_config() {
    rtc::Configuration cfg{};
    cfg.maxMessageSize = 1024U * 1024U; // 1 MiB for 64 KiB chunks + large manifests
    return cfg;
}

std::string generate_random_peer_id() {
    ensure_sodium_initialized();
    std::array<std::uint8_t, 16> raw{};
    randombytes_buf(raw.data(), raw.size());
    raw[6] = static_cast<std::uint8_t>((raw[6] & 0x0FU) | 0x40U);
    raw[8] = static_cast<std::uint8_t>((raw[8] & 0x3FU) | 0x80U);
    return format_uuid_128(raw);
}

bool is_supported_media_extension(std::string_view ext_lower) noexcept {
    static constexpr std::array<std::string_view, 15> kSupported = {
        ".wav", ".flac", ".mp3", ".ogg", ".aac", ".m4a",
        ".aiff", ".aif", ".opus", ".mp4", ".mov", ".mkv", ".webm", ".avi", ".m4v",
    };
    for (const auto candidate : kSupported) {
        if (ext_lower == candidate) {
            return true;
        }
    }
    return false;
}

std::string lowercase_extension(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

bool is_video_extension(std::string_view ext_lower) noexcept {
    return ext_lower == ".mp4" || ext_lower == ".mov" ||
           ext_lower == ".mkv" || ext_lower == ".webm" ||
           ext_lower == ".avi" || ext_lower == ".m4v";
}

bool scan_media_files_in_path(
    const std::filesystem::path& input_path,
    std::vector<std::filesystem::path>& out_media_files,
    std::vector<std::string>& out_rel_paths,
    std::filesystem::path& out_primary_path,
    std::string& out_file_name,
    std::string_view preferred_media_type = "MUSIC") {
    out_media_files.clear();
    out_rel_paths.clear();
    std::error_code ec;
    if (!std::filesystem::exists(input_path, ec)) {
        return false;
    }
    if (std::filesystem::is_regular_file(input_path, ec)) {
        out_media_files.push_back(input_path);
        out_rel_paths.push_back(input_path.filename().generic_string());
        out_primary_path = input_path;
        out_file_name = input_path.filename().string();
        return true;
    }
    if (!std::filesystem::is_directory(input_path, ec)) {
        return false;
    }

    struct ScannedItem {
        std::filesystem::path full_path;
        std::string rel_path;
    };
    std::vector<ScannedItem> items;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(input_path, ec)) {
        if (ec || !entry.is_regular_file(ec)) {
            continue;
        }
        if (is_supported_media_extension(lowercase_extension(entry.path()))) {
            std::error_code rel_ec;
            const auto rel = std::filesystem::relative(entry.path(), input_path, rel_ec);
            std::string rel_str = rel_ec ? entry.path().filename().generic_string() : rel.generic_string();
            if (rel_str.empty()) {
                rel_str = entry.path().filename().generic_string();
            }
            items.push_back(ScannedItem{
                .full_path = entry.path(),
                .rel_path = std::move(rel_str),
            });
        }
    }
    if (items.empty()) {
        return false;
    }
    std::sort(items.begin(), items.end(), [](const ScannedItem& a, const ScannedItem& b) {
        return natural_less(a.rel_path, b.rel_path);
    });

    out_media_files.reserve(items.size());
    out_rel_paths.reserve(items.size());
    for (auto& item : items) {
        out_media_files.push_back(std::move(item.full_path));
        out_rel_paths.push_back(std::move(item.rel_path));
    }

    // Prefer a video file when media_type == "MOVIE", otherwise prefer .wav.
    out_primary_path = out_media_files.front();
    if (preferred_media_type == "MOVIE") {
        for (const auto& candidate : out_media_files) {
            if (is_video_extension(lowercase_extension(candidate))) {
                out_primary_path = candidate;
                break;
            }
        }
    } else {
        for (const auto& candidate : out_media_files) {
            if (lowercase_extension(candidate) == ".wav") {
                out_primary_path = candidate;
                break;
            }
        }
    }
    out_file_name = out_primary_path.filename().string();
    return true;
}

void send_error_abort(const std::shared_ptr<rtc::DataChannel>& dc, std::uint32_t code, std::string_view detail) {
    if (!dc || !dc->isOpen()) {
        return;
    }
    const auto payload = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(detail.data()), detail.size());
    try {
        (void)dc->send(encode_packet(p2p::MsgType::ERROR_ABORT, p2p::FLAG_NONE, code, payload));
    } catch (...) {
    }
}

} // namespace

struct QueuedCandidate {
    std::string candidate;
    std::string mid;
};

struct InboundPeerSession : public std::enable_shared_from_this<InboundPeerSession> {
    std::weak_ptr<NodeEngine> engine;
    std::string remote_peer_id;
    std::string pack_id;
    std::string receipt_id;

    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::DataChannel> dc;

    std::mutex mu;
    std::condition_variable cv;
    bool remote_desc_set{false};
    std::vector<QueuedCandidate> pending_candidates;
    std::deque<std::vector<std::uint8_t>> rx_queue;
    std::atomic<bool> stop{false};
    std::thread worker;

    void start_worker() {
        auto self = shared_from_this();
        worker = std::thread([self]() {
            self->run_worker();
        });
    }

    void add_remote_ice(const std::string& cand, const std::string& mid) {
        std::shared_ptr<rtc::PeerConnection> pc_local;
        {
            std::lock_guard lock(mu);
            if (stop.load(std::memory_order_acquire)) {
                return;
            }
            if (!remote_desc_set) {
                pending_candidates.push_back(QueuedCandidate{cand, mid});
                return;
            }
            pc_local = pc;
        }
        if (pc_local) {
            try {
                pc_local->addRemoteCandidate(rtc::Candidate(cand, mid));
            } catch (...) {
            }
        }
    }

    void close_and_join() {
        stop.store(true, std::memory_order_release);
        std::shared_ptr<rtc::DataChannel> dc_local;
        std::shared_ptr<rtc::PeerConnection> pc_local;
        {
            std::lock_guard lock(mu);
            dc_local = dc;
            pc_local = pc;
        }
        cv.notify_all();

        if (dc_local) {
            try {
                dc_local->resetCallbacks();
                dc_local->close();
            } catch (...) {
            }
        }
        if (pc_local) {
            try {
                pc_local->resetCallbacks();
                pc_local->close();
            } catch (...) {
            }
        }
        if (worker.joinable()) {
            worker.join();
        }
    }

    void run_worker() {
        ChunkManifest active_manifest{};
        std::filesystem::path serving_file_path;
        bool manifest_ready = false;
        bool serving_as_relay = false;
        std::uint32_t relay_max_kbps = 0;

        while (!stop.load(std::memory_order_acquire)) {
            std::vector<std::uint8_t> raw_msg;
            std::shared_ptr<rtc::DataChannel> dc_local;
            {
                std::unique_lock lock(mu);
                cv.wait(lock, [&]() {
                    return stop.load(std::memory_order_acquire) || !rx_queue.empty();
                });
                if (stop.load(std::memory_order_acquire)) {
                    break;
                }
                raw_msg = std::move(rx_queue.front());
                rx_queue.pop_front();
                dc_local = dc;
            }

            p2p::PacketHeader hdr{};
            std::span<const std::uint8_t> payload;
            if (!decode_packet(raw_msg, hdr, payload)) {
                send_error_abort(dc_local, 400U, "Malformed 10-byte PacketHeader");
                break;
            }

            const auto msg_type = static_cast<p2p::MsgType>(hdr.msg_type);
            if (msg_type == p2p::MsgType::HELLO_RECEIPT) {
                auto eng = engine.lock();
                if (!eng || eng->is_stopping()) {
                    break;
                }

                std::array<std::uint8_t, 32> trusted_pk{};
                if (!eng->lookup_trusted_pubkey(trusted_pk)) {
                    send_error_abort(dc_local, 503U, "Control plane Ed25519 public key unavailable");
                    break;
                }

                ReceiptTokenJson tok{};
                const std::string_view json_view(reinterpret_cast<const char*>(payload.data()), payload.size());
                const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(tok, json_view);
                if (parse_err || tok.pack_id.empty() || tok.receipt_id.empty()) {
                    send_error_abort(dc_local, 400U, "Malformed HELLO_RECEIPT JSON payload");
                    break;
                }

                if (!verify_receipt_token_offline(tok, trusted_pk)) {
                    send_error_abort(dc_local, 401U, "Offline Ed25519 ReceiptToken verification failed");
                    break;
                }

                const bool buyer_wants_canonical = (hdr.flags & p2p::FLAG_IS_RELAY_CANONICAL) != 0U;

                NodeEngine::MountedPack seller_pack{};
                NodeEngine::RelayCachedPack relay_pack{};
                std::string err;

                auto ids_match_ci_local = [](std::string_view a, std::string_view b) {
                    if (a.empty() || a.size() != b.size()) return false;
                    for (std::size_t i = 0; i < a.size(); ++i) {
                        if (std::tolower(static_cast<unsigned char>(a[i])) !=
                            std::tolower(static_cast<unsigned char>(b[i]))) {
                            return false;
                        }
                    }
                    return true;
                };
                if (eng->lookup_seller_pack(tok.pack_id, seller_pack) &&
                    ids_match_ci_local(tok.seller_id, eng->peer_id())) {
                    serving_as_relay = false;
                    relay_max_kbps = 0;

                    const bool is_multifile = seller_pack.media_files.size() > 1U;
                    const std::string manifest_file_name =
                        is_multifile ? (tok.pack_id + ".karbpack") : seller_pack.file_name;

                    if (buyer_wants_canonical) {
                        const auto enc_path =
                            eng->storage_dir() / "seller_canonical" / (tok.pack_id + ".canonical.enc");
                        std::error_code ec;
                        {
                            std::lock_guard prep_lock(eng->canonical_prep_mutex());
                            if (!std::filesystem::exists(enc_path, ec)) {
                                std::filesystem::path plain_source = seller_pack.source_wav_path;
                                std::filesystem::path temp_bundle;
                                if (is_multifile) {
                                    temp_bundle = enc_path.string() + "." + tok.receipt_id + ".bundle.tmp";
                                    std::vector<BundleInputEntry> entries;
                                    entries.reserve(seller_pack.media_files.size());
                                    for (std::size_t idx = 0; idx < seller_pack.media_files.size(); ++idx) {
                                        const std::string rel = (idx < seller_pack.media_rel_paths.size() &&
                                                                 !seller_pack.media_rel_paths[idx].empty())
                                            ? seller_pack.media_rel_paths[idx]
                                            : seller_pack.media_files[idx].filename().generic_string();
                                        entries.push_back(BundleInputEntry{
                                            .source_path = seller_pack.media_files[idx],
                                            .relative_path = rel,
                                        });
                                    }
                                    if (!pack_files_to_bundle(entries, temp_bundle, err)) {
                                        std::filesystem::remove(temp_bundle, ec);
                                        send_error_abort(dc_local, 500U, "Multi-file bundle failed: " + err);
                                        break;
                                    }
                                    plain_source = temp_bundle;
                                }

                                const auto tmp_path = enc_path.string() + "." + tok.receipt_id + ".tmp";
                                const bool enc_ok = encrypt_canonical_blob(
                                    plain_source,
                                    tmp_path,
                                    tok.pack_id,
                                    seller_pack.canonical_key,
                                    err);
                                if (!temp_bundle.empty()) {
                                    std::filesystem::remove(temp_bundle, ec);
                                }
                                if (!enc_ok) {
                                    std::filesystem::remove(tmp_path, ec);
                                    send_error_abort(dc_local, 500U, "Canonical encryption failed: " + err);
                                    break;
                                }
                                std::filesystem::rename(tmp_path, enc_path, ec);
                                if (ec) {
                                    std::filesystem::copy_file(
                                        tmp_path, enc_path, std::filesystem::copy_options::overwrite_existing, ec);
                                    std::filesystem::remove(tmp_path, ec);
                                }
                            }
                        }
                        serving_file_path = enc_path;
                        if (!build_manifest_from_file(
                                serving_file_path,
                                manifest_file_name,
                                p2p::FLAG_IS_RELAY_CANONICAL,
                                active_manifest,
                                err)) {
                            send_error_abort(dc_local, 500U, "Manifest build failed: " + err);
                            break;
                        }
                    } else if (is_multifile) {
                        const auto wm_bundle_path =
                            eng->storage_dir() / "seller_watermarked" / (tok.pack_id + "_" + tok.receipt_id + ".karbpack");
                        std::error_code ec;
                        if (!std::filesystem::exists(wm_bundle_path, ec)) {
                            const auto tmp_dir =
                                eng->storage_dir() / "seller_watermarked" / ("tmp_" + tok.pack_id + "_" + tok.receipt_id + "_" + remote_peer_id);
                            std::filesystem::create_directories(tmp_dir, ec);
                            std::vector<std::filesystem::path> temp_wm_files;
                            std::vector<BundleInputEntry> entries;
                            entries.reserve(seller_pack.media_files.size());
                            bool prep_ok = true;
                            for (std::size_t idx = 0; idx < seller_pack.media_files.size(); ++idx) {
                                const auto& src = seller_pack.media_files[idx];
                                const std::string rel = (idx < seller_pack.media_rel_paths.size() &&
                                                         !seller_pack.media_rel_paths[idx].empty())
                                    ? seller_pack.media_rel_paths[idx]
                                    : src.filename().generic_string();
                                const std::string src_ext = lowercase_extension(src);
                                if (is_supported_watermark_media_extension(src)) {
                                    const auto wm_track = tmp_dir / (std::to_string(idx) + src_ext);
                                    if (!embed_media_watermark(src, wm_track, tok.receipt_id, err)) {
                                        prep_ok = false;
                                        break;
                                    }
                                    temp_wm_files.push_back(wm_track);
                                    entries.push_back(BundleInputEntry{
                                        .source_path = wm_track,
                                        .relative_path = rel,
                                    });
                                } else {
                                    entries.push_back(BundleInputEntry{
                                        .source_path = src,
                                        .relative_path = rel,
                                    });
                                }
                            }

                            const auto tmp_bundle = wm_bundle_path.string() + "." + remote_peer_id + ".tmp";
                            if (prep_ok) {
                                prep_ok = pack_files_to_bundle(entries, tmp_bundle, err);
                            }
                            std::filesystem::remove_all(tmp_dir, ec);
                            if (!prep_ok) {
                                std::filesystem::remove(tmp_bundle, ec);
                                send_error_abort(dc_local, 500U, "Multi-file watermark bundle failed: " + err);
                                break;
                            }
                            std::filesystem::rename(tmp_bundle, wm_bundle_path, ec);
                            if (ec) {
                                std::filesystem::copy_file(
                                    tmp_bundle, wm_bundle_path, std::filesystem::copy_options::overwrite_existing, ec);
                                std::filesystem::remove(tmp_bundle, ec);
                            }
                        }
                        serving_file_path = wm_bundle_path;
                        if (!build_manifest_from_file(
                                serving_file_path,
                                manifest_file_name,
                                p2p::FLAG_NONE,
                                active_manifest,
                                err)) {
                            send_error_abort(dc_local, 500U, "Manifest build failed: " + err);
                            break;
                        }
                    } else {
                        const std::string src_ext = lowercase_extension(seller_pack.source_wav_path);
                        if (is_supported_watermark_media_extension(seller_pack.source_wav_path)) {
                            // Direct Seller pull: deterministic watermark (DSP for WAV, authenticated container fingerprint for video/other audio).
                            const auto wm_path =
                                eng->storage_dir() / "seller_watermarked" / (tok.pack_id + "_" + tok.receipt_id + src_ext);
                            std::error_code ec;
                            if (!std::filesystem::exists(wm_path, ec)) {
                                const auto tmp_path = wm_path.string() + "." + remote_peer_id + ".tmp";
                                if (!embed_media_watermark(
                                        seller_pack.source_wav_path,
                                        tmp_path,
                                        tok.receipt_id,
                                        err)) {
                                    send_error_abort(dc_local, 500U, "Watermark embedding failed: " + err);
                                    break;
                                }
                                std::filesystem::rename(tmp_path, wm_path, ec);
                                if (ec) {
                                    std::filesystem::copy_file(
                                        tmp_path, wm_path, std::filesystem::copy_options::overwrite_existing, ec);
                                    std::filesystem::remove(tmp_path, ec);
                                }
                            }
                            serving_file_path = wm_path;
                        } else {
                            serving_file_path = seller_pack.source_wav_path;
                        }
                        if (!build_manifest_from_file(
                                serving_file_path,
                                manifest_file_name,
                                p2p::FLAG_NONE,
                                active_manifest,
                                err)) {
                            send_error_abort(dc_local, 500U, "Manifest build failed: " + err);
                            break;
                        }
                    }
                } else if (eng->lookup_relay_pack(tok.pack_id, relay_pack, relay_max_kbps)) {
                    // Opt-In Relay Mode: NEVER seed watermarked audio; ONLY seed encrypted canonical blob.
                    serving_as_relay = true;
                    serving_file_path = relay_pack.encrypted_path;
                    if (!build_manifest_from_file(
                            serving_file_path,
                            relay_pack.file_name,
                            p2p::FLAG_IS_RELAY_CANONICAL,
                            active_manifest,
                            err)) {
                        send_error_abort(dc_local, 500U, "Relay manifest build failed: " + err);
                        break;
                    }
                } else {
                    send_error_abort(dc_local, 404U, "Pack not mounted or store closed");
                    break;
                }

                manifest_ready = true;
                const auto manifest_bytes = serialize_manifest(active_manifest);
                if (dc_local && dc_local->isOpen() && !stop.load(std::memory_order_acquire)) {
                    try {
                        (void)dc_local->send(encode_packet(
                            p2p::MsgType::SESSION_MANIFEST,
                            active_manifest.flags,
                            0U,
                            manifest_bytes));
                    } catch (...) {
                        break;
                    }
                }
            } else if (msg_type == p2p::MsgType::CHUNK_REQ) {
                if (!manifest_ready) {
                    send_error_abort(dc_local, 400U, "CHUNK_REQ received before HELLO_RECEIPT");
                    break;
                }
                const std::size_t expected_bf_bytes = (static_cast<std::size_t>(active_manifest.chunk_count) + 7U) / 8U;
                if (payload.size() != expected_bf_bytes) {
                    send_error_abort(dc_local, 400U, "Invalid CHUNK_REQ bitfield length");
                    break;
                }

                std::vector<std::uint32_t> requested_indices;
                requested_indices.reserve(active_manifest.chunk_count);
                for (std::uint32_t idx = 0; idx < active_manifest.chunk_count; ++idx) {
                    if ((payload[idx / 8U] & static_cast<std::uint8_t>(1U << (idx % 8U))) != 0U) {
                        requested_indices.push_back(idx);
                    }
                }

                std::vector<std::uint8_t> chunk_bytes;
                std::string err;
                const auto stream_start = std::chrono::steady_clock::now();
                std::uint64_t bytes_sent_total = 0;

                for (std::size_t k = 0; k < requested_indices.size(); ++k) {
                    if (stop.load(std::memory_order_acquire) || !dc_local || !dc_local->isOpen()) {
                        break;
                    }

                    // SCTP backpressure: wait until bufferedAmount drops below high-water mark.
                    {
                        std::unique_lock lock(mu);
                        cv.wait_for(lock, std::chrono::milliseconds{50}, [&]() {
                            return stop.load(std::memory_order_acquire) ||
                                   !dc_local || !dc_local->isOpen() ||
                                   dc_local->bufferedAmount() <= (512U * 1024U);
                        });
                    }
                    if (stop.load(std::memory_order_acquire) || !dc_local || !dc_local->isOpen()) {
                        break;
                    }

                    const std::uint32_t chunk_idx = requested_indices[k];
                    if (!read_file_chunk(
                            serving_file_path,
                            chunk_idx,
                            active_manifest.total_bytes,
                            chunk_bytes,
                            err)) {
                        send_error_abort(dc_local, 500U, err);
                        stop.store(true, std::memory_order_release);
                        break;
                    }

                    std::uint8_t chunk_flags = active_manifest.flags;
                    if (k + 1U == requested_indices.size()) {
                        chunk_flags = static_cast<std::uint8_t>(chunk_flags | p2p::FLAG_LAST_CHUNK);
                    }

                    try {
                        (void)dc_local->send(encode_packet(
                            p2p::MsgType::CHUNK_DATA,
                            chunk_flags,
                            chunk_idx,
                            chunk_bytes));
                    } catch (...) {
                        break;
                    }

                    bytes_sent_total += chunk_bytes.size();

                    // Optional Relay upload bandwidth pacing.
                    if (serving_as_relay && relay_max_kbps > 0U) {
                        const double bytes_per_sec = static_cast<double>(relay_max_kbps) * 1000.0 / 8.0;
                        const auto expected_elapsed = std::chrono::duration<double>(
                            static_cast<double>(bytes_sent_total) / bytes_per_sec);
                        const auto target_tp =
                            stream_start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(expected_elapsed);
                        if (target_tp > std::chrono::steady_clock::now()) {
                            std::unique_lock lock(mu);
                            cv.wait_until(lock, target_tp, [&]() {
                                return stop.load(std::memory_order_acquire);
                            });
                        }
                    }
                }
            } else if (msg_type == p2p::MsgType::TRANSFER_ACK) {
                // Buyer confirmed verified BLAKE3 root; transfer complete.
                break;
            } else if (msg_type == p2p::MsgType::ERROR_ABORT) {
                break;
            }
        }

        // Release WebRTC/UDP/SCTP resources immediately on session completion.
        std::shared_ptr<rtc::DataChannel> dc_to_close;
        std::shared_ptr<rtc::PeerConnection> pc_to_close;
        {
            std::lock_guard lock(mu);
            dc_to_close = std::move(dc);
            pc_to_close = std::move(pc);
        }
        if (dc_to_close) {
            try {
                dc_to_close->resetCallbacks();
                dc_to_close->close();
            } catch (...) {
            }
        }
        if (pc_to_close) {
            try {
                pc_to_close->resetCallbacks();
                pc_to_close->close();
            } catch (...) {
            }
        }
    }
};

struct OutboundAttempt : public std::enable_shared_from_this<OutboundAttempt> {
    std::string target_peer_id;
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::DataChannel> dc;

    std::mutex mu;
    std::condition_variable cv;
    bool remote_desc_set{false};
    std::vector<QueuedCandidate> pending_candidates;
    bool dc_open{false};
    bool disconnected{false};
    bool peer_offline{false};
    std::deque<std::vector<std::uint8_t>> rx_queue;

    void on_sdp_answer(const std::string& sdp) {
        std::shared_ptr<rtc::PeerConnection> pc_local;
        std::vector<QueuedCandidate> queued;
        {
            std::lock_guard lock(mu);
            if (disconnected || !pc) {
                return;
            }
            pc_local = pc;
        }
        try {
            pc_local->setRemoteDescription(rtc::Description(sdp, rtc::Description::Type::Answer));
        } catch (...) {
            std::lock_guard lock(mu);
            disconnected = true;
            cv.notify_all();
            return;
        }
        {
            std::lock_guard lock(mu);
            remote_desc_set = true;
            queued.swap(pending_candidates);
        }
        for (const auto& c : queued) {
            try {
                pc_local->addRemoteCandidate(rtc::Candidate(c.candidate, c.mid));
            } catch (...) {
            }
        }
    }

    void on_ice_candidate(const std::string& cand, const std::string& mid) {
        std::shared_ptr<rtc::PeerConnection> pc_local;
        {
            std::lock_guard lock(mu);
            if (disconnected) {
                return;
            }
            if (!remote_desc_set) {
                pending_candidates.push_back(QueuedCandidate{cand, mid});
                return;
            }
            pc_local = pc;
        }
        if (pc_local) {
            try {
                pc_local->addRemoteCandidate(rtc::Candidate(cand, mid));
            } catch (...) {
            }
        }
    }

    void close() {
        std::shared_ptr<rtc::DataChannel> dc_local;
        std::shared_ptr<rtc::PeerConnection> pc_local;
        {
            std::lock_guard lock(mu);
            disconnected = true;
            dc_local = dc;
            pc_local = pc;
        }
        cv.notify_all();
        if (dc_local) {
            try {
                dc_local->resetCallbacks();
                dc_local->close();
            } catch (...) {
            }
        }
        if (pc_local) {
            try {
                pc_local->resetCallbacks();
                pc_local->close();
            } catch (...) {
            }
        }
    }
};

NodeEngine::NodeEngine(
    std::string control_plane_ws_url,
    std::string auth_jwt,
    std::filesystem::path storage_dir)
    : control_plane_ws_url_(std::move(control_plane_ws_url)),
      peer_id_(auth_jwt.empty() ? generate_random_peer_id() : std::move(auth_jwt)),
      storage_dir_(std::move(storage_dir)) {
    ensure_sodium_initialized();
    ensure_rtc_logger();
    std::error_code ec;
    std::filesystem::create_directories(storage_dir_, ec);
}

NodeEngine::~NodeEngine() {
    shutdown();
}

void NodeEngine::shutdown() {
    const bool already = stopping_.exchange(true, std::memory_order_acq_rel);
    if (already) {
        return;
    }

    {
        std::lock_guard lock(hb_mutex_);
    }
    hb_cv_.notify_all();
    if (hb_thread_.joinable()) {
        hb_thread_.join();
    }

    close_all_inbound_sessions();

    std::shared_ptr<OutboundAttempt> out_attempt;
    {
        std::lock_guard lock(sessions_mutex_);
        out_attempt = active_outbound_.lock();
        active_outbound_.reset();
    }
    if (out_attempt) {
        out_attempt->close();
    }

    {
        std::lock_guard lock(event_cb_mutex_);
        event_cb_ = nullptr;
        event_cb_user_data_ = nullptr;
    }

    {
        std::lock_guard lock(ws_mutex_);
        close_ws_locked();
    }
    ws_cv_.notify_all();
}

void NodeEngine::set_event_callback(CoreEventCb cb, void* user_data) {
    std::lock_guard lock(event_cb_mutex_);
    event_cb_ = cb;
    event_cb_user_data_ = user_data;
}

std::uint32_t NodeEngine::active_connections() const {
    std::lock_guard lock(sessions_mutex_);
    const std::uint32_t inbound = static_cast<std::uint32_t>(inbound_sessions_.size());
    const std::uint32_t outbound = active_outbound_.expired() ? 0U : 1U;
    return inbound + outbound;
}

int NodeEngine::set_download_dir(const std::filesystem::path& download_dir) {
    if (download_dir.empty()) {
        std::lock_guard lock(state_mutex_);
        download_dir_.clear();
        return 0;
    }

    std::error_code ec;
    std::filesystem::create_directories(download_dir, ec);
    if (ec) {
        return -1;
    }

    const auto probe = download_dir / (".kaarbit_write_probe_" + generate_random_peer_id() + ".tmp");
    {
        std::ofstream ofs(probe, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            return -2;
        }
        ofs.put('1');
        ofs.flush();
        if (!ofs) {
            std::filesystem::remove(probe, ec);
            return -2;
        }
    }
    std::filesystem::remove(probe, ec);

    std::lock_guard lock(state_mutex_);
    download_dir_ = download_dir;
    return 0;
}

int NodeEngine::connect_presence() {
    if (stopping_.load(std::memory_order_acquire)) {
        return -1;
    }
    return ensure_ws_connected() ? 0 : -2;
}

void NodeEngine::close_all_inbound_sessions() {
    std::vector<std::shared_ptr<InboundPeerSession>> to_close;
    {
        std::lock_guard lock(sessions_mutex_);
        to_close.reserve(inbound_sessions_.size());
        for (auto& [k, sess] : inbound_sessions_) {
            (void)k;
            if (sess) {
                to_close.push_back(std::move(sess));
            }
        }
        inbound_sessions_.clear();
    }
    for (auto& sess : to_close) {
        sess->close_and_join();
    }
}

void NodeEngine::close_ws_locked() {
    ws_open_ = false;
    ws_registered_ = false;
    if (ws_) {
        try {
            ws_->resetCallbacks();
            ws_->close();
        } catch (...) {
        }
        ws_.reset();
    }
}

bool NodeEngine::ensure_ws_connected(bool* out_newly_connected) {
    if (out_newly_connected) {
        *out_newly_connected = false;
    }
    if (stopping_.load(std::memory_order_acquire)) {
        return false;
    }

    std::unique_lock lock(ws_mutex_);
    if (ws_ && ws_open_ && ws_registered_ && ws_->isOpen()) {
        return true;
    }

    close_ws_locked();

    rtc::WebSocket::Configuration ws_cfg{};
    ws_cfg.connectionTimeout = std::chrono::milliseconds{5000};
    auto ws = std::make_shared<rtc::WebSocket>(ws_cfg);
    ws_ = ws;

    std::weak_ptr<NodeEngine> weak_self = shared_from_this();

    ws->onOpen([weak_self]() {
        auto self = weak_self.lock();
        if (!self) {
            return;
        }
        {
            std::lock_guard lg(self->ws_mutex_);
            self->ws_open_ = true;
        }
        self->ws_cv_.notify_all();
    });

    ws->onClosed([weak_self]() {
        auto self = weak_self.lock();
        if (!self) {
            return;
        }
        {
            std::lock_guard lg(self->ws_mutex_);
            self->ws_open_ = false;
            self->ws_registered_ = false;
        }
        self->ws_cv_.notify_all();
    });

    ws->onError([weak_self](std::string) {
        auto self = weak_self.lock();
        if (!self) {
            return;
        }
        {
            std::lock_guard lg(self->ws_mutex_);
            self->ws_open_ = false;
            self->ws_registered_ = false;
        }
        self->ws_cv_.notify_all();
    });

    ws->onMessage([weak_self](rtc::message_variant data) {
        auto self = weak_self.lock();
        if (!self || self->stopping_.load(std::memory_order_acquire)) {
            return;
        }
        if (std::holds_alternative<std::string>(data)) {
            self->handle_ws_message(std::get<std::string>(data));
        }
    });

    try {
        ws->open(control_plane_ws_url_);
    } catch (...) {
        close_ws_locked();
        return false;
    }

    const bool opened = ws_cv_.wait_for(lock, std::chrono::seconds{5}, [&]() {
        return stopping_.load(std::memory_order_acquire) || ws_open_;
    });
    if (!opened || stopping_.load(std::memory_order_acquire) || !ws_ || !ws_->isOpen()) {
        close_ws_locked();
        return false;
    }

    std::string role = "buyer";
    {
        std::lock_guard sl(state_mutex_);
        if (store_open_) {
            role = "seller";
        } else if (relay_enabled_) {
            role = "relay";
        }
    }

    const std::string reg_json = to_json(WsOutboundRegister{
        .type = "register",
        .peer_id = peer_id_,
        .role = role,
    });

    try {
        (void)ws_->send(reg_json);
    } catch (...) {
        close_ws_locked();
        return false;
    }

    const bool reg_ok = ws_cv_.wait_for(lock, std::chrono::seconds{5}, [&]() {
        return stopping_.load(std::memory_order_acquire) || ws_registered_ || !ws_open_;
    });
    if (!reg_ok || !ws_registered_) {
        close_ws_locked();
        return false;
    }
    if (out_newly_connected) {
        *out_newly_connected = true;
    }
    return true;
}

bool NodeEngine::send_ws_text(const std::string& json_payload) {
    std::shared_ptr<rtc::WebSocket> ws_local;
    {
        std::lock_guard lock(ws_mutex_);
        if (!ws_ || !ws_open_ || !ws_->isOpen()) {
            return false;
        }
        ws_local = ws_;
    }
    try {
        return ws_local->send(json_payload);
    } catch (...) {
        return false;
    }
}

void NodeEngine::handle_ws_message(const std::string& raw_text) {
    WsInboundFrame msg{};
    const auto err = glz::read<glz::opts{.error_on_unknown_keys = false}>(msg, raw_text);
    if (err) {
        return;
    }

    if (msg.type == "registered") {
        {
            std::lock_guard lock(ws_mutex_);
            ws_registered_ = (msg.status == "ok");
            if (!msg.public_key_hex.empty()) {
                const auto pk = hex_to_bytes(msg.public_key_hex);
                if (pk && pk->size() == 32U) {
                    std::memcpy(control_plane_pubkey_.data(), pk->data(), 32U);
                    has_control_plane_pubkey_ = true;
                }
            }
        }
        ws_cv_.notify_all();
        return;
    }

    if (msg.type == "heartbeat_ack") {
        {
            std::lock_guard lock(ws_mutex_);
            ++heartbeat_ack_seq_;
        }
        ws_cv_.notify_all();
        return;
    }

    if (msg.type == "pack_announced") {
        {
            std::lock_guard lock(ws_mutex_);
            ++pack_announced_seq_;
        }
        ws_cv_.notify_all();
        return;
    }

    if (msg.type == "seeder_info") {
        {
            std::lock_guard lock(ws_mutex_);
            seeder_query_.ready = true;
            seeder_query_.ok = (msg.status == "ok");
            seeder_query_.pack_id = msg.pack_id;
            seeder_query_.peer_id = msg.peer_id;
            seeder_query_.role = msg.role;
        }
        ws_cv_.notify_all();
        return;
    }

    if (msg.type == "relay_key_resp") {
        {
            std::lock_guard lock(ws_mutex_);
            relay_key_query_.ready = true;
            relay_key_query_.ok = (msg.status == "ok");
            relay_key_query_.detail = msg.detail;
            relay_key_query_.pack_id = msg.pack_id;
            relay_key_query_.receipt_id = msg.receipt_id;
            relay_key_query_.canonical_key_hex = msg.canonical_key_hex;
        }
        ws_cv_.notify_all();
        return;
    }

    if (msg.type == "sdp_offer") {
        handle_incoming_sdp_offer(msg.from_peer_id, msg.sdp, msg.pack_id, msg.receipt_id);
        return;
    }

    if (msg.type == "sdp_answer") {
        std::shared_ptr<OutboundAttempt> attempt;
        {
            std::lock_guard lock(sessions_mutex_);
            attempt = active_outbound_.lock();
        }
        if (attempt && attempt->target_peer_id == msg.from_peer_id) {
            attempt->on_sdp_answer(msg.sdp);
        }
        return;
    }

    if (msg.type == "ice_candidate") {
        std::shared_ptr<OutboundAttempt> attempt;
        std::shared_ptr<InboundPeerSession> inbound;
        {
            std::lock_guard lock(sessions_mutex_);
            attempt = active_outbound_.lock();
            const auto it = inbound_sessions_.find(msg.from_peer_id);
            if (it != inbound_sessions_.end()) {
                inbound = it->second;
            }
        }
        if (attempt && attempt->target_peer_id == msg.from_peer_id) {
            attempt->on_ice_candidate(msg.candidate, msg.sdp_mid);
        } else if (inbound) {
            inbound->add_remote_ice(msg.candidate, msg.sdp_mid);
        }
        return;
    }

    if (msg.type == "purchase_confirmed" || msg.type == "download_completed" ||
        msg.type == "admin_message" || msg.type == "wallet_credited" ||
        msg.type == "store_updated" || msg.type == "pack_mounted" ||
        msg.type == "pack_updated" || msg.type == "pack_unmounted") {
        CoreEventCb cb = nullptr;
        void* ud = nullptr;
        {
            std::lock_guard lock(event_cb_mutex_);
            cb = event_cb_;
            ud = event_cb_user_data_;
        }
        if (cb) {
            cb(msg.type.c_str(), raw_text.c_str(), ud);
        }
        return;
    }

    if (msg.type == "error" &&
        (msg.status == "session_invalidated" || msg.error == "session_invalidated")) {
        CoreEventCb cb = nullptr;
        void* ud = nullptr;
        {
            std::lock_guard lock(event_cb_mutex_);
            cb = event_cb_;
            ud = event_cb_user_data_;
        }
        if (cb) {
            cb("session_invalidated", raw_text.c_str(), ud);
        }
        return;
    }

    if (msg.type == "signal_error") {
        std::shared_ptr<OutboundAttempt> attempt;
        {
            std::lock_guard lock(sessions_mutex_);
            attempt = active_outbound_.lock();
        }
        if (attempt && msg.detail == attempt->target_peer_id) {
            {
                std::lock_guard lock(attempt->mu);
                attempt->peer_offline = true;
                attempt->disconnected = true;
            }
            attempt->cv.notify_all();
        }
        return;
    }
}

void NodeEngine::handle_incoming_sdp_offer(
    const std::string& from_peer_id,
    const std::string& sdp,
    const std::string& pack_id,
    const std::string& receipt_id) {
    if (from_peer_id.empty() || sdp.empty() || stopping_.load(std::memory_order_acquire)) {
        return;
    }

    auto sess = std::make_shared<InboundPeerSession>();
    sess->engine = shared_from_this();
    sess->remote_peer_id = from_peer_id;
    sess->pack_id = pack_id;
    sess->receipt_id = receipt_id;
    sess->pc = std::make_shared<rtc::PeerConnection>(make_rtc_config());

    std::weak_ptr<NodeEngine> weak_eng = shared_from_this();
    std::weak_ptr<InboundPeerSession> weak_sess = sess;

    sess->pc->onLocalDescription([weak_eng, from_peer_id, pack_id, receipt_id](rtc::Description desc) {
        auto eng = weak_eng.lock();
        if (!eng || eng->is_stopping()) {
            return;
        }
        (void)eng->send_ws_text(to_json(WsOutboundSignal{
            .type = "sdp_answer",
            .target_peer_id = from_peer_id,
            .sdp = std::string(desc),
            .candidate = {},
            .sdp_mid = {},
            .pack_id = pack_id,
            .receipt_id = receipt_id,
        }));
    });

    sess->pc->onLocalCandidate([weak_eng, from_peer_id, pack_id, receipt_id](rtc::Candidate cand) {
        auto eng = weak_eng.lock();
        if (!eng || eng->is_stopping()) {
            return;
        }
        (void)eng->send_ws_text(to_json(WsOutboundSignal{
            .type = "ice_candidate",
            .target_peer_id = from_peer_id,
            .sdp = {},
            .candidate = std::string(cand),
            .sdp_mid = cand.mid(),
            .pack_id = pack_id,
            .receipt_id = receipt_id,
        }));
    });

    sess->pc->onStateChange([weak_sess](rtc::PeerConnection::State st) {
        if (st == rtc::PeerConnection::State::Disconnected ||
            st == rtc::PeerConnection::State::Failed ||
            st == rtc::PeerConnection::State::Closed) {
            if (auto s = weak_sess.lock()) {
                s->stop.store(true, std::memory_order_release);
                s->cv.notify_all();
            }
        }
    });

    sess->pc->onDataChannel([weak_sess](std::shared_ptr<rtc::DataChannel> dc) {
        auto s = weak_sess.lock();
        if (!s || s->stop.load(std::memory_order_acquire)) {
            return;
        }
        {
            std::lock_guard lock(s->mu);
            s->dc = dc;
        }
        dc->setBufferedAmountLowThreshold(256U * 1024U);

        dc->onBufferedAmountLow([weak_sess]() {
            if (auto sp = weak_sess.lock()) {
                sp->cv.notify_all();
            }
        });

        dc->onClosed([weak_sess]() {
            if (auto sp = weak_sess.lock()) {
                sp->stop.store(true, std::memory_order_release);
                sp->cv.notify_all();
            }
        });

        dc->onMessage([weak_sess](rtc::message_variant data) {
            auto sp = weak_sess.lock();
            if (!sp || sp->stop.load(std::memory_order_acquire)) {
                return;
            }
            if (!std::holds_alternative<rtc::binary>(data)) {
                return;
            }
            const auto& bin = std::get<rtc::binary>(data);
            std::vector<std::uint8_t> bytes(bin.size());
            if (!bin.empty()) {
                std::memcpy(bytes.data(), bin.data(), bin.size());
            }
            {
                std::lock_guard lock(sp->mu);
                sp->rx_queue.push_back(std::move(bytes));
            }
            sp->cv.notify_one();
        });
    });

    // Replace any stale session from the same peer outside the mutex.
    std::shared_ptr<InboundPeerSession> old_sess;
    {
        std::lock_guard lock(sessions_mutex_);
        auto it = inbound_sessions_.find(from_peer_id);
        if (it != inbound_sessions_.end()) {
            old_sess = std::move(it->second);
        }
        inbound_sessions_[from_peer_id] = sess;
    }
    if (old_sess) {
        // Close stale session asynchronously on a short detached cleanup only if not stopping;
        // safe because old_sess owns its own state and closes cleanly.
        old_sess->close_and_join();
    }

    sess->start_worker();

    try {
        sess->pc->setRemoteDescription(rtc::Description(sdp, rtc::Description::Type::Offer));
        std::vector<QueuedCandidate> queued;
        {
            std::lock_guard lock(sess->mu);
            sess->remote_desc_set = true;
            queued.swap(sess->pending_candidates);
        }
        for (const auto& c : queued) {
            try {
                sess->pc->addRemoteCandidate(rtc::Candidate(c.candidate, c.mid));
            } catch (...) {
            }
        }
    } catch (...) {
        sess->stop.store(true, std::memory_order_release);
        sess->cv.notify_all();
    }
}

bool NodeEngine::lookup_trusted_pubkey(std::array<std::uint8_t, 32>& out_pk) const {
    std::lock_guard lock(ws_mutex_);
    if (!has_control_plane_pubkey_) {
        return false;
    }
    out_pk = control_plane_pubkey_;
    return true;
}

bool NodeEngine::lookup_seller_pack(const std::string& pack_id, MountedPack& out_pack) const {
    std::lock_guard lock(state_mutex_);
    if (!store_open_) {
        return false;
    }
    const auto it = mounted_packs_.find(pack_id);
    if (it == mounted_packs_.end()) {
        return false;
    }
    out_pack = it->second;
    return true;
}

bool NodeEngine::lookup_relay_pack(
    const std::string& pack_id,
    RelayCachedPack& out_pack,
    std::uint32_t& out_max_kbps) const {
    std::lock_guard lock(state_mutex_);
    if (!relay_enabled_) {
        return false;
    }
    const auto it = relay_packs_.find(pack_id);
    if (it == relay_packs_.end()) {
        return false;
    }
    out_pack = it->second;
    out_max_kbps = relay_max_upload_kbps_;
    return true;
}

int NodeEngine::seller_mount_folder(const std::string& pack_id, const std::filesystem::path& folder_path) {
    if (pack_id.empty() || folder_path.empty()) {
        return -1;
    }

    std::error_code ec;
    std::string title;
    std::string artist;
    std::string media_type = "MUSIC";
    bool is_trailer = false;
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::string manifest_store_name;
    std::string manifest_store_icon_b64;
    std::int64_t price_cents = 1000;
    std::string description;
    std::string preview_track_rel_path;
    std::vector<std::string> tags;

    {
        std::filesystem::path manifest_path = storage_dir_ / "seller_manifests" / (pack_id + ".json");
        if (!std::filesystem::exists(manifest_path, ec)) {
            if (std::filesystem::is_directory(folder_path, ec)) {
                manifest_path = folder_path / "pack_manifest.json";
            } else {
                manifest_path = folder_path.parent_path() / "pack_manifest.json";
            }
        }
        if (std::filesystem::exists(manifest_path, ec)) {
            std::ifstream mfs(manifest_path, std::ios::binary);
            if (mfs) {
                std::string raw((std::istreambuf_iterator<char>(mfs)), std::istreambuf_iterator<char>());
                wire_detail::PackManifestJson pm{};
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(pm, raw)) {
                    if (!pm.title.empty()) {
                        title = pm.title;
                    }
                    artist = pm.artist;
                    if (!pm.media_type.empty()) {
                        media_type = pm.media_type;
                    }
                    is_trailer = pm.is_trailer;
                    trailer_pack_id = pm.trailer_pack_id;
                    cover_art_b64 = pm.cover_art_b64;
                    manifest_store_name = pm.store_name;
                    manifest_store_icon_b64 = pm.store_icon_b64;
                    if (is_trailer) {
                        price_cents = pm.price_cents >= 0 ? pm.price_cents : 0;
                    } else if (pm.price_cents > 0) {
                        price_cents = pm.price_cents;
                    }
                    description = pm.description;
                    preview_track_rel_path = pm.preview_track_rel_path;
                    tags = pm.tags;
                }
            }
        }
    }

    std::vector<std::filesystem::path> media_files;
    std::vector<std::string> media_rel_paths;
    std::filesystem::path wav_path;
    std::string file_name;
    if (!scan_media_files_in_path(folder_path, media_files, media_rel_paths, wav_path, file_name, media_type)) {
        return -2;
    }
    if (title.empty()) {
        title = file_name;
    }
    const auto file_count = static_cast<std::uint32_t>(media_files.size());
    std::vector<std::string> announced_tracks;
    announced_tracks.reserve(std::min<std::size_t>(media_rel_paths.size(), 200U));
    for (std::size_t idx = 0; idx < media_rel_paths.size() && idx < 200U; ++idx) {
        announced_tracks.push_back(media_rel_paths[idx]);
    }

    // Persist or load deterministic per-pack canonical encryption key in seller storage.
    CanonicalKey key{};
    const auto key_path = storage_dir_ / "seller_canonical" / (pack_id + ".key");
    std::filesystem::create_directories(storage_dir_ / "seller_canonical", ec);
    std::filesystem::create_directories(storage_dir_ / "seller_watermarked", ec);
    if (std::filesystem::exists(key_path, ec)) {
        std::ifstream ifs(key_path, std::ios::binary);
        ifs.read(reinterpret_cast<char*>(key.data()), static_cast<std::streamsize>(key.size()));
        if (static_cast<std::size_t>(ifs.gcount()) != key.size()) {
            key = generate_canonical_key();
        }
    } else {
        key = generate_canonical_key();
        std::filesystem::create_directories(key_path.parent_path(), ec);
        std::ofstream ofs(key_path, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(reinterpret_cast<const char*>(key.data()), static_cast<std::streamsize>(key.size()));
        }
    }

    bool should_announce = false;
    std::string cur_store_name;
    std::string cur_store_icon;
    {
        std::lock_guard lock(state_mutex_);
        if (!manifest_store_name.empty()) {
            store_name_ = manifest_store_name;
        }
        if (!manifest_store_icon_b64.empty()) {
            store_icon_b64_ = manifest_store_icon_b64;
        }
        cur_store_name = store_name_;
        cur_store_icon = store_icon_b64_;
        mounted_packs_[pack_id] = MountedPack{
            .pack_id = pack_id,
            .folder_path = folder_path,
            .source_wav_path = wav_path,
            .file_name = file_name,
            .title = title,
            .artist = artist,
            .media_type = media_type,
            .is_trailer = is_trailer,
            .trailer_pack_id = trailer_pack_id,
            .cover_art_b64 = cover_art_b64,
            .price_cents = price_cents,
            .description = description,
            .preview_track_rel_path = preview_track_rel_path,
            .file_count = file_count,
            .media_files = std::move(media_files),
            .media_rel_paths = std::move(media_rel_paths),
            .tags = tags,
            .canonical_key = key,
        };
        should_announce = store_open_;
    }

    if (should_announce && ensure_ws_connected()) {
        std::uint64_t hb_before = 0;
        std::uint64_t ann_before = 0;
        {
            std::lock_guard lock(ws_mutex_);
            hb_before = heartbeat_ack_seq_;
            ann_before = pack_announced_seq_;
        }
        const bool hb_sent = send_ws_text(to_json(WsOutboundHeartbeat{
            .type = "heartbeat",
            .store_id = peer_id_,
            .seller_id = peer_id_,
            .store_name = cur_store_name,
            .store_icon_b64 = cur_store_icon,
        }));
        if (hb_sent) {
            std::unique_lock lock(ws_mutex_);
            ws_cv_.wait_for(lock, std::chrono::milliseconds{1500}, [&]() {
                return stopping_.load(std::memory_order_acquire) ||
                       !ws_open_ ||
                       heartbeat_ack_seq_ > hb_before;
            });
        }
        (void)send_ws_text(to_json(WsOutboundPublishRelayKey{
            .type = "publish_relay_key",
            .pack_id = pack_id,
            .canonical_key_hex = bytes_to_hex(key),
        }));
        const bool ann_sent = send_ws_text(to_json(WsOutboundAnnouncePack{
            .type = "announce_pack",
            .pack_id = pack_id,
            .peer_id = peer_id_,
            .seller_id = peer_id_,
            .store_id = peer_id_,
            .role = "seller",
            .title = title,
            .artist = artist,
            .media_type = media_type,
            .is_trailer = is_trailer,
            .trailer_pack_id = trailer_pack_id,
            .cover_art_b64 = cover_art_b64,
            .price_cents = price_cents,
            .description = description,
            .preview_track_rel_path = preview_track_rel_path,
            .file_name = file_name,
            .file_count = file_count,
            .track_names = std::move(announced_tracks),
            .tags = std::move(tags),
        }));
        if (ann_sent) {
            std::unique_lock lock(ws_mutex_);
            ws_cv_.wait_for(lock, std::chrono::milliseconds{1500}, [&]() {
                return stopping_.load(std::memory_order_acquire) ||
                       !ws_open_ ||
                       pack_announced_seq_ > ann_before;
            });
        }
    }

    return 0;
}

int NodeEngine::seller_unmount_pack(const std::string& pack_id) {
    if (pack_id.empty()) {
        return -1;
    }

    std::string trailer_id;
    bool was_open = false;
    {
        std::lock_guard lock(state_mutex_);
        was_open = store_open_;
        const auto it = mounted_packs_.find(pack_id);
        if (it != mounted_packs_.end()) {
            trailer_id = it->second.trailer_pack_id;
            mounted_packs_.erase(it);
        }
        if (!trailer_id.empty()) {
            mounted_packs_.erase(trailer_id);
        }
    }

    if (was_open && ensure_ws_connected()) {
        (void)send_ws_text(to_json(WsOutboundUnannouncePack{
            .type = "unannounce_pack",
            .pack_id = pack_id,
            .peer_id = peer_id_,
            .seller_id = peer_id_,
            .store_id = peer_id_,
            .role = "seller",
        }));
        if (!trailer_id.empty()) {
            (void)send_ws_text(to_json(WsOutboundUnannouncePack{
                .type = "unannounce_pack",
                .pack_id = trailer_id,
                .peer_id = peer_id_,
                .seller_id = peer_id_,
                .store_id = peer_id_,
                .role = "seller",
            }));
        }
    }

    return 0;
}

int NodeEngine::seller_set_store_meta(std::string store_name, std::string store_icon_b64) {
    bool is_open_now = false;
    std::string final_name;
    std::string final_icon;
    {
        std::lock_guard lock(state_mutex_);
        if (!store_name.empty()) {
            store_name_ = std::move(store_name);
        }
        if (!store_icon_b64.empty()) {
            store_icon_b64_ = std::move(store_icon_b64);
        }
        is_open_now = store_open_;
        final_name = store_name_;
        final_icon = store_icon_b64_;
    }
    if (is_open_now && ensure_ws_connected()) {
        (void)send_ws_text(to_json(WsOutboundHeartbeat{
            .type = "heartbeat",
            .store_id = peer_id_,
            .seller_id = peer_id_,
            .store_name = final_name,
            .store_icon_b64 = final_icon,
        }));
    }
    return 0;
}

std::size_t NodeEngine::announce_all_seller_packs() {
    std::vector<MountedPack> trailers;
    std::vector<MountedPack> mains;
    {
        std::lock_guard lock(state_mutex_);
        for (const auto& [k, p] : mounted_packs_) {
            (void)k;
            if (p.is_trailer) {
                trailers.push_back(p);
            } else {
                mains.push_back(p);
            }
        }
    }
    auto announce_one = [this](const MountedPack& p) -> bool {
        std::vector<std::string> tracks;
        tracks.reserve(std::min<std::size_t>(p.media_rel_paths.size(), 200U));
        for (std::size_t idx = 0; idx < p.media_rel_paths.size() && idx < 200U; ++idx) {
            tracks.push_back(p.media_rel_paths[idx]);
        }
        (void)send_ws_text(to_json(WsOutboundPublishRelayKey{
            .type = "publish_relay_key",
            .pack_id = p.pack_id,
            .canonical_key_hex = bytes_to_hex(p.canonical_key),
        }));
        return send_ws_text(to_json(WsOutboundAnnouncePack{
            .type = "announce_pack",
            .pack_id = p.pack_id,
            .peer_id = peer_id_,
            .seller_id = peer_id_,
            .store_id = peer_id_,
            .role = "seller",
            .title = p.title,
            .artist = p.artist,
            .media_type = p.media_type,
            .is_trailer = p.is_trailer,
            .trailer_pack_id = p.trailer_pack_id,
            .cover_art_b64 = p.cover_art_b64,
            .price_cents = p.price_cents,
            .description = p.description,
            .preview_track_rel_path = p.preview_track_rel_path,
            .file_name = p.file_name,
            .file_count = p.file_count > 0U ? p.file_count : 1U,
            .track_names = std::move(tracks),
            .tags = p.tags,
        }));
    };
    // Announce trailers FIRST and wait for their acks so Control Plane's mandatory MOVIE trailer check passes.
    std::size_t sent_trailers = 0;
    std::uint64_t ann_before_trailers = 0;
    if (!trailers.empty()) {
        std::lock_guard lock(ws_mutex_);
        ann_before_trailers = pack_announced_seq_;
    }
    for (const auto& p : trailers) {
        if (announce_one(p)) {
            ++sent_trailers;
        }
    }
    if (sent_trailers > 0U) {
        std::unique_lock lock(ws_mutex_);
        ws_cv_.wait_for(lock, std::chrono::milliseconds{1500}, [&]() {
            return stopping_.load(std::memory_order_acquire) ||
                   !ws_open_ ||
                   pack_announced_seq_ >= ann_before_trailers + sent_trailers;
        });
    }

    std::size_t sent_mains = 0;
    std::uint64_t ann_before_mains = 0;
    if (!mains.empty()) {
        std::lock_guard lock(ws_mutex_);
        ann_before_mains = pack_announced_seq_;
    }
    for (const auto& p : mains) {
        if (announce_one(p)) {
            ++sent_mains;
        }
    }
    if (sent_mains > 0U) {
        std::unique_lock lock(ws_mutex_);
        ws_cv_.wait_for(lock, std::chrono::milliseconds{2000}, [&]() {
            return stopping_.load(std::memory_order_acquire) ||
                   !ws_open_ ||
                   pack_announced_seq_ >= ann_before_mains + sent_mains;
        });
    }
    return sent_trailers + sent_mains;
}

void NodeEngine::heartbeat_loop() {
    while (!stopping_.load(std::memory_order_acquire)) {
        bool open_now = false;
        std::string s_name;
        std::string s_icon;
        {
            std::lock_guard lock(state_mutex_);
            open_now = store_open_;
            s_name = store_name_;
            s_icon = store_icon_b64_;
        }
        if (!open_now) {
            break;
        }

        bool reconnected = false;
        if (ensure_ws_connected(&reconnected)) {
            (void)send_ws_text(to_json(WsOutboundHeartbeat{
                .type = "heartbeat",
                .store_id = peer_id_,
                .seller_id = peer_id_,
                .store_name = s_name,
                .store_icon_b64 = s_icon,
            }));
            if (reconnected) {
                (void)announce_all_seller_packs();
            }
        }

        std::unique_lock lock(hb_mutex_);
        hb_cv_.wait_for(lock, std::chrono::seconds{15}, [&]() {
            if (stopping_.load(std::memory_order_acquire)) {
                return true;
            }
            std::lock_guard sl(state_mutex_);
            return !store_open_;
        });
    }
}

int NodeEngine::seller_set_store_open(bool is_open) {
    if (stopping_.load(std::memory_order_acquire)) {
        return -1;
    }

    std::string s_name;
    std::string s_icon;
    {
        std::lock_guard lock(state_mutex_);
        store_open_ = is_open;
        s_name = store_name_;
        s_icon = store_icon_b64_;
    }

    if (is_open) {
        if (!ensure_ws_connected()) {
            std::lock_guard lock(state_mutex_);
            store_open_ = false;
            return -2;
        }
        std::uint64_t hb_before = 0;
        {
            std::lock_guard lock(ws_mutex_);
            hb_before = heartbeat_ack_seq_;
        }
        const bool hb_sent = send_ws_text(to_json(WsOutboundHeartbeat{
            .type = "heartbeat",
            .store_id = peer_id_,
            .seller_id = peer_id_,
            .store_name = s_name,
            .store_icon_b64 = s_icon,
        }));
        if (hb_sent) {
            std::unique_lock lock(ws_mutex_);
            ws_cv_.wait_for(lock, std::chrono::milliseconds{2000}, [&]() {
                return stopping_.load(std::memory_order_acquire) ||
                       !ws_open_ ||
                       heartbeat_ack_seq_ > hb_before;
            });
        }
        (void)announce_all_seller_packs();

        if (!hb_thread_.joinable()) {
            hb_thread_ = std::thread([this]() {
                heartbeat_loop();
            });
        }
        return 0;
    }

    // Closing store: notify Control Plane, stop heartbeat thread, close active inbound sessions.
    hb_cv_.notify_all();
    if (hb_thread_.joinable()) {
        hb_thread_.join();
    }

    (void)send_ws_text(to_json(WsOutboundStoreClose{
        .type = "store_close",
        .store_id = peer_id_,
    }));
    close_all_inbound_sessions();
    return 0;
}

void NodeEngine::scan_relay_cache_locked() {
    relay_packs_.clear();
    const auto cache_dir = storage_dir_ / "relay_cache";
    std::error_code ec;
    if (!std::filesystem::exists(cache_dir, ec)) {
        return;
    }

    std::uint64_t total_bytes = 0;
    for (const auto& entry : std::filesystem::directory_iterator(cache_dir, ec)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string fname = entry.path().filename().string();
        constexpr std::string_view kSuffix = ".canonical.enc";
        if (fname.size() <= kSuffix.size() || !std::string_view(fname).ends_with(kSuffix)) {
            continue;
        }
        const std::string pack_id = fname.substr(0, fname.size() - kSuffix.size());
        const std::uint64_t sz = entry.file_size(ec);
        if (ec) {
            continue;
        }
        if (relay_max_cache_bytes_ > 0U && total_bytes + sz > relay_max_cache_bytes_) {
            continue;
        }

        std::string orig_name = pack_id + ".wav";
        const auto meta_path = cache_dir / (pack_id + ".canonical.meta");
        if (std::ifstream mfs(meta_path); mfs) {
            std::string line;
            if (std::getline(mfs, line) && !line.empty()) {
                orig_name = line;
            }
        }

        relay_packs_[pack_id] = RelayCachedPack{
            .pack_id = pack_id,
            .encrypted_path = entry.path(),
            .file_name = orig_name,
            .size_bytes = sz,
        };
        total_bytes += sz;
    }
}

void NodeEngine::announce_all_relay_packs() {
    std::vector<std::string> pack_ids;
    {
        std::lock_guard lock(state_mutex_);
        if (!relay_enabled_) {
            return;
        }
        for (const auto& [pid, p] : relay_packs_) {
            (void)p;
            pack_ids.push_back(pid);
        }
    }
    for (const auto& pid : pack_ids) {
        WsOutboundAnnouncePack msg{};
        msg.type = "announce_pack";
        msg.pack_id = pid;
        msg.role = "relay";
        (void)send_ws_text(to_json(msg));
    }
}

bool NodeEngine::store_relay_canonical_blob(
    const std::string& pack_id,
    const std::string& file_name,
    const std::filesystem::path& source_enc_path,
    std::string& out_error) {
    std::error_code ec;
    const std::uint64_t sz = std::filesystem::file_size(source_enc_path, ec);
    if (ec) {
        out_error = "Failed to stat canonical blob: " + ec.message();
        return false;
    }

    const auto cache_dir = storage_dir_ / "relay_cache";
    std::filesystem::create_directories(cache_dir, ec);
    if (ec) {
        out_error = "Failed to create relay_cache directory: " + ec.message();
        return false;
    }

    const auto dst_enc = cache_dir / (pack_id + ".canonical.enc");
    const auto dst_meta = cache_dir / (pack_id + ".canonical.meta");

    std::filesystem::copy_file(source_enc_path, dst_enc, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        out_error = "Failed to store canonical blob in relay_cache: " + ec.message();
        return false;
    }
    {
        std::ofstream mfs(dst_meta, std::ios::trunc);
        mfs << file_name << '\n';
    }

    bool should_announce = false;
    {
        std::lock_guard lock(state_mutex_);
        if (relay_enabled_ && (relay_max_cache_bytes_ == 0U || sz <= relay_max_cache_bytes_)) {
            relay_packs_[pack_id] = RelayCachedPack{
                .pack_id = pack_id,
                .encrypted_path = dst_enc,
                .file_name = file_name,
                .size_bytes = sz,
            };
            should_announce = true;
        }
    }

    if (should_announce && ensure_ws_connected()) {
        WsOutboundAnnouncePack msg{};
        msg.type = "announce_pack";
        msg.pack_id = pack_id;
        msg.role = "relay";
        (void)send_ws_text(to_json(msg));
    }
    return true;
}

int NodeEngine::relay_configure(bool enabled, std::uint32_t max_upload_kbps, std::uint64_t max_cache_bytes) {
    if (stopping_.load(std::memory_order_acquire)) {
        return -1;
    }

    {
        std::lock_guard lock(state_mutex_);
        relay_enabled_ = enabled;
        relay_max_upload_kbps_ = max_upload_kbps;
        relay_max_cache_bytes_ = max_cache_bytes;
        scan_relay_cache_locked();
    }

    if (enabled) {
        if (!ensure_ws_connected()) {
            return -2;
        }
        announce_all_relay_packs();
        return 0;
    }

    (void)send_ws_text(to_json(WsOutboundUnannouncePack{
        .type = "unannounce_pack",
        .pack_id = "",
        .peer_id = {},
        .seller_id = {},
        .store_id = {},
        .role = "relay",
    }));
    return 0;
}

bool NodeEngine::query_seeder(
    const std::string& pack_id,
    const std::string& seller_id,
    std::string& out_peer_id,
    std::string& out_role) {
    if (!ensure_ws_connected()) {
        return false;
    }

    {
        std::lock_guard lock(ws_mutex_);
        seeder_query_ = SeederQueryResult{};
    }

    if (!send_ws_text(to_json(WsOutboundFindSeeder{
            .type = "find_seeder",
            .pack_id = pack_id,
            .seller_id = seller_id,
        }))) {
        return false;
    }

    std::unique_lock lock(ws_mutex_);
    const bool got = ws_cv_.wait_for(lock, std::chrono::seconds{3}, [&]() {
        return stopping_.load(std::memory_order_acquire) || seeder_query_.ready || !ws_open_;
    });
    if (!got || !seeder_query_.ready || !seeder_query_.ok) {
        return false;
    }

    out_peer_id = seeder_query_.peer_id;
    out_role = seeder_query_.role;
    return !out_peer_id.empty();
}

bool NodeEngine::request_relay_decryption_key(
    const std::string& pack_id,
    const std::string& receipt_id,
    const std::string& receipt_token_json,
    CanonicalKey& out_key,
    std::string& out_error) {
    if (!ensure_ws_connected()) {
        out_error = "Control plane WS disconnected during RELAY_KEY_REQ";
        return false;
    }

    ReceiptTokenJson tok{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(tok, receipt_token_json)) {
        out_error = "Failed to parse ReceiptToken for RELAY_KEY_REQ";
        return false;
    }

    {
        std::lock_guard lock(ws_mutex_);
        relay_key_query_ = RelayKeyQueryResult{};
    }

    if (!send_ws_text(to_json(WsOutboundRelayKeyReq{
            .type = "relay_key_req",
            .pack_id = pack_id,
            .receipt_id = receipt_id,
            .receipt_token = std::move(tok),
        }))) {
        out_error = "Failed to send RELAY_KEY_REQ over WS";
        return false;
    }

    std::unique_lock lock(ws_mutex_);
    const bool got = ws_cv_.wait_for(lock, std::chrono::seconds{5}, [&]() {
        return stopping_.load(std::memory_order_acquire) || relay_key_query_.ready || !ws_open_;
    });
    if (!got || !relay_key_query_.ready) {
        out_error = "Timed out waiting for relay_key_resp";
        return false;
    }
    if (!relay_key_query_.ok) {
        out_error = "RELAY_KEY_REQ rejected by Control Plane: " + relay_key_query_.detail;
        return false;
    }

    const auto decoded = hex_to_bytes(relay_key_query_.canonical_key_hex);
    if (!decoded || decoded->size() != kCanonicalKeyBytes) {
        out_error = "Invalid canonical key hex returned by Control Plane";
        return false;
    }
    std::memcpy(out_key.data(), decoded->data(), kCanonicalKeyBytes);
    return true;
}

int NodeEngine::buyer_pull_pack(
    const std::string& pack_id,
    const std::uint8_t* receipt_token,
    std::size_t token_len,
    CoreProgressCb progress_cb,
    CoreStatusCb status_cb,
    void* user_data) {
    if (pack_id.empty() || !receipt_token || token_len == 0U || stopping_.load(std::memory_order_acquire)) {
        return -1;
    }

    const std::string receipt_json(reinterpret_cast<const char*>(receipt_token), token_len);
    ReceiptTokenJson parsed_receipt{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed_receipt, receipt_json)) {
        if (status_cb) {
            status_cb(-2, "Invalid ReceiptToken JSON", user_data);
        }
        return -2;
    }
    if (parsed_receipt.pack_id != pack_id || parsed_receipt.receipt_id.empty()) {
        if (status_cb) {
            status_cb(-3, "ReceiptToken pack_id mismatch", user_data);
        }
        return -3;
    }

    std::filesystem::path active_download_dir;
    {
        std::lock_guard lock(state_mutex_);
        active_download_dir = download_dir_;
    }

    std::filesystem::path session_dir;
    std::filesystem::path pack_output_dir;
    if (active_download_dir.empty()) {
        session_dir = storage_dir_ / "downloads" / (pack_id + "_" + parsed_receipt.receipt_id);
        pack_output_dir = storage_dir_ / "library" / pack_id;
    } else {
        std::error_code dir_ec;
        std::filesystem::create_directories(active_download_dir, dir_ec);
        if (dir_ec) {
            const std::string err_msg = "Download directory is not writable: " + dir_ec.message();
            if (status_cb) {
                status_cb(-6, err_msg.c_str(), user_data);
            }
            return -6;
        }
        const auto probe_path =
            active_download_dir / (".kaarbit_dl_probe_" + parsed_receipt.receipt_id + ".tmp");
        {
            std::ofstream pfs(probe_path, std::ios::binary | std::ios::trunc);
            if (!pfs) {
                const std::string err_msg =
                    "Download directory is not writable: " + active_download_dir.string();
                if (status_cb) {
                    status_cb(-6, err_msg.c_str(), user_data);
                }
                return -6;
            }
        }
        std::filesystem::remove(probe_path, dir_ec);

        session_dir = active_download_dir / ".part" / (pack_id + "_" + parsed_receipt.receipt_id);
        pack_output_dir = active_download_dir / pack_id;
    }

    const auto overall_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{120};

    ChunkManifest completed_manifest{};
    bool transfer_complete = false;
    bool used_relay_canonical = false;
    std::string last_error = "Transfer timed out";

    while (!stopping_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < overall_deadline) {
        std::string target_peer_id;
        std::string seeder_role;
        if (!query_seeder(pack_id, parsed_receipt.seller_id, target_peer_id, seeder_role)) {
            std::this_thread::sleep_for(std::chrono::milliseconds{150});
            continue;
        }

        auto attempt = std::make_shared<OutboundAttempt>();
        attempt->target_peer_id = target_peer_id;
        attempt->pc = std::make_shared<rtc::PeerConnection>(make_rtc_config());

        {
            std::lock_guard lock(sessions_mutex_);
            active_outbound_ = attempt;
        }

        std::weak_ptr<NodeEngine> weak_eng = shared_from_this();
        std::weak_ptr<OutboundAttempt> weak_att = attempt;
        const std::string receipt_id = parsed_receipt.receipt_id;

        attempt->pc->onLocalDescription([weak_eng, target_peer_id, pack_id, receipt_id](rtc::Description desc) {
            auto eng = weak_eng.lock();
            if (!eng || eng->is_stopping()) {
                return;
            }
            (void)eng->send_ws_text(to_json(WsOutboundSignal{
                .type = "sdp_offer",
                .target_peer_id = target_peer_id,
                .sdp = std::string(desc),
                .candidate = {},
                .sdp_mid = {},
                .pack_id = pack_id,
                .receipt_id = receipt_id,
            }));
        });

        attempt->pc->onLocalCandidate([weak_eng, target_peer_id, pack_id, receipt_id](rtc::Candidate cand) {
            auto eng = weak_eng.lock();
            if (!eng || eng->is_stopping()) {
                return;
            }
            (void)eng->send_ws_text(to_json(WsOutboundSignal{
                .type = "ice_candidate",
                .target_peer_id = target_peer_id,
                .sdp = {},
                .candidate = std::string(cand),
                .sdp_mid = cand.mid(),
                .pack_id = pack_id,
                .receipt_id = receipt_id,
            }));
        });

        attempt->pc->onStateChange([weak_att](rtc::PeerConnection::State st) {
            if (st == rtc::PeerConnection::State::Disconnected ||
                st == rtc::PeerConnection::State::Failed ||
                st == rtc::PeerConnection::State::Closed) {
                if (auto a = weak_att.lock()) {
                    {
                        std::lock_guard lock(a->mu);
                        a->disconnected = true;
                    }
                    a->cv.notify_all();
                }
            }
        });

        attempt->dc = attempt->pc->createDataChannel("kaarbit-p2p");

        attempt->dc->onOpen([weak_att]() {
            if (auto a = weak_att.lock()) {
                {
                    std::lock_guard lock(a->mu);
                    a->dc_open = true;
                }
                a->cv.notify_all();
            }
        });

        attempt->dc->onClosed([weak_att]() {
            if (auto a = weak_att.lock()) {
                {
                    std::lock_guard lock(a->mu);
                    a->disconnected = true;
                }
                a->cv.notify_all();
            }
        });

        attempt->dc->onError([weak_att](std::string) {
            if (auto a = weak_att.lock()) {
                {
                    std::lock_guard lock(a->mu);
                    a->disconnected = true;
                }
                a->cv.notify_all();
            }
        });

        attempt->dc->onMessage([weak_att](rtc::message_variant data) {
            auto a = weak_att.lock();
            if (!a || !std::holds_alternative<rtc::binary>(data)) {
                return;
            }
            const auto& bin = std::get<rtc::binary>(data);
            std::vector<std::uint8_t> bytes(bin.size());
            if (!bin.empty()) {
                std::memcpy(bytes.data(), bin.data(), bin.size());
            }
            {
                std::lock_guard lock(a->mu);
                a->rx_queue.push_back(std::move(bytes));
            }
            a->cv.notify_one();
        });

        // Wait for DataChannel open.
        bool opened = false;
        {
            std::unique_lock lock(attempt->mu);
            opened = attempt->cv.wait_for(lock, std::chrono::seconds{15}, [&]() {
                return stopping_.load(std::memory_order_acquire) || attempt->dc_open || attempt->disconnected;
            });
            opened = opened && attempt->dc_open && !attempt->disconnected;
        }

        if (!opened) {
            attempt->close();
            {
                std::lock_guard lock(sessions_mutex_);
                active_outbound_.reset();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{200});
            continue;
        }

        // Send HELLO_RECEIPT (request canonical encrypted blob if local Relay mode is enabled).
        bool request_canonical = false;
        {
            std::lock_guard lock(state_mutex_);
            request_canonical = relay_enabled_;
        }
        const std::uint8_t hello_flags = request_canonical ? p2p::FLAG_IS_RELAY_CANONICAL : p2p::FLAG_NONE;

        try {
            (void)attempt->dc->send(encode_packet(
                p2p::MsgType::HELLO_RECEIPT,
                hello_flags,
                0U,
                std::span<const std::uint8_t>(receipt_token, token_len)));
        } catch (...) {
            attempt->close();
            continue;
        }

        auto pop_packet = [&](std::chrono::milliseconds timeout, std::vector<std::uint8_t>& out_pkt) -> bool {
            std::unique_lock lock(attempt->mu);
            const bool ready = attempt->cv.wait_for(lock, timeout, [&]() {
                return stopping_.load(std::memory_order_acquire) ||
                       !attempt->rx_queue.empty() ||
                       attempt->disconnected;
            });
            if (!ready || attempt->rx_queue.empty()) {
                return false;
            }
            out_pkt = std::move(attempt->rx_queue.front());
            attempt->rx_queue.pop_front();
            return true;
        };

        // Wait for SESSION_MANIFEST.
        std::vector<std::uint8_t> manifest_pkt;
        if (!pop_packet(std::chrono::seconds{20}, manifest_pkt)) {
            attempt->close();
            {
                std::lock_guard lock(sessions_mutex_);
                active_outbound_.reset();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{200});
            continue;
        }

        p2p::PacketHeader m_hdr{};
        std::span<const std::uint8_t> m_payload;
        if (!decode_packet(manifest_pkt, m_hdr, m_payload)) {
            last_error = "Malformed packet header while waiting for SESSION_MANIFEST";
            attempt->close();
            break;
        }

        if (static_cast<p2p::MsgType>(m_hdr.msg_type) == p2p::MsgType::ERROR_ABORT) {
            last_error.assign(reinterpret_cast<const char*>(m_payload.data()), m_payload.size());
            attempt->close();
            {
                std::lock_guard lock(sessions_mutex_);
                active_outbound_.reset();
            }
            if (status_cb) {
                status_cb(-4, last_error.c_str(), user_data);
            }
            return -4;
        }

        if (static_cast<p2p::MsgType>(m_hdr.msg_type) != p2p::MsgType::SESSION_MANIFEST) {
            last_error = "Unexpected packet type before SESSION_MANIFEST";
            attempt->close();
            continue;
        }

        ChunkManifest manifest{};
        if (!deserialize_manifest(m_payload, m_hdr.flags, manifest)) {
            last_error = "SESSION_MANIFEST BLAKE3 Merkle consistency check failed";
            send_error_abort(attempt->dc, 422U, last_error);
            attempt->close();
            if (status_cb) {
                status_cb(-5, last_error.c_str(), user_data);
            }
            return -5;
        }

        ResumableChunkStore store;
        bool resumed_existing = false;
        std::string store_err;
        if (!store.open_or_resume(session_dir, manifest, resumed_existing, store_err)) {
            last_error = store_err;
            attempt->close();
            if (status_cb) {
                status_cb(-6, last_error.c_str(), user_data);
            }
            return -6;
        }

        if (resumed_existing && store.chunks_done() > 0U && status_cb) {
            const std::string resume_msg =
                "Resumed from saved .part bitfield at chunk " + std::to_string(store.chunks_done()) +
                "/" + std::to_string(store.chunks_total());
            status_cb(2, resume_msg.c_str(), user_data);
        }

        if (!store.is_complete()) {
            const auto missing_bf = store.build_missing_bitfield();
            try {
                (void)attempt->dc->send(encode_packet(
                    p2p::MsgType::CHUNK_REQ,
                    p2p::FLAG_NONE,
                    0U,
                    missing_bf));
            } catch (...) {
                store.close();
                attempt->close();
                continue;
            }

            while (!stopping_.load(std::memory_order_acquire) && !store.is_complete()) {
                std::vector<std::uint8_t> data_pkt;
                if (!pop_packet(std::chrono::milliseconds{5000}, data_pkt)) {
                    // Peer disconnected or stalled mid-transfer; preserve .part + .bitfield and retry.
                    break;
                }

                p2p::PacketHeader d_hdr{};
                std::span<const std::uint8_t> d_payload;
                if (!decode_packet(data_pkt, d_hdr, d_payload)) {
                    last_error = "Malformed CHUNK_DATA header";
                    break;
                }

                if (static_cast<p2p::MsgType>(d_hdr.msg_type) == p2p::MsgType::ERROR_ABORT) {
                    last_error.assign(reinterpret_cast<const char*>(d_payload.data()), d_payload.size());
                    store.close();
                    attempt->close();
                    if (status_cb) {
                        status_cb(-7, last_error.c_str(), user_data);
                    }
                    return -7;
                }

                if (static_cast<p2p::MsgType>(d_hdr.msg_type) != p2p::MsgType::CHUNK_DATA) {
                    continue;
                }

                std::string write_err;
                if (!store.write_verified_chunk(d_hdr.chunk_index, d_payload, write_err)) {
                    last_error = write_err;
                    send_error_abort(attempt->dc, 422U, write_err);
                    break;
                }

                if (progress_cb) {
                    progress_cb(pack_id.c_str(), store.chunks_done(), store.chunks_total(), user_data);
                }
            }
        }

        if (store.is_complete()) {
            std::string root_err;
            if (!store.verify_full_merkle_root(root_err)) {
                last_error = root_err;
                store.close();
                attempt->close();
                if (status_cb) {
                    status_cb(-8, last_error.c_str(), user_data);
                }
                return -8;
            }

            // Send TRANSFER_ACK with verified 32-byte BLAKE3 Merkle root.
            try {
                (void)attempt->dc->send(encode_packet(
                    p2p::MsgType::TRANSFER_ACK,
                    manifest.flags,
                    0U,
                    manifest.merkle_root));
            } catch (...) {
            }

            std::this_thread::sleep_for(std::chrono::milliseconds{40});
            completed_manifest = std::move(manifest);
            used_relay_canonical = (completed_manifest.flags & p2p::FLAG_IS_RELAY_CANONICAL) != 0U;
            store.close();
            attempt->close();
            {
                std::lock_guard lock(sessions_mutex_);
                active_outbound_.reset();
            }
            transfer_complete = true;
            break;
        }

        // Not complete yet: flush .part & .bitfield, clean up dead attempt, retry.
        store.close();
        attempt->close();
        {
            std::lock_guard lock(sessions_mutex_);
            active_outbound_.reset();
        }
        if (status_cb) {
            status_cb(1, "Seeder disconnected; retrying and resuming from saved .part bitfield", user_data);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{200});
    }

    if (!transfer_complete) {
        if (status_cb) {
            status_cb(-9, last_error.c_str(), user_data);
        }
        return -9;
    }

    const auto final_output_path = pack_output_dir / completed_manifest.file_name;
    std::string completed_file_label = completed_manifest.file_name;
    std::string callback_output_path = final_output_path.string();
    std::vector<std::filesystem::path> unpacked_files;

    if (used_relay_canonical) {
        const auto enc_path = session_dir / "canonical.enc";
        const auto plain_path = session_dir / "canonical_plain.bin";
        std::string err;

        // Re-open store solely to finalize .part -> canonical.enc and clean up .bitfield.
        {
            ResumableChunkStore fin_store;
            bool dummy_resumed = false;
            if (!fin_store.open_or_resume(session_dir, completed_manifest, dummy_resumed, err) ||
                !fin_store.finalize_to(enc_path, err)) {
                if (status_cb) {
                    status_cb(-10, err.c_str(), user_data);
                }
                return -10;
            }
        }

        // If Opt-In Relay Mode is enabled on this node, store encrypted canonical blob in relay_cache & announce!
        bool save_to_relay = false;
        {
            std::lock_guard lock(state_mutex_);
            save_to_relay = relay_enabled_;
        }
        if (save_to_relay) {
            std::string relay_err;
            (void)store_relay_canonical_blob(pack_id, completed_manifest.file_name, enc_path, relay_err);
        }

        // Request canonical decryption key from Control Plane via RELAY_KEY_REQ.
        CanonicalKey canonical_key{};
        if (!request_relay_decryption_key(
                pack_id, parsed_receipt.receipt_id, receipt_json, canonical_key, err)) {
            std::error_code ec;
            std::filesystem::remove(enc_path, ec);
            if (status_cb) {
                status_cb(-11, err.c_str(), user_data);
            }
            return -11;
        }

        // Decrypt canonical blob locally (XChaCha20-Poly1305 AEAD verification).
        if (!decrypt_canonical_blob(enc_path, plain_path, pack_id, canonical_key, err)) {
            std::error_code ec;
            std::filesystem::remove(enc_path, ec);
            std::filesystem::remove(plain_path, ec);
            if (status_cb) {
                status_cb(-12, err.c_str(), user_data);
            }
            return -12;
        }

        if (is_karb_pack_bundle(plain_path)) {
            if (!unpack_bundle_to_dir(
                    plain_path, pack_output_dir, parsed_receipt.receipt_id, unpacked_files, err)) {
                std::error_code ec;
                std::filesystem::remove(enc_path, ec);
                std::filesystem::remove(plain_path, ec);
                if (status_cb) {
                    status_cb(-13, err.c_str(), user_data);
                }
                return -13;
            }
            completed_file_label = std::to_string(unpacked_files.size()) + " files";
            callback_output_path = pack_output_dir.string();
        } else if (is_supported_watermark_media_extension(final_output_path)) {
            // Locally embed Buyer's 128-bit ReceiptID watermark into the decrypted audio/video file.
            if (!embed_media_watermark(plain_path, final_output_path, parsed_receipt.receipt_id, err)) {
                std::error_code ec;
                std::filesystem::remove(enc_path, ec);
                std::filesystem::remove(plain_path, ec);
                if (status_cb) {
                    status_cb(-13, err.c_str(), user_data);
                }
                return -13;
            }
        } else {
            std::error_code ec;
            std::filesystem::create_directories(final_output_path.parent_path(), ec);
            std::filesystem::copy_file(plain_path, final_output_path, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                std::filesystem::remove(enc_path, ec);
                std::filesystem::remove(plain_path, ec);
                if (status_cb) {
                    status_cb(-13, ec.message().c_str(), user_data);
                }
                return -13;
            }
        }

        std::error_code ec;
        std::filesystem::remove(plain_path, ec);
        std::filesystem::remove(enc_path, ec);
    } else {
        std::string err;
        ResumableChunkStore fin_store;
        bool dummy_resumed = false;
        const bool expect_bundle = std::string_view(completed_manifest.file_name).ends_with(".karbpack");
        if (expect_bundle) {
            const auto completed_bin = session_dir / "completed.bin";
            if (!fin_store.open_or_resume(session_dir, completed_manifest, dummy_resumed, err) ||
                !fin_store.finalize_to(completed_bin, err)) {
                if (status_cb) {
                    status_cb(-14, err.c_str(), user_data);
                }
                return -14;
            }
            if (!is_karb_pack_bundle(completed_bin)) {
                std::error_code ec;
                std::filesystem::remove(completed_bin, ec);
                const std::string bundle_err = "Expected multi-file pack bundle header";
                if (status_cb) {
                    status_cb(-14, bundle_err.c_str(), user_data);
                }
                return -14;
            }
            if (!unpack_bundle_to_dir(completed_bin, pack_output_dir, {}, unpacked_files, err)) {
                std::error_code ec;
                std::filesystem::remove(completed_bin, ec);
                if (status_cb) {
                    status_cb(-14, err.c_str(), user_data);
                }
                return -14;
            }
            std::error_code ec;
            std::filesystem::remove(completed_bin, ec);
            completed_file_label = std::to_string(unpacked_files.size()) + " files";
            callback_output_path = pack_output_dir.string();
        } else {
            if (!fin_store.open_or_resume(session_dir, completed_manifest, dummy_resumed, err) ||
                !fin_store.finalize_to(final_output_path, err)) {
                if (status_cb) {
                    status_cb(-14, err.c_str(), user_data);
                }
                return -14;
            }
        }
    }

    {
        std::error_code cleanup_ec;
        std::filesystem::remove_all(session_dir, cleanup_ec);
    }

    // Notify Control Plane so both Seller and Buyer receive a live download_completed WS event.
    if (ensure_ws_connected()) {
        (void)send_ws_text(to_json(WsOutboundDownloadCompleted{
            .type = "download_completed",
            .receipt_id = parsed_receipt.receipt_id,
            .buyer_id = parsed_receipt.buyer_id,
            .seller_id = parsed_receipt.seller_id,
            .pack_id = pack_id,
            .file_name = completed_file_label,
        }));
    }

    if (status_cb) {
        status_cb(0, callback_output_path.c_str(), user_data);
    }
    return 0;
}

} // namespace p2p::core
