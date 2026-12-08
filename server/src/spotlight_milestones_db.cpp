#include "server/ledger_db.hpp"
#include "ledger_db_internal.hpp"

#include <blake3.h>
#include <glaze/json.hpp>
#include <libpq-fe.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
using db_internal::PgParam;
using db_internal::parse_f64;
using db_internal::parse_i64;
using db_internal::pg_cell_str;

namespace spotlight_detail {

struct HostedManifestPayload {
    std::string pack_id;
    std::int32_t track_index{0};
    std::string category;
    std::string title;
    std::string artist_id;
    std::string blake3_digest;
};

} // namespace spotlight_detail

namespace {

std::string to_lower_ascii_sm(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string blake3_hex(std::string_view data) {
    blake3_hasher hasher;
    blake3_hasher_init(&hasher);
    if (!data.empty()) {
        blake3_hasher_update(&hasher, data.data(), data.size());
    }
    std::array<std::uint8_t, BLAKE3_OUT_LEN> digest{};
    blake3_hasher_finalize(&hasher, digest.data(), digest.size());
    return bytes_to_hex(digest);
}

std::string ensure_hosted_cache_file(
    const std::string& hosted_dir,
    const std::string& category,
    const std::string& pack_id,
    std::int32_t track_index,
    const std::string& title,
    const std::string& artist_id) {
    if (hosted_dir.empty()) {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::path(hosted_dir) / category;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return {};
    }
    const std::string filename = pack_id + "_" + std::to_string(track_index) + ".kbt_hosted";
    const std::filesystem::path target = dir / filename;

    const std::string canonical = category + "|" + pack_id + "|" +
        std::to_string(track_index) + "|" + title + "|" + artist_id;
    const std::string digest = blake3_hex(canonical);

    spotlight_detail::HostedManifestPayload payload{
        .pack_id = pack_id,
        .track_index = track_index,
        .category = category,
        .title = title,
        .artist_id = artist_id,
        .blake3_digest = digest,
    };
    std::string json;
    if (glz::write_json(payload, json)) {
        return {};
    }

    std::ofstream ofs(target, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return {};
    }
    ofs.write(json.data(), static_cast<std::streamsize>(json.size()));
    ofs.close();
    return target.generic_string();
}

void remove_hosted_file_if_exists(const std::string& hosted_path) {
    if (hosted_path.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(hosted_path), ec);
}

struct AggregatedCandidate {
    std::string category;
    std::string pack_id;
    std::int32_t track_index{0};
    std::string title;
    std::string artist_id;
    double demand_score{0.0};
};

} // namespace

asio::awaitable<WishlistMutationResult> LedgerDb::add_wishlist(
    std::string user_id,
    std::string item_type,
    std::string pack_id,
    std::int32_t track_index) {
    WishlistMutationResult out{};
    const std::string norm_type = to_lower_ascii_sm(item_type);
    if (!is_valid_uuid(user_id) || !is_valid_uuid(pack_id) || track_index < 0 ||
        (norm_type != "song" && norm_type != "movie")) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id, pack_id, track_index >= 0, and item_type ('song'|'movie') are required";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto pack_q = co_await conn->async_exec_params(
        "SELECT seller_id::text FROM pack_listings WHERE pack_id = $1::uuid",
        {PgParam::text(pack_id)});
    if (pack_q.ok && PQntuples(pack_q.result.get()) > 0) {
        out.seller_id = pg_cell_str(pack_q.result.get(), 0, 0);
    }

    const auto ins = co_await conn->async_exec_params(
        "INSERT INTO wishlists (user_id, item_type, pack_id, track_index) "
        "VALUES ($1::uuid, $2, $3::uuid, $4::integer) "
        "ON CONFLICT (user_id, pack_id, track_index) DO NOTHING "
        "RETURNING id::text",
        {
            PgParam::text(user_id),
            PgParam::text(norm_type),
            PgParam::text(pack_id),
            PgParam::text(std::to_string(track_index)),
        });
    if (!ins.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = ins.error;
        release_connection(std::move(conn));
        co_return out;
    }

    out.newly_added = (PQntuples(ins.result.get()) > 0);
    if (out.newly_added) {
        (void)co_await conn->async_exec_params(
            "INSERT INTO spotlight_signals (signal_type, user_id, pack_id, track_index, weight) "
            "VALUES ('wishlist', $1::uuid, $2::uuid, $3::integer, 1)",
            {
                PgParam::text(user_id),
                PgParam::text(pack_id),
                PgParam::text(std::to_string(track_index)),
            });
    }

    const auto cnt_q = co_await conn->async_exec_params(
        "SELECT COUNT(*) FROM wishlists WHERE pack_id = $1::uuid AND track_index = $2::integer",
        {PgParam::text(pack_id), PgParam::text(std::to_string(track_index))});
    if (cnt_q.ok && PQntuples(cnt_q.result.get()) > 0) {
        out.wishlist_count = parse_i64(pg_cell_str(cnt_q.result.get(), 0, 0)).value_or(0);
    }

    out.wishlisted = true;
    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<WishlistMutationResult> LedgerDb::remove_wishlist(
    std::string user_id,
    std::string pack_id,
    std::int32_t track_index) {
    WishlistMutationResult out{};
    if (!is_valid_uuid(user_id) || !is_valid_uuid(pack_id) || track_index < 0) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id, pack_id, and track_index >= 0 are required";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto del = co_await conn->async_exec_params(
        "DELETE FROM wishlists WHERE user_id = $1::uuid AND pack_id = $2::uuid AND track_index = $3::integer",
        {
            PgParam::text(user_id),
            PgParam::text(pack_id),
            PgParam::text(std::to_string(track_index)),
        });
    if (!del.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = del.error;
        release_connection(std::move(conn));
        co_return out;
    }

    (void)co_await conn->async_exec_params(
        "DELETE FROM spotlight_signals "
        "WHERE signal_type = 'wishlist' AND user_id = $1::uuid AND pack_id = $2::uuid AND track_index = $3::integer",
        {
            PgParam::text(user_id),
            PgParam::text(pack_id),
            PgParam::text(std::to_string(track_index)),
        });

    const auto cnt_q = co_await conn->async_exec_params(
        "SELECT COUNT(*) FROM wishlists WHERE pack_id = $1::uuid AND track_index = $2::integer",
        {PgParam::text(pack_id), PgParam::text(std::to_string(track_index))});
    if (cnt_q.ok && PQntuples(cnt_q.result.get()) > 0) {
        out.wishlist_count = parse_i64(pg_cell_str(cnt_q.result.get(), 0, 0)).value_or(0);
    }

    out.wishlisted = false;
    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<UserWishlistsResult> LedgerDb::list_user_wishlists(std::string user_id) {
    UserWishlistsResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT item_type, pack_id::text, track_index, "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM wishlists WHERE user_id = $1::uuid ORDER BY created_at DESC",
        {PgParam::text(user_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.items.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.items.push_back(WishlistItemRecord{
            .item_type = pg_cell_str(q.result.get(), i, 0),
            .pack_id = pg_cell_str(q.result.get(), i, 1),
            .track_index = static_cast<std::int32_t>(
                parse_i64(pg_cell_str(q.result.get(), i, 2)).value_or(0)),
            .created_at_utc = pg_cell_str(q.result.get(), i, 3),
        });
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<SpotlightSignalResult> LedgerDb::record_spotlight_signal(
    std::string signal_type,
    std::string user_id,
    std::string pack_id,
    std::int32_t track_index,
    std::int32_t weight) {
    SpotlightSignalResult out{};
    const std::string norm_sig = to_lower_ascii_sm(signal_type);
    if (!is_valid_uuid(user_id) || !is_valid_uuid(pack_id) || track_index < 0 || weight <= 0 ||
        (norm_sig != "wishlist" && norm_sig != "preview_complete" && norm_sig != "purchase")) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid spotlight signal input";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    if (norm_sig == "preview_complete") {
        const auto dedup = co_await conn->async_exec_params(
            "SELECT 1 FROM spotlight_signals "
            "WHERE signal_type = 'preview_complete' AND user_id = $1::uuid "
            "  AND pack_id = $2::uuid AND track_index = $3::integer "
            "  AND created_at >= NOW() - INTERVAL '24 hours' LIMIT 1",
            {
                PgParam::text(user_id),
                PgParam::text(pack_id),
                PgParam::text(std::to_string(track_index)),
            });
        if (dedup.ok && PQntuples(dedup.result.get()) > 0) {
            out.status = LedgerStatus::Ok;
            out.recorded = false;
            out.deduplicated = true;
            release_connection(std::move(conn));
            co_return out;
        }
    }

    const auto ins = co_await conn->async_exec_params(
        "INSERT INTO spotlight_signals (signal_type, user_id, pack_id, track_index, weight) "
        "VALUES ($1, $2::uuid, $3::uuid, $4::integer, $5::integer)",
        {
            PgParam::text(norm_sig),
            PgParam::text(user_id),
            PgParam::text(pack_id),
            PgParam::text(std::to_string(track_index)),
            PgParam::text(std::to_string(weight)),
        });
    if (!ins.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = ins.error;
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.recorded = true;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<SpotlightRecomputeResult> LedgerDb::recompute_spotlight_charts(
    std::string hosted_dir,
    std::int32_t top_songs,
    std::int32_t top_movies,
    std::int64_t grace_seconds) {
    SpotlightRecomputeResult out{};
    const std::int32_t songs_cap = std::max<std::int32_t>(1, top_songs);
    const std::int32_t movies_cap = std::max<std::int32_t>(1, top_movies);
    const std::int64_t safe_grace = std::max<std::int64_t>(0, grace_seconds);

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    // 1. Aggregate rolling 7-day exponentially decayed demand scores per (pack_id, track_index).
    const auto q = co_await conn->async_exec(
        "SELECT "
        "    CASE WHEN pl.media_type = 'MOVIE' THEN 'movie' ELSE 'song' END AS category, "
        "    s.pack_id::text, "
        "    s.track_index, "
        "    CASE "
        "        WHEN s.track_index >= 0 AND s.track_index < COALESCE(array_length(pl.track_names, 1), 0) "
        "             AND pl.track_names[s.track_index + 1] <> '' "
        "        THEN pl.track_names[s.track_index + 1] "
        "        ELSE pl.title "
        "    END AS item_title, "
        "    pl.seller_id::text, "
        "    SUM(s.weight::double precision * EXP(-0.25 * GREATEST(0.0, EXTRACT(EPOCH FROM (NOW() - s.created_at)) / 86400.0))) AS demand_score "
        "FROM spotlight_signals s "
        "JOIN pack_listings pl ON pl.pack_id = s.pack_id "
        "WHERE pl.is_trailer = FALSE "
        "  AND s.created_at >= NOW() - INTERVAL '7 days' "
        "GROUP BY 1, 2, 3, 4, 5 "
        "HAVING SUM(s.weight::double precision * EXP(-0.25 * GREATEST(0.0, EXTRACT(EPOCH FROM (NOW() - s.created_at)) / 86400.0))) > 0.0 "
        "ORDER BY 1 ASC, demand_score DESC, 2 ASC, 3 ASC");

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    std::vector<AggregatedCandidate> song_candidates;
    std::vector<AggregatedCandidate> movie_candidates;
    const int n = PQntuples(q.result.get());
    for (int i = 0; i < n; ++i) {
        AggregatedCandidate cand{};
        cand.category = pg_cell_str(q.result.get(), i, 0);
        cand.pack_id = pg_cell_str(q.result.get(), i, 1);
        cand.track_index = static_cast<std::int32_t>(
            parse_i64(pg_cell_str(q.result.get(), i, 2)).value_or(0));
        cand.title = pg_cell_str(q.result.get(), i, 3);
        cand.artist_id = pg_cell_str(q.result.get(), i, 4);
        cand.demand_score = parse_f64(pg_cell_str(q.result.get(), i, 5)).value_or(0.0);
        if (cand.category == "movie") {
            if (static_cast<std::int32_t>(movie_candidates.size()) < movies_cap) {
                movie_candidates.push_back(std::move(cand));
            }
        } else {
            if (static_cast<std::int32_t>(song_candidates.size()) < songs_cap) {
                song_candidates.push_back(std::move(cand));
            }
        }
    }

    // 2. Load existing spotlight_chart rows to compute previous_rank and detect evictions.
    struct ExistingRow {
        std::string id;
        std::string category;
        std::int32_t rank{0};
        std::string pack_id;
        std::int32_t track_index{0};
        std::string serving_mode;
        std::string hosted_path;
    };
    std::unordered_map<std::string, ExistingRow> existing_map;
    const auto ex_q = co_await conn->async_exec(
        "SELECT id::text, category, rank, pack_id::text, track_index, serving_mode, hosted_path "
        "FROM spotlight_chart");
    if (ex_q.ok) {
        const int en = PQntuples(ex_q.result.get());
        for (int i = 0; i < en; ++i) {
            ExistingRow er{};
            er.id = pg_cell_str(ex_q.result.get(), i, 0);
            er.category = pg_cell_str(ex_q.result.get(), i, 1);
            er.rank = static_cast<std::int32_t>(parse_i64(pg_cell_str(ex_q.result.get(), i, 2)).value_or(0));
            er.pack_id = pg_cell_str(ex_q.result.get(), i, 3);
            er.track_index = static_cast<std::int32_t>(parse_i64(pg_cell_str(ex_q.result.get(), i, 4)).value_or(0));
            er.serving_mode = pg_cell_str(ex_q.result.get(), i, 5);
            er.hosted_path = pg_cell_str(ex_q.result.get(), i, 6);
            const std::string key = er.category + "|" + er.pack_id + "|" + std::to_string(er.track_index);
            existing_map.emplace(key, std::move(er));
        }
    }

    std::unordered_map<std::string, bool> active_keys;
    auto upsert_category = [&](const std::vector<AggregatedCandidate>& list,
                               std::vector<SpotlightChartItemRecord>& dest) -> asio::awaitable<void> {
        for (std::size_t idx = 0; idx < list.size(); ++idx) {
            const auto& c = list[idx];
            const std::int32_t new_rank = static_cast<std::int32_t>(idx) + 1;
            const std::string key = c.category + "|" + c.pack_id + "|" + std::to_string(c.track_index);
            active_keys[key] = true;

            std::optional<std::int32_t> prev_rank;
            auto it = existing_map.find(key);
            if (it != existing_map.end() && it->second.rank > 0) {
                prev_rank = it->second.rank;
            }

            const std::string hosted_path = ensure_hosted_cache_file(
                hosted_dir, c.category, c.pack_id, c.track_index, c.title, c.artist_id);
            if (it == existing_map.end() || it->second.serving_mode != "KAARBIT_HOSTED") {
                out.newly_hosted_count++;
            }

            const auto up = co_await conn->async_exec_params(
                "INSERT INTO spotlight_chart "
                "(category, rank, previous_rank, pack_id, track_index, title, artist_id, "
                " demand_score, serving_mode, hosted_path, entered_at, grace_expires_at, updated_at) "
                "VALUES ($1, $2::integer, $3::integer, $4::uuid, $5::integer, $6, $7::uuid, "
                "        $8::double precision, 'KAARBIT_HOSTED', $9, NOW(), NULL, NOW()) "
                "ON CONFLICT (category, pack_id, track_index) DO UPDATE SET "
                "  previous_rank = CASE WHEN spotlight_chart.rank > 0 THEN spotlight_chart.rank ELSE spotlight_chart.previous_rank END, "
                "  rank = EXCLUDED.rank, "
                "  title = EXCLUDED.title, "
                "  demand_score = EXCLUDED.demand_score, "
                "  serving_mode = 'KAARBIT_HOSTED', "
                "  hosted_path = EXCLUDED.hosted_path, "
                "  grace_expires_at = NULL, "
                "  updated_at = NOW()",
                {
                    PgParam::text(c.category),
                    PgParam::text(std::to_string(new_rank)),
                    prev_rank.has_value() ? PgParam::text(std::to_string(*prev_rank)) : PgParam::null_val(),
                    PgParam::text(c.pack_id),
                    PgParam::text(std::to_string(c.track_index)),
                    PgParam::text(c.title),
                    PgParam::text(c.artist_id),
                    PgParam::text(std::to_string(c.demand_score)),
                    PgParam::text(hosted_path),
                });
            if (!up.ok) {
                out.status = LedgerStatus::DatabaseError;
                out.error_message = "spotlight_chart upsert failed: " + up.error;
                co_return;
            }

            SpotlightChartItemRecord rec{};
            rec.category = c.category;
            rec.rank = new_rank;
            rec.previous_rank = prev_rank;
            rec.is_new = !prev_rank.has_value();
            rec.rank_delta = prev_rank.has_value() ? (*prev_rank - new_rank) : 0;
            rec.pack_id = c.pack_id;
            rec.track_index = c.track_index;
            rec.title = c.title;
            rec.artist_id = c.artist_id;
            rec.demand_score = c.demand_score;
            rec.serving_mode = "KAARBIT_HOSTED";
            rec.hosted_path = hosted_path;
            dest.push_back(std::move(rec));
        }
        co_return;
    };

    co_await upsert_category(song_candidates, out.charting_songs);
    co_await upsert_category(movie_candidates, out.charting_movies);

    // 3. Items that dropped out of Top N enter 48h grace period before hosted copy purge.
    for (const auto& [key, er] : existing_map) {
        if (active_keys.find(key) == active_keys.end() && er.rank > 0) {
            (void)co_await conn->async_exec_params(
                "UPDATE spotlight_chart "
                "SET previous_rank = rank, rank = 0, "
                "    grace_expires_at = COALESCE(grace_expires_at, NOW() + make_interval(secs => $2::double precision)), "
                "    updated_at = NOW() "
                "WHERE id = $1::uuid",
                {
                    PgParam::text(er.id),
                    PgParam::text(std::to_string(safe_grace)),
                });
        }
    }

    // 4. Evict expired grace items and purge KAARBIT_HOSTED files.
    const auto exp_q = co_await conn->async_exec(
        "SELECT id::text, hosted_path FROM spotlight_chart "
        "WHERE grace_expires_at IS NOT NULL AND grace_expires_at <= NOW()");
    if (exp_q.ok) {
        const int en = PQntuples(exp_q.result.get());
        for (int i = 0; i < en; ++i) {
            const std::string id = pg_cell_str(exp_q.result.get(), i, 0);
            const std::string hp = pg_cell_str(exp_q.result.get(), i, 1);
            remove_hosted_file_if_exists(hp);
            (void)co_await conn->async_exec_params(
                "UPDATE spotlight_chart "
                "SET serving_mode = 'CREATOR_DIRECT', hosted_path = '', grace_expires_at = NULL, "
                "    rank = 0, updated_at = NOW() "
                "WHERE id = $1::uuid",
                {PgParam::text(id)});
            out.evicted_count++;
        }
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<SpotlightChartQueryResult> LedgerDb::get_spotlight_chart(
    std::string category,
    std::string viewer_user_id,
    std::int32_t cap) {
    SpotlightChartQueryResult out{};
    const std::string norm_cat = (to_lower_ascii_sm(category) == "movie")
        ? std::string("movie")
        : std::string("song");
    out.category = norm_cat;
    out.cap = std::max<std::int32_t>(1, cap);

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const bool has_viewer = is_valid_uuid(viewer_user_id);
    const auto q = co_await conn->async_exec_params(
        "SELECT "
        "    sc.id::text, "
        "    sc.category, "
        "    sc.rank, "
        "    sc.previous_rank, "
        "    sc.pack_id::text, "
        "    sc.track_index, "
        "    sc.title, "
        "    pl.title, "
        "    sc.artist_id::text, "
        "    COALESCE(NULLIF(pl.artist, ''), COALESCE(u.display_name, 'Creator')), "
        "    pl.media_type, "
        "    pl.price_cents, "
        "    COALESCE(pl.cover_art_b64, ''), "
        "    COALESCE(pl.trailer_pack_id::text, ''), "
        "    COALESCE(pl.preview_track_rel_path, ''), "
        "    sc.demand_score, "
        "    sc.serving_mode, "
        "    sc.hosted_path, "
        "    (SELECT COUNT(*) FROM wishlists w WHERE w.pack_id = sc.pack_id AND w.track_index = sc.track_index) AS wishlist_count, "
        "    CASE WHEN $3::uuid IS NOT NULL AND EXISTS ("
        "        SELECT 1 FROM wishlists w2 WHERE w2.user_id = $3::uuid AND w2.pack_id = sc.pack_id AND w2.track_index = sc.track_index"
        "    ) THEN TRUE ELSE FALSE END AS is_wishlisted, "
        "    to_char(sc.entered_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "    COALESCE(to_char(sc.grace_expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), "
        "    to_char(sc.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM spotlight_chart sc "
        "JOIN pack_listings pl ON pl.pack_id = sc.pack_id "
        "LEFT JOIN users u ON u.id = sc.artist_id "
        "WHERE sc.category = $1 AND sc.rank >= 1 "
        "ORDER BY sc.rank ASC "
        "LIMIT $2::integer",
        {
            PgParam::text(norm_cat),
            PgParam::text(std::to_string(out.cap)),
            has_viewer ? PgParam::text(viewer_user_id) : PgParam::null_val(),
        });

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.items.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        SpotlightChartItemRecord rec{};
        rec.id = pg_cell_str(q.result.get(), i, 0);
        rec.category = pg_cell_str(q.result.get(), i, 1);
        rec.rank = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 2)).value_or(0));
        const std::string prev_str = pg_cell_str(q.result.get(), i, 3);
        if (!prev_str.empty()) {
            rec.previous_rank = static_cast<std::int32_t>(parse_i64(prev_str).value_or(0));
            rec.rank_delta = *rec.previous_rank - rec.rank;
            rec.is_new = false;
        } else {
            rec.is_new = true;
            rec.rank_delta = 0;
        }
        rec.pack_id = pg_cell_str(q.result.get(), i, 4);
        rec.track_index = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 5)).value_or(0));
        rec.title = pg_cell_str(q.result.get(), i, 6);
        rec.album_title = pg_cell_str(q.result.get(), i, 7);
        rec.artist_id = pg_cell_str(q.result.get(), i, 8);
        rec.artist_name = pg_cell_str(q.result.get(), i, 9);
        rec.media_type = pg_cell_str(q.result.get(), i, 10);
        rec.price_cents = parse_i64(pg_cell_str(q.result.get(), i, 11)).value_or(0);
        rec.cover_art_b64 = pg_cell_str(q.result.get(), i, 12);
        rec.trailer_pack_id = pg_cell_str(q.result.get(), i, 13);
        rec.preview_track_rel_path = pg_cell_str(q.result.get(), i, 14);
        rec.demand_score = parse_f64(pg_cell_str(q.result.get(), i, 15)).value_or(0.0);
        rec.serving_mode = pg_cell_str(q.result.get(), i, 16);
        rec.hosted_path = pg_cell_str(q.result.get(), i, 17);
        rec.wishlist_count = parse_i64(pg_cell_str(q.result.get(), i, 18)).value_or(0);
        rec.is_wishlisted = (pg_cell_str(q.result.get(), i, 19) == "t");
        rec.entered_at_utc = pg_cell_str(q.result.get(), i, 20);
        rec.grace_expires_at_utc = pg_cell_str(q.result.get(), i, 21);
        rec.updated_at_utc = pg_cell_str(q.result.get(), i, 22);
        out.items.push_back(std::move(rec));
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<std::optional<std::string>> LedgerDb::get_hosted_spotlight_path(
    std::string pack_id,
    std::int32_t track_index) {
    if (!is_valid_uuid(pack_id) || track_index < 0) {
        co_return std::nullopt;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return std::nullopt;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT hosted_path FROM spotlight_chart "
        "WHERE pack_id = $1::uuid AND track_index = $2::integer "
        "  AND serving_mode = 'KAARBIT_HOSTED' AND hosted_path <> '' "
        "LIMIT 1",
        {PgParam::text(pack_id), PgParam::text(std::to_string(track_index))});
    release_connection(std::move(conn));

    if (!q.ok || PQntuples(q.result.get()) == 0) {
        co_return std::nullopt;
    }
    co_return pg_cell_str(q.result.get(), 0, 0);
}

asio::awaitable<CreatorSpotlightStatusResult> LedgerDb::get_creator_spotlight_status(
    std::string creator_id,
    std::int32_t top_songs,
    std::int32_t top_movies) {
    CreatorSpotlightStatusResult out{};
    out.creator_id = creator_id;
    if (!is_valid_uuid(creator_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    auto fetch_threshold = [&](const char* category, std::int32_t cap) -> asio::awaitable<double> {
        const auto tq = co_await conn->async_exec_params(
            "SELECT demand_score FROM spotlight_chart "
            "WHERE category = $1 AND rank >= 1 ORDER BY rank ASC",
            {PgParam::text(category)});
        if (!tq.ok || PQntuples(tq.result.get()) < cap) {
            co_return 1.0;
        }
        co_return std::max(
            1.0,
            parse_f64(pg_cell_str(tq.result.get(), cap - 1, 0)).value_or(1.0));
    };

    const double song_threshold = co_await fetch_threshold("song", std::max<std::int32_t>(1, top_songs));
    const double movie_threshold = co_await fetch_threshold("movie", std::max<std::int32_t>(1, top_movies));

    const auto q = co_await conn->async_exec_params(
        "WITH scores AS ("
        "    SELECT "
        "        s.pack_id, s.track_index, "
        "        SUM(s.weight::double precision * EXP(-0.25 * GREATEST(0.0, EXTRACT(EPOCH FROM (NOW() - s.created_at)) / 86400.0))) AS score "
        "    FROM spotlight_signals s "
        "    WHERE s.created_at >= NOW() - INTERVAL '7 days' "
        "    GROUP BY s.pack_id, s.track_index"
        ") "
        "SELECT "
        "    CASE WHEN pl.media_type = 'MOVIE' THEN 'movie' ELSE 'song' END AS category, "
        "    pl.pack_id::text, "
        "    COALESCE(sc.track_index, COALESCE(scores.track_index, 0)) AS track_idx, "
        "    COALESCE(NULLIF(sc.title, ''), pl.title) AS title, "
        "    COALESCE(scores.score, 0.0) AS demand_score, "
        "    COALESCE(sc.rank, 0) AS current_rank, "
        "    COALESCE(sc.serving_mode, 'CREATOR_DIRECT') AS serving_mode, "
        "    (SELECT COUNT(*) FROM wishlists w WHERE w.pack_id = pl.pack_id "
        "       AND w.track_index = COALESCE(sc.track_index, COALESCE(scores.track_index, 0))) AS wishlist_count "
        "FROM pack_listings pl "
        "LEFT JOIN scores ON scores.pack_id = pl.pack_id "
        "LEFT JOIN spotlight_chart sc ON sc.pack_id = pl.pack_id "
        "    AND sc.track_index = COALESCE(scores.track_index, 0) "
        "WHERE pl.seller_id = $1::uuid AND pl.is_trailer = FALSE "
        "ORDER BY current_rank DESC, demand_score DESC, pl.created_at DESC "
        "LIMIT 10",
        {PgParam::text(creator_id)});

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.items.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        CreatorSpotlightTrackStatus item{};
        item.category = pg_cell_str(q.result.get(), i, 0);
        item.pack_id = pg_cell_str(q.result.get(), i, 1);
        item.track_index = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 2)).value_or(0));
        item.title = pg_cell_str(q.result.get(), i, 3);
        item.demand_score = parse_f64(pg_cell_str(q.result.get(), i, 4)).value_or(0.0);
        item.current_rank = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 5)).value_or(0));
        item.serving_mode = pg_cell_str(q.result.get(), i, 6);
        item.wishlist_count = parse_i64(pg_cell_str(q.result.get(), i, 7)).value_or(0);
        item.cap = (item.category == "movie") ? top_movies : top_songs;
        item.threshold_score = (item.category == "movie") ? movie_threshold : song_threshold;
        item.gap_to_top_n = (item.current_rank >= 1)
            ? 0.0
            : std::max(0.0, item.threshold_score - item.demand_score);
        out.items.push_back(std::move(item));
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<UnlockMilestoneResult> LedgerDb::try_unlock_milestone(
    std::string creator_id,
    std::string milestone_key,
    std::string metadata_json) {
    UnlockMilestoneResult out{};
    if (!is_valid_uuid(creator_id) || milestone_key.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id UUID and milestone_key are required";
        co_return out;
    }
    if (metadata_json.empty()) {
        metadata_json = "{}";
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "INSERT INTO creator_milestones (creator_id, milestone_key, metadata_json) "
        "VALUES ($1::uuid, $2, $3) "
        "ON CONFLICT (creator_id, milestone_key) DO NOTHING "
        "RETURNING id::text, creator_id::text, milestone_key, metadata_json, "
        "to_char(unlocked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
        {
            PgParam::text(creator_id),
            PgParam::text(milestone_key),
            PgParam::text(metadata_json),
        });
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    if (PQntuples(q.result.get()) > 0) {
        out.newly_unlocked = true;
        out.milestone = MilestoneRecord{
            .id = pg_cell_str(q.result.get(), 0, 0),
            .creator_id = pg_cell_str(q.result.get(), 0, 1),
            .milestone_key = pg_cell_str(q.result.get(), 0, 2),
            .metadata_json = pg_cell_str(q.result.get(), 0, 3),
            .unlocked_at_utc = pg_cell_str(q.result.get(), 0, 4),
        };
    }

    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<MilestonesListResult> LedgerDb::get_uncelebrated_milestones(std::string creator_id) {
    MilestonesListResult out{};
    if (!is_valid_uuid(creator_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT id::text, creator_id::text, milestone_key, metadata_json, "
        "to_char(unlocked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM creator_milestones "
        "WHERE creator_id = $1::uuid AND celebrated_at IS NULL "
        "ORDER BY unlocked_at ASC",
        {PgParam::text(creator_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.milestones.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.milestones.push_back(MilestoneRecord{
            .id = pg_cell_str(q.result.get(), i, 0),
            .creator_id = pg_cell_str(q.result.get(), i, 1),
            .milestone_key = pg_cell_str(q.result.get(), i, 2),
            .metadata_json = pg_cell_str(q.result.get(), i, 3),
            .unlocked_at_utc = pg_cell_str(q.result.get(), i, 4),
        });
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<LedgerStatus> LedgerDb::mark_milestone_celebrated(
    std::string milestone_id,
    std::string creator_id) {
    if (!is_valid_uuid(milestone_id) || !is_valid_uuid(creator_id)) {
        co_return LedgerStatus::InvalidInput;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return LedgerStatus::DatabaseError;
    }

    const auto q = co_await conn->async_exec_params(
        "UPDATE creator_milestones SET celebrated_at = COALESCE(celebrated_at, NOW()) "
        "WHERE id = $1::uuid AND creator_id = $2::uuid RETURNING id::text",
        {PgParam::text(milestone_id), PgParam::text(creator_id)});
    release_connection(std::move(conn));

    if (!q.ok) {
        co_return LedgerStatus::DatabaseError;
    }
    co_return (PQntuples(q.result.get()) > 0) ? LedgerStatus::Ok : LedgerStatus::NotFound;
}

asio::awaitable<bool> LedgerDb::mark_milestone_emailed(std::string milestone_id) {
    if (!is_valid_uuid(milestone_id)) {
        co_return false;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return false;
    }

    const auto q = co_await conn->async_exec_params(
        "UPDATE creator_milestones SET emailed_at = COALESCE(emailed_at, NOW()) WHERE id = $1::uuid",
        {PgParam::text(milestone_id)});
    release_connection(std::move(conn));
    co_return q.ok;
}

asio::awaitable<CreatorMilestoneStats> LedgerDb::get_creator_milestone_stats(std::string creator_id) {
    CreatorMilestoneStats out{};
    if (!is_valid_uuid(creator_id)) {
        out.error_message = "creator_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const std::string payable_code = "CREATOR_PAYABLE_" + creator_id;
    const auto q = co_await conn->async_exec_params(
        "SELECT "
        "    (SELECT COUNT(*) FROM receipts WHERE seller_id = $1::uuid AND is_trailer = FALSE), "
        "    (SELECT COUNT(*) FROM payouts WHERE creator_id = $1::uuid AND status = 'PAID'), "
        "    (SELECT COUNT(*) FROM wishlists w JOIN pack_listings pl ON pl.pack_id = w.pack_id WHERE pl.seller_id = $1::uuid), "
        "    (SELECT COALESCE(-SUM(ll.amount_cents), 0) FROM ledger_lines ll "
        "     JOIN accounts a ON a.id = ll.account_id WHERE a.code = $2 AND ll.amount_cents < 0)",
        {PgParam::text(creator_id), PgParam::text(payable_code)});
    release_connection(std::move(conn));

    if (!q.ok || PQntuples(q.result.get()) == 0) {
        out.error_message = q.error.empty() ? "Failed to query milestone stats" : q.error;
        co_return out;
    }

    out.ok = true;
    out.verified_sales_count = parse_i64(pg_cell_str(q.result.get(), 0, 0)).value_or(0);
    out.paid_payout_count = parse_i64(pg_cell_str(q.result.get(), 0, 1)).value_or(0);
    out.total_wishlist_count = parse_i64(pg_cell_str(q.result.get(), 0, 2)).value_or(0);
    out.total_payable_cents = parse_i64(pg_cell_str(q.result.get(), 0, 3)).value_or(0);
    co_return out;
}

} // namespace control_plane
