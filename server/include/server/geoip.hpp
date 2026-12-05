#pragma once

#include <memory>
#include <string>
#include <string_view>

namespace control_plane {

struct GeoLookupResult {
    std::string region{"UNKNOWN"};
    std::string country_code{"UNKNOWN"};
};

class GeoIpService {
public:
    explicit GeoIpService(std::string mmdb_path = {});
    ~GeoIpService();

    GeoIpService(const GeoIpService&) = delete;
    GeoIpService& operator=(const GeoIpService&) = delete;
    GeoIpService(GeoIpService&&) noexcept;
    GeoIpService& operator=(GeoIpService&&) noexcept;

    bool is_loaded() const noexcept;
    GeoLookupResult lookup_ip(std::string_view ip_str) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace control_plane
