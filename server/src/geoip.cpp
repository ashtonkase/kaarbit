#include "server/geoip.hpp"

#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/address_v4.hpp>
#include <boost/asio/ip/address_v6.hpp>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <maxminddb.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace control_plane {

namespace {

bool is_local_or_private_v4(const boost::asio::ip::address_v4& v4) noexcept {
    if (v4.is_loopback() || v4.is_unspecified() || v4.is_multicast()) {
        return true;
    }
    const std::uint32_t ip = v4.to_uint();
    // 10.0.0.0/8
    if ((ip & 0xFF000000U) == 0x0A000000U) {
        return true;
    }
    // 172.16.0.0/12
    if ((ip & 0xFFF00000U) == 0xAC100000U) {
        return true;
    }
    // 192.168.0.0/16
    if ((ip & 0xFFFF0000U) == 0xC0A80000U) {
        return true;
    }
    // 169.254.0.0/16 (link-local)
    if ((ip & 0xFFFF0000U) == 0xA9FE0000U) {
        return true;
    }
    return false;
}

bool is_local_or_private_ip(std::string_view ip_str, std::string& normalized_ip) {
    boost::system::error_code ec;
    auto addr = boost::asio::ip::make_address(ip_str, ec);
    if (ec) {
        normalized_ip = std::string(ip_str);
        return false;
    }
    if (addr.is_v6()) {
        const auto v6 = addr.to_v6();
        if (v6.is_v4_mapped()) {
            const auto v4 = boost::asio::ip::make_address_v4(boost::asio::ip::v4_mapped, v6);
            normalized_ip = v4.to_string();
            return is_local_or_private_v4(v4);
        }
        normalized_ip = v6.to_string();
        if (v6.is_loopback() || v6.is_unspecified() || v6.is_link_local() || v6.is_multicast()) {
            return true;
        }
        const auto bytes = v6.to_bytes();
        // fc00::/7 (Unique Local Addresses)
        if ((bytes[0] & 0xFEU) == 0xFCU) {
            return true;
        }
        return false;
    }

    const auto v4 = addr.to_v4();
    normalized_ip = v4.to_string();
    return is_local_or_private_v4(v4);
}

std::string map_continent_code(std::string_view code) {
    if (code == "NA") {
        return "North America";
    }
    if (code == "SA") {
        return "South America";
    }
    if (code == "EU") {
        return "Europe";
    }
    if (code == "AF") {
        return "Africa";
    }
    if (code == "AS") {
        return "Asia";
    }
    if (code == "OC") {
        return "Oceania";
    }
    if (code == "AN") {
        return "Antarctica";
    }
    return "UNKNOWN";
}

std::string extract_mmdb_utf8(MMDB_entry_s* entry, const char* const* path) {
    MMDB_entry_data_s data{};
    const int status = MMDB_aget_value(entry, &data, path);
    if (status == MMDB_SUCCESS && data.has_data && data.type == MMDB_DATA_TYPE_UTF8_STRING &&
        data.utf8_string != nullptr && data.data_size > 0U) {
        return std::string(data.utf8_string, data.data_size);
    }
    return {};
}

} // namespace

struct GeoIpService::Impl {
    MMDB_s mmdb{};
    bool loaded{false};

    ~Impl() {
        if (loaded) {
            MMDB_close(&mmdb);
            loaded = false;
        }
    }
};

GeoIpService::GeoIpService(std::string mmdb_path)
    : impl_(std::make_unique<Impl>()) {
    if (!mmdb_path.empty()) {
        const int rc = MMDB_open(mmdb_path.c_str(), MMDB_MODE_MMAP, &impl_->mmdb);
        if (rc == MMDB_SUCCESS) {
            impl_->loaded = true;
        }
    }
}

GeoIpService::~GeoIpService() = default;
GeoIpService::GeoIpService(GeoIpService&&) noexcept = default;
GeoIpService& GeoIpService::operator=(GeoIpService&&) noexcept = default;

bool GeoIpService::is_loaded() const noexcept {
    return impl_ && impl_->loaded;
}

GeoLookupResult GeoIpService::lookup_ip(std::string_view ip_str) const {
    if (ip_str.empty()) {
        return GeoLookupResult{"UNKNOWN", "UNKNOWN"};
    }

    std::string normalized_ip;
    if (is_local_or_private_ip(ip_str, normalized_ip)) {
        return GeoLookupResult{"Local", "LOCAL"};
    }

    if (!impl_ || !impl_->loaded) {
        return GeoLookupResult{"UNKNOWN", "UNKNOWN"};
    }

    int gai_err = 0;
    int mmdb_err = 0;
    MMDB_lookup_result_s res = MMDB_lookup_string(&impl_->mmdb, normalized_ip.c_str(), &gai_err, &mmdb_err);
    if (gai_err != 0 || mmdb_err != MMDB_SUCCESS || !res.found_entry) {
        return GeoLookupResult{"UNKNOWN", "UNKNOWN"};
    }

    const char* const country_path[] = {"country", "iso_code", nullptr};
    const char* const continent_path[] = {"continent", "code", nullptr};

    std::string country_code = extract_mmdb_utf8(&res.entry, country_path);
    if (country_code.empty()) {
        country_code = "UNKNOWN";
    }
    const std::string continent_code = extract_mmdb_utf8(&res.entry, continent_path);
    std::string region = map_continent_code(continent_code);
    if (region == "UNKNOWN" && country_code != "UNKNOWN") {
        region = country_code;
    }

    return GeoLookupResult{
        .region = std::move(region),
        .country_code = std::move(country_code),
    };
}

} // namespace control_plane
