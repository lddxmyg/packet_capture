#include "decoders/protocol/mime_attachment.h"
#include "decoders/decoders.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

// Base64 lookup table
static const uint8_t b64_table[256] = {
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255, 62,255,255,255, 63,
     52, 53, 54, 55, 56, 57, 58, 59, 60, 61,255,255,255,  0,255,255,
    255,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,
     15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,255,255,255,255,255,
    255, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
     41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255
};

// Extension -> decoder factory mapping
static const struct { const char* ext; DecoderFactoryFunc factory; } g_mime_ext_decoder_map[] = {
    {".jpg",  jpeg_decoder_create}, {".jpeg", jpeg_decoder_create},
    {".png",  png_decoder_create},  {".gif",  gif_decoder_create},
    {".bmp",  bmp_decoder_create},  {".tiff", tiff_decoder_create},
    {".webp", webp_decoder_create}, {".svg",  svg_decoder_create},
    {".ico",  ico_decoder_create},  {".heic", heic_decoder_create},
    {".mp3",  mp3_decoder_create},  {".wav",  wav_decoder_create},
    {".flac", flac_decoder_create}, {".aac",  aac_decoder_create},
    {".ogg",  ogg_decoder_create},  {".m4a",  m4a_decoder_create},
    {".wma",  wma_decoder_create},  {".amr",  amr_decoder_create},
    {".mp4",  mp4_decoder_create},  {".avi",  avi_decoder_create},
    {".mov",  mov_decoder_create},  {".mkv",  mkv_decoder_create},
    {".flv",  flv_decoder_create},  {".wmv",  wmv_decoder_create},
    {".mpeg", mpeg_decoder_create}, {".rmvb", rmvb_decoder_create},
    {".webm", webm_decoder_create},
    {NULL, NULL}
};

// ============================================================
// Internal helpers
// ============================================================

static const char* mime_strcasestr(const char* haystack, const char* needle) {
    if (!haystack || !needle) return NULL;
    size_t nlen = strlen(needle);
    if (nlen == 0) return haystack;
    for (const char* p = haystack; *p; p++) {
        if (tolower((unsigned char)*p) == tolower((unsigned char)*needle)) {
            bool match = true;
            for (size_t i = 1; i < nlen; i++) {
                if (!p[i] || tolower((unsigned char)p[i]) != tolower((unsigned char)needle[i])) {
                    match = false;
                    break;
                }
            }
            if (match) return p;
        }
    }
    return NULL;
}

static void mime_extract_filename(const char* header_block, char* out, size_t out_size) {
    out[0] = '\0';
    const char* p = mime_strcasestr(header_block, "filename");
    if (!p) return;
    p += 8;
    if (*p == '*') p++;
    if (*p == '=') p++;
    const char* tick = strchr(p, '\'');
    if (tick) {
        const char* tick2 = strchr(tick + 1, '\'');
        if (tick2) p = tick2 + 1;
    }
    if (*p == '"') {
        p++;
        const char* end = strchr(p, '"');
        if (end) {
            size_t len = (size_t)(end - p);
            if (len >= out_size) len = out_size - 1;
            memcpy(out, p, len);
            out[len] = '\0';
        }
    } else {
        size_t len = 0;
        while (p[len] && p[len] != ';' && p[len] != ' ' && p[len] != '\r' && p[len] != '\n') len++;
        if (len >= out_size) len = out_size - 1;
        memcpy(out, p, len);
        out[len] = '\0';
    }
}

static void mime_extract_encoding(const char* header_block, char* out, size_t out_size) {
    out[0] = '\0';
    const char* p = mime_strcasestr(header_block, "content-transfer-encoding:");
    if (!p) return;
    p += 26;
    while (*p == ' ' || *p == '\t') p++;
    size_t len = 0;
    while (p[len] && p[len] != '\r' && p[len] != '\n' && p[len] != ';') len++;
    if (len >= out_size) len = out_size - 1;
    memcpy(out, p, len);
    out[len] = '\0';
    for (size_t i = 0; i < len; i++) out[i] = (char)tolower((unsigned char)out[i]);
}

static DecoderFactoryFunc mime_find_decoder_by_ext(const char* filename) {
    if (!filename) return NULL;
    const char* dot = strrchr(filename, '.');
    if (!dot) return NULL;

    char ext_lower[16] = {0};
    size_t ext_len = strlen(dot);
    if (ext_len >= sizeof(ext_lower)) ext_len = sizeof(ext_lower) - 1;
    for (size_t i = 0; i < ext_len; i++) {
        ext_lower[i] = (char)tolower((unsigned char)dot[i]);
    }

    for (size_t i = 0; g_mime_ext_decoder_map[i].ext != NULL; i++) {
        if (strcmp(ext_lower, g_mime_ext_decoder_map[i].ext) == 0) {
            return g_mime_ext_decoder_map[i].factory;
        }
    }
    return NULL;
}

static void mime_process_part(MimeContext* ctx, const char* part_start, size_t part_len) {
    if (ctx->attachment_count >= MIME_MAX_ATTACHMENTS) return;

    const char* body = NULL;
    size_t header_len = 0;
    for (size_t i = 0; i + 3 < part_len; i++) {
        if (part_start[i] == '\r' && part_start[i+1] == '\n' &&
            part_start[i+2] == '\r' && part_start[i+3] == '\n') {
            header_len = i;
            body = part_start + i + 4;
            break;
        }
    }
    if (!body) return;

    size_t body_len = part_len - (size_t)(body - part_start);

    char* header_buf = (char*)DEC_MALLOC_CAT(header_len + 1, ctx->caller_category);
    if (!header_buf) return;
    memcpy(header_buf, part_start, header_len);
    header_buf[header_len] = '\0';

    char filename[MIME_MAX_FILENAME] = {0};
    mime_extract_filename(header_buf, filename, sizeof(filename));
    if (filename[0] == '\0') {
        DEC_FREE_CAT(header_buf);
        return;
    }

    char encoding[32] = {0};
    mime_extract_encoding(header_buf, encoding, sizeof(encoding));
    DEC_FREE_CAT(header_buf);

    MimeAttachment* att = &ctx->attachments[ctx->attachment_count];
    strncpy(att->filename, filename, MIME_MAX_FILENAME - 1);
    strncpy(att->encoding, encoding, sizeof(att->encoding) - 1);
    att->decoded_data = NULL;
    att->decoded_size = 0;
    att->decoder_invoked = false;
    att->sub_decoder_protocol[0] = '\0';

    // 提取 Content-Type
    att->content_type[0] = '\0';
    {
        char* ct_hdr = (char*)DEC_MALLOC_CAT(header_len + 1, ctx->caller_category);
        if (ct_hdr) {
            memcpy(ct_hdr, part_start, header_len);
            ct_hdr[header_len] = '\0';
            const char* ct = mime_strcasestr(ct_hdr, "content-type:");
            if (ct) {
                ct += 13;
                while (*ct == ' ' || *ct == '\t') ct++;
                size_t ct_len = 0;
                while (ct[ct_len] && ct[ct_len] != ';' && ct[ct_len] != '\r' && ct[ct_len] != '\n') ct_len++;
                if (ct_len >= sizeof(att->content_type)) ct_len = sizeof(att->content_type) - 1;
                memcpy(att->content_type, ct, ct_len);
                att->content_type[ct_len] = '\0';
            }
            DEC_FREE_CAT(ct_hdr);
        }
    }

    if (strcmp(encoding, "base64") == 0) {
        size_t max_decoded = (body_len * 3) / 4 + 4;
        att->decoded_data = (uint8_t*)DEC_MALLOC_CAT(max_decoded, ctx->caller_category);
        if (att->decoded_data) {
            att->decoded_size = mime_base64_decode(body, body_len, att->decoded_data, max_decoded);
        }
    } else if (strcmp(encoding, "quoted-printable") == 0) {
        att->decoded_data = (uint8_t*)DEC_MALLOC_CAT(body_len + 1, ctx->caller_category);
        if (att->decoded_data) {
            att->decoded_size = mime_qp_decode(body, body_len, att->decoded_data, body_len + 1);
        }
    } else {
        att->decoded_data = (uint8_t*)DEC_MALLOC_CAT(body_len, ctx->caller_category);
        if (att->decoded_data) {
            memcpy(att->decoded_data, body, body_len);
            att->decoded_size = body_len;
        }
    }

    ctx->attachment_count++;
}

static void mime_decode_single(MimeAttachment* att) {
    if (!att || !att->decoded_data || att->decoded_size == 0) return;
    if (att->decoder_invoked) return;

    DecoderFactoryFunc factory = mime_find_decoder_by_ext(att->filename);
    if (!factory) return;

    Decoder* sub = factory();
    if (!sub) return;

    if (sub->init && sub->init(sub)) {
        uint8_t out_buf[4096];
        sub->decode(sub, att->decoded_data, att->decoded_size, true, out_buf, sizeof(out_buf));
        att->decoder_invoked = true;

        const char* proto = sub->get_protocol ? sub->get_protocol(sub) : "unknown";
        strncpy(att->sub_decoder_protocol, proto, sizeof(att->sub_decoder_protocol) - 1);
        att->sub_decoder_protocol[sizeof(att->sub_decoder_protocol) - 1] = '\0';

        LANG_PRINT("  [MIME] Decoded '%s' via %s decoder (%zu bytes)\n",
                   "  [MIME] 已解码 '%s'，使用 %s 解码器 (%zu 字节)\n",
                   att->filename, proto, att->decoded_size);
    }

    decoder_destroy(sub);
}

// ============================================================
// Public API
// ============================================================

size_t mime_base64_decode(const char* input, size_t input_len, uint8_t* output, size_t output_cap) {
    size_t out_pos = 0;
    uint32_t accum = 0;
    int bits = 0;

    for (size_t i = 0; i < input_len && out_pos < output_cap; i++) {
        uint8_t ch = (uint8_t)input[i];
        if (ch == '=' || ch == '\r' || ch == '\n' || ch == ' ' || ch == '\t') continue;
        uint8_t val = b64_table[ch];
        if (val == 255) continue;

        accum = (accum << 6) | val;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (out_pos < output_cap) {
                output[out_pos++] = (uint8_t)(accum >> bits) & 0xFF;
            }
        }
    }
    return out_pos;
}

size_t mime_qp_decode(const char* input, size_t input_len, uint8_t* output, size_t output_cap) {
    size_t out_pos = 0;

    for (size_t i = 0; i < input_len && out_pos < output_cap; i++) {
        if (input[i] == '=' && i + 2 < input_len) {
            if (input[i + 1] == '\r' && i + 2 < input_len && input[i + 2] == '\n') {
                i += 2;
                continue;
            }
            if (input[i + 1] == '\n') {
                i += 1;
                continue;
            }
            char hex[3] = { input[i + 1], input[i + 2], '\0' };
            unsigned int val = 0;
            if (sscanf(hex, "%02x", &val) == 1) {
                output[out_pos++] = (uint8_t)val;
                i += 2;
            } else {
                output[out_pos++] = (uint8_t)input[i];
            }
        } else {
            output[out_pos++] = (uint8_t)input[i];
        }
    }
    return out_pos;
}

void mime_parse_body(MimeContext* ctx, const uint8_t* body, size_t body_len) {
    ctx->attachment_count = 0;
    if (!body || body_len == 0) return;

    const char* mail = (const char*)body;

    // Find end of mail headers (first blank line)
    const char* header_end = NULL;
    for (size_t i = 0; i + 3 < body_len; i++) {
        if (mail[i] == '\r' && mail[i+1] == '\n' && mail[i+2] == '\r' && mail[i+3] == '\n') {
            header_end = mail + i;
            break;
        }
    }
    if (!header_end) return;

    size_t header_len = (size_t)(header_end - mail);

    char* hdr = (char*)DEC_MALLOC_CAT(header_len + 1, ctx->caller_category);
    if (!hdr) return;
    memcpy(hdr, mail, header_len);
    hdr[header_len] = '\0';

    const char* ct = mime_strcasestr(hdr, "content-type:");
    if (!ct) {
        DEC_FREE_CAT(hdr);
        return;
    }

    const char* mp = mime_strcasestr(ct, "multipart/");
    if (mp) {
        const char* bp = mime_strcasestr(ct, "boundary=");
        if (!bp) { DEC_FREE_CAT(hdr); return; }
        bp += 9;
        char boundary[256] = {0};
        if (*bp == '"') {
            bp++;
            const char* end = strchr(bp, '"');
            if (end) {
                size_t blen = (size_t)(end - bp);
                if (blen >= sizeof(boundary)) blen = sizeof(boundary) - 1;
                memcpy(boundary, bp, blen);
            }
        } else {
            size_t blen = 0;
            while (bp[blen] && bp[blen] != ';' && bp[blen] != ' ' &&
                   bp[blen] != '\r' && bp[blen] != '\n') blen++;
            if (blen >= sizeof(boundary)) blen = sizeof(boundary) - 1;
            memcpy(boundary, bp, blen);
        }
        DEC_FREE_CAT(hdr);

        if (boundary[0] == '\0') return;

        char delim[260];
        snprintf(delim, sizeof(delim), "--%s", boundary);
        size_t delim_len = strlen(delim);

        const char* search_start = mail;
        const char* search_end = mail + body_len;
        const char* part_begin = NULL;

        while (search_start < search_end) {
            const char* found = NULL;
            for (const char* s = search_start; s + delim_len <= search_end; s++) {
                if (memcmp(s, delim, delim_len) == 0) {
                    found = s;
                    break;
                }
            }
            if (!found) break;

            if (part_begin) {
                size_t part_len = (size_t)(found - part_begin);
                if (part_len >= 2 && part_begin[part_len-2] == '\r' && part_begin[part_len-1] == '\n') {
                    part_len -= 2;
                }
                if (part_len > 0) {
                    mime_process_part(ctx, part_begin, part_len);
                }
            }

            const char* after_delim = found + delim_len;
            if (after_delim + 2 <= search_end && after_delim[0] == '-' && after_delim[1] == '-') {
                break;
            }
            if (after_delim + 2 <= search_end && after_delim[0] == '\r' && after_delim[1] == '\n') {
                after_delim += 2;
            }
            part_begin = after_delim;
            search_start = after_delim;
        }
    } else {
        char filename[MIME_MAX_FILENAME] = {0};
        mime_extract_filename(hdr, filename, sizeof(filename));
        if (filename[0] != '\0') {
            mime_process_part(ctx, mail, body_len);
        }
        DEC_FREE_CAT(hdr);
    }
}

void mime_decode_attachments(MimeContext* ctx) {
    for (uint32_t j = 0; j < ctx->attachment_count; j++) {
        mime_decode_single(&ctx->attachments[j]);
    }
}

void mime_cleanup_attachments(MimeContext* ctx) {
    for (uint32_t i = 0; i < ctx->attachment_count; i++) {
        if (ctx->attachments[i].decoded_data) {
            DEC_FREE_CAT(ctx->attachments[i].decoded_data);
            ctx->attachments[i].decoded_data = NULL;
        }
    }
    ctx->attachment_count = 0;
}
