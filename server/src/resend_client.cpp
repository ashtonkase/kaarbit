#include "server/resend_client.hpp"

#include "server/async_http_client.hpp"

#include <glaze/json.hpp>

#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
namespace http = boost::beast::http;

namespace resend_detail {

struct MilestoneMetadata {
    int rank{0};
    std::string title;
    std::string pack_id;
    int tracks_charting{0};
    std::string amount_display;
};

struct ResendEmailPayload {
    std::string from;
    std::vector<std::string> to;
    std::string subject;
    std::string html;
};

} // namespace resend_detail

namespace {

using resend_detail::MilestoneMetadata;
using resend_detail::ResendEmailPayload;

std::string html_escape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 16U);
    for (const char c : input) {
        switch (c) {
            case '&': out.append("&amp;"); break;
            case '<': out.append("&lt;"); break;
            case '>': out.append("&gt;"); break;
            case '"': out.append("&quot;"); break;
            case '\'': out.append("&#39;"); break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

} // namespace

MilestoneEmailCopy build_milestone_email_copy(
    const std::string& artist_name,
    const std::string& milestone_key,
    const std::string& metadata_json) {
    MilestoneMetadata meta{};
    if (!metadata_json.empty()) {
        (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(meta, metadata_json);
    }

    const std::string display_artist = artist_name.empty() ? std::string("Creator") : artist_name;
    const std::string cta_base = meta.pack_id.empty()
        ? std::string("https://store.kaarbit.ng")
        : std::string("https://store.kaarbit.ng/?spotlight=1&pack=") + meta.pack_id;

    if (milestone_key == "RANK_ONE") {
        return MilestoneEmailCopy{
            .subject = "KAARBIT Spotlight: You hit #01 Overall!",
            .kicker = "SPOTLIGHT #01 OVERALL",
            .headline = "YOU HIT #01 ON KAARBIT SPOTLIGHT",
            .body_copy = display_artist + ", your release" +
                (meta.title.empty() ? std::string{} : (" \"" + meta.title + "\"")) +
                " reached #01 on the live Spotlight Charts. Free KAARBIT Hosting is active with 100% of your revenue split intact.",
            .cta_url = cta_base,
        };
    }
    if (milestone_key == "SPOTLIGHT_DEBUT") {
        const std::string rank_str = meta.rank > 0
            ? (meta.rank < 10 ? ("#0" + std::to_string(meta.rank)) : ("#" + std::to_string(meta.rank)))
            : std::string("TOP CHARTS");
        return MilestoneEmailCopy{
            .subject = "KAARBIT Spotlight Debut: You charted at " + rank_str + "!",
            .kicker = "SPOTLIGHT DEBUT",
            .headline = "YOU ENTERED THE SPOTLIGHT AT " + rank_str,
            .body_copy = display_artist + ", listeners pushed" +
                (meta.title.empty() ? std::string(" your release") : (" \"" + meta.title + "\"")) +
                " into the automatic Spotlight Charts. KAARBIT Hosting is now serving your drop directly from the edge while keeping 100% of your creator split.",
            .cta_url = cta_base,
        };
    }
    if (milestone_key == "ALBUM_TAKEOVER") {
        const int count = meta.tracks_charting > 0 ? meta.tracks_charting : 3;
        return MilestoneEmailCopy{
            .subject = "KAARBIT Album Takeover: " + std::to_string(count) + " tracks charting!",
            .kicker = "ALBUM TAKEOVER",
            .headline = std::to_string(count) + " TRACKS CHARTING SIMULTANEOUSLY",
            .body_copy = display_artist + ", " + std::to_string(count) +
                " individual tracks from your release are charting on KAARBIT Spotlight at the same time.",
            .cta_url = cta_base,
        };
    }
    if (milestone_key == "FIRST_PAYOUT") {
        return MilestoneEmailCopy{
            .subject = "KAARBIT Payout Settled: Your first autonomous payout arrived",
            .kicker = "FIRST PAYOUT SETTLED",
            .headline = "YOUR FIRST PAYOUT IS SETTLED",
            .body_copy = display_artist + ", your autonomous bank payout" +
                (meta.amount_display.empty() ? std::string{} : (" (" + meta.amount_display + ")")) +
                " has been settled directly to your verified bank account.",
            .cta_url = "https://store.kaarbit.ng",
        };
    }
    if (milestone_key == "FIRST_SALE") {
        return MilestoneEmailCopy{
            .subject = "KAARBIT Milestone: Your first verified sale!",
            .kicker = "FIRST VERIFIED SALE",
            .headline = "YOUR FIRST DIRECT SALE IS IN",
            .body_copy = display_artist + ", a supporter just purchased your release directly on KAARBIT.",
            .cta_url = cta_base,
        };
    }
    return MilestoneEmailCopy{
        .subject = "KAARBIT Creator Milestone Unlocked: " + milestone_key,
        .kicker = "CREATOR MILESTONE",
        .headline = "NEW MILESTONE UNLOCKED: " + milestone_key,
        .body_copy = display_artist + ", you unlocked a new milestone on KAARBIT.",
        .cta_url = cta_base,
    };
}

std::string build_milestone_email_html(
    const std::string& artist_name,
    const MilestoneEmailCopy& copy) {
    (void)artist_name;
    std::string html;
    html.reserve(2048);
    html.append("<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\"/>");
    html.append("<title>");
    html.append(html_escape(copy.subject));
    html.append("</title></head>");
    html.append("<body style=\"margin:0;padding:32px 16px;background-color:#0E1012;color:#F4EEDB;");
    html.append("font-family:'Helvetica Neue',Helvetica,Arial,sans-serif;\">");
    html.append("<table role=\"presentation\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" ");
    html.append("style=\"max-width:580px;margin:0 auto;background-color:#161512;");
    html.append("border:1px solid rgba(244,238,219,0.22);border-top:4px solid #F4EEDB;border-radius:14px;\">");
    html.append("<tr><td style=\"padding:32px 28px;\">");
    html.append("<div style=\"font-size:11px;font-weight:800;letter-spacing:2.2px;color:#B8B2A2;margin-bottom:12px;\">");
    html.append("KAARBIT &bull; ");
    html.append(html_escape(copy.kicker));
    html.append("</div>");
    html.append("<h1 style=\"margin:0 0 16px 0;font-size:32px;line-height:1.05;font-weight:900;");
    html.append("letter-spacing:-0.8px;color:#F4EEDB;text-transform:uppercase;\">");
    html.append(html_escape(copy.headline));
    html.append("</h1>");
    html.append("<p style=\"margin:0 0 24px 0;font-size:15px;line-height:1.6;color:#D8D2C2;\">");
    html.append(html_escape(copy.body_copy));
    html.append("</p>");
    html.append("<a href=\"");
    html.append(html_escape(copy.cta_url));
    html.append("\" style=\"display:inline-block;padding:13px 22px;background-color:#F4EEDB;");
    html.append("color:#0E1012;text-decoration:none;font-weight:900;font-size:14px;");
    html.append("letter-spacing:0.6px;border-radius:8px;text-transform:uppercase;\">");
    html.append("Open on store.kaarbit.ng");
    html.append("</a>");
    html.append("<div style=\"margin-top:28px;padding-top:16px;border-top:1px solid rgba(244,238,219,0.12);");
    html.append("font-size:12px;color:#8E887A;\">");
    html.append("Direct-from-Creator Music &amp; Film &bull; store.kaarbit.ng");
    html.append("</div>");
    html.append("</td></tr></table></body></html>");
    return html;
}

asio::awaitable<ResendSendResult> send_milestone_email(
    asio::any_io_executor executor,
    const ServerConfig& config,
    std::string recipient_email,
    std::string artist_name,
    std::string milestone_key,
    std::string metadata_json) {
    if (config.resend_api_key.empty() || recipient_email.empty()) {
        std::clog << "[resend] Skipping milestone email (" << milestone_key
                  << ") — RESEND_API_KEY or recipient email not configured.\n";
        co_return ResendSendResult{
            .ok = true,
            .skipped = true,
        };
    }

    const MilestoneEmailCopy copy =
        build_milestone_email_copy(artist_name, milestone_key, metadata_json);
    const std::string html = build_milestone_email_html(artist_name, copy);

    ResendEmailPayload payload{
        .from = config.resend_from_email.empty()
            ? std::string("milestones@kaarbit.ng")
            : config.resend_from_email,
        .to = {std::move(recipient_email)},
        .subject = copy.subject,
        .html = html,
    };

    std::string json_body;
    if (glz::write_json(payload, json_body)) {
        co_return ResendSendResult{
            .ok = false,
            .error_message = "Failed to serialize Resend email JSON",
        };
    }

    std::string base = config.resend_api_base_url.empty()
        ? std::string("https://api.resend.com")
        : config.resend_api_base_url;
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }

    const OutboundHttpResponse res = co_await async_http_request(
        std::move(executor),
        http::verb::post,
        base + "/emails",
        std::move(json_body),
        {{"Authorization", "Bearer " + config.resend_api_key}});

    if (!res.transport_ok) {
        co_return ResendSendResult{
            .ok = false,
            .error_message = res.error_message,
        };
    }

    const bool http_ok = (res.status_code >= 200 && res.status_code < 300);
    co_return ResendSendResult{
        .ok = http_ok,
        .skipped = false,
        .status_code = res.status_code,
        .error_message = http_ok ? std::string{} : ("Resend HTTP " + std::to_string(res.status_code)),
    };
}

} // namespace control_plane
