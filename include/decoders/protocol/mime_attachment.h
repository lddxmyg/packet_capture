#ifndef MIME_ATTACHMENT_H
#define MIME_ATTACHMENT_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIME_MAX_ATTACHMENTS 16
#define MIME_MAX_FILENAME    256

typedef struct {
    char filename[MIME_MAX_FILENAME];
    char content_type[128];
    char encoding[32];
    uint8_t* decoded_data;
    size_t decoded_size;
    bool decoder_invoked;
    char sub_decoder_protocol[16];  // 子解码器协议名
} MimeAttachment;

typedef struct {
    MimeAttachment attachments[MIME_MAX_ATTACHMENTS];
    uint32_t attachment_count;
    int caller_category;  // 调用方的内存分类（如 MEM_CATEGORY_SMTP_DECODER）
} MimeContext;

// Public API
size_t mime_base64_decode(const char* input, size_t input_len, uint8_t* output, size_t output_cap);
size_t mime_qp_decode(const char* input, size_t input_len, uint8_t* output, size_t output_cap);
void mime_parse_body(MimeContext* ctx, const uint8_t* body, size_t body_len);
void mime_decode_attachments(MimeContext* ctx);
void mime_cleanup_attachments(MimeContext* ctx);

#ifdef __cplusplus
}
#endif

#endif /* MIME_ATTACHMENT_H */
