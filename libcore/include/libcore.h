#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CoreNode CoreNode;

typedef enum {
    CORE_ROLE_BUYER  = 0,
    CORE_ROLE_SELLER = 1,
    CORE_ROLE_RELAY  = 2 // PC-only opt-in seeding
} CoreRole;

typedef void (*CoreProgressCb)(const char* pack_id, uint32_t chunks_done, uint32_t chunks_total, void* user_data);
typedef void (*CoreStatusCb)(int status_code, const char* message, void* user_data);
typedef void (*CoreEventCb)(const char* event_type, const char* json_payload, void* user_data);

CoreNode* core_create(const char* control_plane_ws_url, const char* auth_jwt, const char* storage_dir);
void      core_destroy(CoreNode* node);
void      core_set_event_callback(CoreNode* node, CoreEventCb cb, void* user_data);
int       core_set_download_dir(CoreNode* node, const char* download_dir);
int       core_connect_presence(CoreNode* node);

// Seller Mode (PC Only)
int core_seller_mount_folder(CoreNode* node, const char* pack_id, const char* folder_path);
int core_seller_unmount_pack(CoreNode* node, const char* pack_id);
int core_seller_set_store_meta(CoreNode* node, const char* store_name, const char* store_icon_b64);
int core_seller_set_store_open(CoreNode* node, int is_open);

// Buyer Mode (PC & Android)
int core_buyer_pull_pack(CoreNode* node, const char* pack_id, const uint8_t* receipt_token, size_t token_len,
                         CoreProgressCb progress_cb, CoreStatusCb status_cb, void* user_data);

// Relay Mode (PC Only, Opt-In)
int core_relay_configure(CoreNode* node, int enabled, uint32_t max_upload_kbps, uint64_t max_cache_bytes);

// Provenance / Watermark Verification & Embedding (Audio & Video)
int core_verify_watermark(const char* media_file_path, char* out_receipt_id_buf, size_t buf_len);
int core_embed_media_watermark(const char* input_media_path, const char* output_media_path, const char* receipt_id_uuid);
int core_verify_pcm16_watermark(const int16_t* samples, size_t frame_count, uint16_t channels, char* out_receipt_id_buf, size_t buf_len);
int core_verify_watermark_tag(const char* tag_value, char* out_receipt_id_buf, size_t buf_len);

// Node Telemetry
uint32_t    core_get_active_connections(CoreNode* node);
const char* core_get_peer_id(CoreNode* node);

#ifdef __cplusplus
}
#endif
