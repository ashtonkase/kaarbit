#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace control_plane {

struct IpBanEntry {
    std::string network;
    std::string reason;
    std::int64_t expires_at_unix{0}; // 0 = permanent
    bool active{true};
};

struct UserBanEntry {
    std::string user_id;
    std::string reason;
    std::int64_t expires_at_unix{0}; // 0 = permanent
    bool active{true};
};

class BanCache {
public:
    static std::optional<std::string> normalize_cidr(std::string_view input);
    static std::string normalize_ip(std::string_view ip_str);

    bool is_ip_banned(std::string_view ip_str, std::string* out_reason = nullptr) const;
    bool is_user_banned(std::string_view user_id, std::string* out_reason = nullptr) const;

    void upsert_ip_ban(IpBanEntry entry);
    void remove_ip_ban(std::string_view network);

    void upsert_user_ban(UserBanEntry entry);
    void remove_user_ban(std::string_view user_id);

    void replace_all(std::vector<IpBanEntry> ip_bans, std::vector<UserBanEntry> user_bans);

private:
    struct ParsedIpBan {
        IpBanEntry entry;
        bool is_v4{true};
        std::uint32_t v4_net{0};
        std::uint32_t v4_mask{0};
        std::uint8_t v6_net[16]{};
        std::uint8_t prefix_len{0};
    };

    static std::optional<ParsedIpBan> parse_ip_ban(IpBanEntry entry);

    mutable std::mutex mu_;
    std::vector<ParsedIpBan> ip_bans_;
    std::unordered_map<std::string, UserBanEntry> user_bans_;
};

} // namespace control_plane
