#include "server/ban_cache.hpp"

#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/address_v4.hpp>
#include <boost/asio/ip/address_v6.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace control_plane {

namespace {

std::int64_t unix_now_seconds() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1);
    }
    return sv;
}

std::uint32_t make_v4_mask(std::uint8_t prefix_len) noexcept {
    if (prefix_len == 0U) {
        return 0U;
    }
    if (prefix_len >= 32U) {
        return 0xFFFFFFFFU;
    }
    return 0xFFFFFFFFU << (32U - prefix_len);
}

bool match_v6_prefix(
    const std::array<std::uint8_t, 16>& addr,
    const std::uint8_t (&net)[16],
    std::uint8_t prefix_len) noexcept {
    const std::size_t full_bytes = prefix_len / 8U;
    const std::uint8_t rem_bits = static_cast<std::uint8_t>(prefix_len % 8U);
    for (std::size_t i = 0; i < full_bytes && i < 16U; ++i) {
        if (addr[i] != net[i]) {
            return false;
        }
    }
    if (rem_bits > 0U && full_bytes < 16U) {
        const std::uint8_t mask = static_cast<std::uint8_t>(0xFFU << (8U - rem_bits));
        if ((addr[full_bytes] & mask) != (net[full_bytes] & mask)) {
            return false;
        }
    }
    return true;
}

bool is_expired(std::int64_t expires_at_unix, std::int64_t now_unix) noexcept {
    return expires_at_unix > 0 && expires_at_unix <= now_unix;
}

} // namespace

std::string BanCache::normalize_ip(std::string_view ip_str) {
    ip_str = trim_ascii(ip_str);
    boost::system::error_code ec;
    const auto addr = boost::asio::ip::make_address(ip_str, ec);
    if (ec) {
        return std::string(ip_str);
    }
    if (addr.is_v6()) {
        const auto v6 = addr.to_v6();
        if (v6.is_v4_mapped()) {
            return boost::asio::ip::make_address_v4(boost::asio::ip::v4_mapped, v6).to_string();
        }
        return v6.to_string();
    }
    return addr.to_v4().to_string();
}

std::optional<std::string> BanCache::normalize_cidr(std::string_view input) {
    input = trim_ascii(input);
    if (input.empty()) {
        return std::nullopt;
    }

    const std::size_t slash = input.find('/');
    const std::string_view addr_part = (slash == std::string_view::npos) ? input : input.substr(0, slash);
    boost::system::error_code ec;
    auto addr = boost::asio::ip::make_address(addr_part, ec);
    if (ec) {
        return std::nullopt;
    }

    bool converted_from_v4_mapped = false;
    if (addr.is_v6() && addr.to_v6().is_v4_mapped()) {
        addr = boost::asio::ip::make_address_v4(boost::asio::ip::v4_mapped, addr.to_v6());
        converted_from_v4_mapped = true;
    }

    const int max_prefix = addr.is_v4() ? 32 : 128;
    int prefix = max_prefix;
    if (slash != std::string_view::npos) {
        const std::string_view prefix_part = input.substr(slash + 1U);
        if (prefix_part.empty()) {
            return std::nullopt;
        }
        const auto [ptr, p_ec] = std::from_chars(
            prefix_part.data(), prefix_part.data() + prefix_part.size(), prefix);
        if (p_ec != std::errc{} || ptr != prefix_part.data() + prefix_part.size()) {
            return std::nullopt;
        }
        if (converted_from_v4_mapped && prefix >= 96 && prefix <= 128) {
            prefix -= 96;
        }
        if (prefix < 0 || prefix > max_prefix) {
            return std::nullopt;
        }
    }

    if (addr.is_v4()) {
        const std::uint32_t mask = make_v4_mask(static_cast<std::uint8_t>(prefix));
        const std::uint32_t net = addr.to_v4().to_uint() & mask;
        const boost::asio::ip::address_v4 masked_v4(net);
        return masked_v4.to_string() + "/" + std::to_string(prefix);
    }

    auto bytes = addr.to_v6().to_bytes();
    const std::size_t full_bytes = static_cast<std::size_t>(prefix) / 8U;
    const std::uint8_t rem_bits = static_cast<std::uint8_t>(prefix % 8);
    if (full_bytes < 16U) {
        if (rem_bits > 0U) {
            const std::uint8_t mask = static_cast<std::uint8_t>(0xFFU << (8U - rem_bits));
            bytes[full_bytes] &= mask;
            for (std::size_t i = full_bytes + 1U; i < 16U; ++i) {
                bytes[i] = 0U;
            }
        } else {
            for (std::size_t i = full_bytes; i < 16U; ++i) {
                bytes[i] = 0U;
            }
        }
    }
    const boost::asio::ip::address_v6 masked_v6(bytes);
    return masked_v6.to_string() + "/" + std::to_string(prefix);
}

std::optional<BanCache::ParsedIpBan> BanCache::parse_ip_ban(IpBanEntry entry) {
    const auto canonical = normalize_cidr(entry.network);
    if (!canonical) {
        return std::nullopt;
    }
    entry.network = *canonical;

    const std::size_t slash = entry.network.find('/');
    const std::string_view addr_sv = std::string_view(entry.network).substr(0, slash);
    const std::string_view prefix_sv = std::string_view(entry.network).substr(slash + 1U);

    int prefix = 32;
    (void)std::from_chars(prefix_sv.data(), prefix_sv.data() + prefix_sv.size(), prefix);

    boost::system::error_code ec;
    const auto addr = boost::asio::ip::make_address(addr_sv, ec);
    if (ec) {
        return std::nullopt;
    }

    ParsedIpBan parsed{};
    parsed.entry = std::move(entry);
    parsed.prefix_len = static_cast<std::uint8_t>(prefix);
    if (addr.is_v4()) {
        parsed.is_v4 = true;
        parsed.v4_mask = make_v4_mask(parsed.prefix_len);
        parsed.v4_net = addr.to_v4().to_uint() & parsed.v4_mask;
    } else {
        parsed.is_v4 = false;
        const auto bytes = addr.to_v6().to_bytes();
        std::memcpy(parsed.v6_net, bytes.data(), 16U);
    }
    return parsed;
}

bool BanCache::is_ip_banned(std::string_view ip_str, std::string* out_reason) const {
    ip_str = trim_ascii(ip_str);
    if (ip_str.empty()) {
        return false;
    }

    boost::system::error_code ec;
    auto addr = boost::asio::ip::make_address(ip_str, ec);
    if (ec) {
        return false;
    }
    if (addr.is_v6() && addr.to_v6().is_v4_mapped()) {
        addr = boost::asio::ip::make_address_v4(boost::asio::ip::v4_mapped, addr.to_v6());
    }

    const std::int64_t now = unix_now_seconds();
    std::lock_guard lock(mu_);
    for (const auto& item : ip_bans_) {
        if (!item.entry.active || is_expired(item.entry.expires_at_unix, now)) {
            continue;
        }
        if (addr.is_v4() && item.is_v4) {
            if ((addr.to_v4().to_uint() & item.v4_mask) == item.v4_net) {
                if (out_reason) {
                    *out_reason = item.entry.reason;
                }
                return true;
            }
        } else if (addr.is_v6() && !item.is_v4) {
            if (match_v6_prefix(addr.to_v6().to_bytes(), item.v6_net, item.prefix_len)) {
                if (out_reason) {
                    *out_reason = item.entry.reason;
                }
                return true;
            }
        }
    }
    return false;
}

bool BanCache::is_user_banned(std::string_view user_id, std::string* out_reason) const {
    if (user_id.empty()) {
        return false;
    }
    const std::string key = to_lower_ascii(trim_ascii(user_id));
    const std::int64_t now = unix_now_seconds();

    std::lock_guard lock(mu_);
    const auto it = user_bans_.find(key);
    if (it == user_bans_.end()) {
        return false;
    }
    if (!it->second.active || is_expired(it->second.expires_at_unix, now)) {
        return false;
    }
    if (out_reason) {
        *out_reason = it->second.reason;
    }
    return true;
}

void BanCache::upsert_ip_ban(IpBanEntry entry) {
    auto parsed = parse_ip_ban(std::move(entry));
    if (!parsed) {
        return;
    }
    std::lock_guard lock(mu_);
    for (auto& existing : ip_bans_) {
        if (existing.entry.network == parsed->entry.network) {
            existing = std::move(*parsed);
            return;
        }
    }
    ip_bans_.push_back(std::move(*parsed));
}

void BanCache::remove_ip_ban(std::string_view network) {
    const auto canonical = normalize_cidr(network);
    if (!canonical) {
        return;
    }
    std::lock_guard lock(mu_);
    ip_bans_.erase(
        std::remove_if(ip_bans_.begin(), ip_bans_.end(), [&](const ParsedIpBan& b) {
            return b.entry.network == *canonical;
        }),
        ip_bans_.end());
}

void BanCache::upsert_user_ban(UserBanEntry entry) {
    if (entry.user_id.empty()) {
        return;
    }
    const std::string key = to_lower_ascii(trim_ascii(entry.user_id));
    entry.user_id = key;
    std::lock_guard lock(mu_);
    user_bans_[key] = std::move(entry);
}

void BanCache::remove_user_ban(std::string_view user_id) {
    if (user_id.empty()) {
        return;
    }
    const std::string key = to_lower_ascii(trim_ascii(user_id));
    std::lock_guard lock(mu_);
    user_bans_.erase(key);
}

void BanCache::replace_all(std::vector<IpBanEntry> ip_bans, std::vector<UserBanEntry> user_bans) {
    std::vector<ParsedIpBan> parsed_ips;
    parsed_ips.reserve(ip_bans.size());
    for (auto& item : ip_bans) {
        if (!item.active) {
            continue;
        }
        if (auto parsed = parse_ip_ban(std::move(item))) {
            parsed_ips.push_back(std::move(*parsed));
        }
    }

    std::unordered_map<std::string, UserBanEntry> mapped_users;
    mapped_users.reserve(user_bans.size());
    for (auto& u : user_bans) {
        if (!u.active || u.user_id.empty()) {
            continue;
        }
        const std::string key = to_lower_ascii(trim_ascii(u.user_id));
        u.user_id = key;
        mapped_users[key] = std::move(u);
    }

    std::lock_guard lock(mu_);
    ip_bans_ = std::move(parsed_ips);
    user_bans_ = std::move(mapped_users);
}

} // namespace control_plane
