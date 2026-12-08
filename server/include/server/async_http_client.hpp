#pragma once

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/beast/http/verb.hpp>

#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace control_plane {

struct OutboundHttpResponse {
    bool transport_ok{false};
    int status_code{0};
    std::string body;
    std::string error_message;
};

boost::asio::awaitable<OutboundHttpResponse> async_http_request(
    boost::asio::any_io_executor executor,
    boost::beast::http::verb method,
    std::string url,
    std::string body = {},
    std::vector<std::pair<std::string, std::string>> headers = {},
    std::chrono::seconds timeout = std::chrono::seconds{15});

} // namespace control_plane
