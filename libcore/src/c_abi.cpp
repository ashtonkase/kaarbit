#include "libcore.h"

#include "p2p_session.hpp"
#include "watermark.hpp"

#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <string>

struct CoreNode {
    std::shared_ptr<p2p::core::NodeEngine> engine;
};

extern "C" {

CoreNode* core_create(const char* control_plane_ws_url, const char* auth_jwt, const char* storage_dir) {
    if (!control_plane_ws_url || !storage_dir || control_plane_ws_url[0] == '\0' || storage_dir[0] == '\0') {
        return nullptr;
    }
    try {
        auto* node = new CoreNode{};
        node->engine = std::make_shared<p2p::core::NodeEngine>(
            std::string(control_plane_ws_url),
            auth_jwt ? std::string(auth_jwt) : std::string(),
            std::filesystem::path(storage_dir));
        return node;
    } catch (...) {
        return nullptr;
    }
}

void core_destroy(CoreNode* node) {
    if (!node) {
        return;
    }
    try {
        if (node->engine) {
            node->engine->shutdown();
            node->engine.reset();
        }
    } catch (...) {
    }
    delete node;
}

void core_set_event_callback(CoreNode* node, CoreEventCb cb, void* user_data) {
    if (!node || !node->engine) {
        return;
    }
    try {
        node->engine->set_event_callback(cb, user_data);
    } catch (...) {
    }
}

int core_set_download_dir(CoreNode* node, const char* download_dir) {
    if (!node || !node->engine) {
        return -1;
    }
    try {
        return node->engine->set_download_dir(
            download_dir ? std::filesystem::path(download_dir) : std::filesystem::path{});
    } catch (...) {
        return -99;
    }
}

int core_connect_presence(CoreNode* node) {
    if (!node || !node->engine) {
        return -1;
    }
    try {
        return node->engine->connect_presence();
    } catch (...) {
        return -99;
    }
}

int core_seller_mount_folder(CoreNode* node, const char* pack_id, const char* folder_path) {
    if (!node || !node->engine || !pack_id || !folder_path) {
        return -1;
    }
    try {
        return node->engine->seller_mount_folder(std::string(pack_id), std::filesystem::path(folder_path));
    } catch (...) {
        return -99;
    }
}

int core_seller_unmount_pack(CoreNode* node, const char* pack_id) {
    if (!node || !node->engine || !pack_id) {
        return -1;
    }
    try {
        return node->engine->seller_unmount_pack(std::string(pack_id));
    } catch (...) {
        return -99;
    }
}

int core_seller_set_store_meta(CoreNode* node, const char* store_name, const char* store_icon_b64) {
    if (!node || !node->engine) {
        return -1;
    }
    try {
        return node->engine->seller_set_store_meta(
            store_name ? std::string(store_name) : std::string(),
            store_icon_b64 ? std::string(store_icon_b64) : std::string());
    } catch (...) {
        return -99;
    }
}

int core_seller_set_store_open(CoreNode* node, int is_open) {
    if (!node || !node->engine) {
        return -1;
    }
    try {
        return node->engine->seller_set_store_open(is_open != 0);
    } catch (...) {
        return -99;
    }
}

int core_buyer_pull_pack(
    CoreNode* node,
    const char* pack_id,
    const uint8_t* receipt_token,
    size_t token_len,
    CoreProgressCb progress_cb,
    CoreStatusCb status_cb,
    void* user_data) {
    if (!node || !node->engine || !pack_id || !receipt_token || token_len == 0U) {
        return -1;
    }
    try {
        return node->engine->buyer_pull_pack(
            std::string(pack_id),
            receipt_token,
            token_len,
            progress_cb,
            status_cb,
            user_data);
    } catch (...) {
        return -99;
    }
}

int core_relay_configure(CoreNode* node, int enabled, uint32_t max_upload_kbps, uint64_t max_cache_bytes) {
    if (!node || !node->engine) {
        return -1;
    }
    try {
        return node->engine->relay_configure(enabled != 0, max_upload_kbps, max_cache_bytes);
    } catch (...) {
        return -99;
    }
}

int core_verify_watermark(const char* media_file_path, char* out_receipt_id_buf, size_t buf_len) {
    if (!media_file_path || !out_receipt_id_buf || buf_len < 37U) {
        return -1;
    }
    try {
        std::string extracted_uuid;
        std::string err;
        if (!p2p::core::extract_media_watermark(std::filesystem::path(media_file_path), extracted_uuid, err)) {
            return -2;
        }
        if (extracted_uuid.size() + 1U > buf_len) {
            return -3;
        }
        std::memcpy(out_receipt_id_buf, extracted_uuid.c_str(), extracted_uuid.size() + 1U);
        return 0;
    } catch (...) {
        return -99;
    }
}

int core_embed_media_watermark(const char* input_media_path, const char* output_media_path, const char* receipt_id_uuid) {
    if (!input_media_path || !output_media_path || !receipt_id_uuid) {
        return -1;
    }
    try {
        std::string err;
        if (!p2p::core::embed_media_watermark(
                std::filesystem::path(input_media_path),
                std::filesystem::path(output_media_path),
                std::string_view(receipt_id_uuid),
                err)) {
            return -2;
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

int core_verify_pcm16_watermark(
    const int16_t* samples,
    size_t frame_count,
    uint16_t channels,
    char* out_receipt_id_buf,
    size_t buf_len) {
    if (!samples || frame_count == 0U || channels == 0U || !out_receipt_id_buf || buf_len < 37U) {
        return -1;
    }
    try {
        std::string extracted_uuid;
        std::string err;
        if (!p2p::core::extract_pcm16_watermark(samples, frame_count, channels, extracted_uuid, err)) {
            return -2;
        }
        if (extracted_uuid.size() + 1U > buf_len) {
            return -3;
        }
        std::memcpy(out_receipt_id_buf, extracted_uuid.c_str(), extracted_uuid.size() + 1U);
        return 0;
    } catch (...) {
        return -99;
    }
}

int core_verify_watermark_tag(const char* tag_value, char* out_receipt_id_buf, size_t buf_len) {
    if (!tag_value || !out_receipt_id_buf || buf_len < 37U) {
        return -1;
    }
    try {
        std::string extracted_uuid;
        if (!p2p::core::verify_watermark_metadata_tag(std::string_view(tag_value), extracted_uuid)) {
            return -2;
        }
        if (extracted_uuid.size() + 1U > buf_len) {
            return -3;
        }
        std::memcpy(out_receipt_id_buf, extracted_uuid.c_str(), extracted_uuid.size() + 1U);
        return 0;
    } catch (...) {
        return -99;
    }
}

uint32_t core_get_active_connections(CoreNode* node) {
    if (!node || !node->engine) {
        return 0U;
    }
    try {
        return node->engine->active_connections();
    } catch (...) {
        return 0U;
    }
}

const char* core_get_peer_id(CoreNode* node) {
    if (!node || !node->engine) {
        return "";
    }
    return node->engine->peer_id().c_str();
}

} // extern "C"
