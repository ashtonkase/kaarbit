#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace desktop {

struct PackManifest {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::int64_t price_cents{1000};
    std::string description;
};

struct OnlinePackEntry {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::int64_t price_cents{1000};
    std::string file_name;
};

struct OnlineStoreEntry {
    std::string store_id;
    std::string seller_id;
    std::string peer_id;
    std::int64_t last_heartbeat_unix{0};
    std::vector<OnlinePackEntry> packs;
};

struct OnlineStoresApiResponse {
    std::vector<OnlineStoreEntry> stores;
};

struct WalletBalanceInfo {
    std::string user_id;
    std::int64_t wallet_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t relay_earnings_cents{0};
};

struct ReceiptTokenDto {
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::int64_t issued_at_unix{0};
    std::string signature_hex;
    std::string public_key_hex;
};

struct BuyApiRequest {
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::string fx_rate_ngn{"1600.0000"};
};

struct BuyApiResponse {
    ReceiptTokenDto receipt_token;
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct PaddleTopupApiRequest {
    std::string event_id;
    std::string event_type{"transaction.completed"};
    std::string buyer_id;
    std::int64_t amount_cents{0};
    std::string fx_rate_ngn{"1600.0000"};
};

struct PaddleTopupApiResponse {
    std::string status;
    std::string journal_entry_id;
    std::string buyer_id;
    std::int64_t balance_cents{0};
    bool idempotent_replay{false};
};

struct ApiErrorPayload {
    std::string error;
    std::string detail;
};

struct MountedPackView {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::int64_t price_cents{1000};
    std::filesystem::path folder_path;
};

struct PullProgressState {
    bool active{false};
    std::string pack_id;
    std::uint32_t chunks_done{0};
    std::uint32_t chunks_total{0};
    int status_code{0};
    std::string status_message;
    std::string final_path;
    bool succeeded{false};
    bool failed{false};
};

struct LibraryTrack {
    std::string pack_id;
    std::string file_name;
    std::filesystem::path full_path;
    std::uint64_t size_bytes{0};
};

struct WatermarkCheckResult {
    bool checked{false};
    bool verified{false};
    std::string file_path;
    std::string receipt_id;
    std::string detail;
};

struct RelayStats {
    bool enabled{false};
    std::uint32_t max_upload_kbps{2000};
    std::uint32_t max_cache_gb{5};
    std::size_t cached_blobs{0};
    std::uint64_t cached_bytes{0};
};

inline std::string format_usd_cents(std::int64_t cents) {
    const bool negative = cents < 0;
    const std::uint64_t abs_cents = negative
        ? static_cast<std::uint64_t>(-(cents + 1)) + 1ULL
        : static_cast<std::uint64_t>(cents);
    const std::uint64_t dollars = abs_cents / 100ULL;
    const std::uint64_t rem = abs_cents % 100ULL;
    std::string out;
    out.reserve(16);
    if (negative) {
        out.push_back('-');
    }
    out.push_back('$');
    out.append(std::to_string(dollars));
    out.push_back('.');
    if (rem < 10ULL) {
        out.push_back('0');
    }
    out.append(std::to_string(rem));
    return out;
}

} // namespace desktop
