#pragma once

#include "server/config.hpp"

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>

#include <string>

namespace control_plane {

struct ResendSendResult {
    bool ok{false};
    bool skipped{false};
    int status_code{0};
    std::string error_message;
};

struct MilestoneEmailCopy {
    std::string subject;
    std::string kicker;
    std::string headline;
    std::string body_copy;
    std::string cta_url;
};

MilestoneEmailCopy build_milestone_email_copy(
    const std::string& artist_name,
    const std::string& milestone_key,
    const std::string& metadata_json);

std::string build_milestone_email_html(
    const std::string& artist_name,
    const MilestoneEmailCopy& copy);

boost::asio::awaitable<ResendSendResult> send_milestone_email(
    boost::asio::any_io_executor executor,
    const ServerConfig& config,
    std::string recipient_email,
    std::string artist_name,
    std::string milestone_key,
    std::string metadata_json);

} // namespace control_plane
