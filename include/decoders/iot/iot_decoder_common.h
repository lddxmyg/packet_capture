#ifndef IOT_DECODER_COMMON_H
#define IOT_DECODER_COMMON_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Common output buffer helpers for IOT decoders.
 * All IOT decoders write human-readable text into output_buffer. */

/* Append formatted text to output buffer, return new written count */
static inline size_t iot_output_append(uint8_t* buf, size_t cap, size_t written,
                                        const char* fmt, ...) {
    if (written >= cap) return written;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf((char*)buf + written, cap - written, fmt, ap);
    va_end(ap);
    if (n > 0) written += (size_t)n;
    return written;
}

/* Append a field line: "  field_name: value\n" */
static inline size_t iot_output_field_u8(uint8_t* buf, size_t cap, size_t w,
                                          const char* name, uint8_t val) {
    return iot_output_append(buf, cap, w, "  %s: %u (0x%02X)\n", name, val, val);
}

static inline size_t iot_output_field_u16(uint8_t* buf, size_t cap, size_t w,
                                           const char* name, uint16_t val) {
    return iot_output_append(buf, cap, w, "  %s: %u (0x%04X)\n", name, val, val);
}

static inline size_t iot_output_field_u32(uint8_t* buf, size_t cap, size_t w,
                                           const char* name, uint32_t val) {
    return iot_output_append(buf, cap, w, "  %s: %u (0x%08X)\n", name, val, val);
}

static inline size_t iot_output_field_str(uint8_t* buf, size_t cap, size_t w,
                                           const char* name, const char* val) {
    return iot_output_append(buf, cap, w, "  %s: %s\n", name, val);
}

static inline size_t iot_output_field_bool(uint8_t* buf, size_t cap, size_t w,
                                            const char* name, bool val) {
    return iot_output_append(buf, cap, w, "  %s: %s\n", name, val ? "true" : "false");
}

static inline size_t iot_output_field_bytes(uint8_t* buf, size_t cap, size_t w,
                                             const char* name,
                                             const uint8_t* data, size_t len) {
    w = iot_output_append(buf, cap, w, "  %s: [%zu bytes]", name, len);
    size_t show = len < 16 ? len : 16;
    for (size_t i = 0; i < show; i++)
        w = iot_output_append(buf, cap, w, " %02X", data[i]);
    if (len > 16) w = iot_output_append(buf, cap, w, " ...");
    w = iot_output_append(buf, cap, w, "\n");
    return w;
}

static inline size_t iot_output_anomaly(uint8_t* buf, size_t cap, size_t w,
                                         const char* anomaly) {
    return iot_output_append(buf, cap, w, "  [ANOMALY] %s\n", anomaly);
}

static inline size_t iot_output_header(uint8_t* buf, size_t cap, size_t w,
                                        const char* protocol, const char* msg_type) {
    return iot_output_append(buf, cap, w, "[%s] %s\n", protocol, msg_type);
}

/* Safe binary reader - minimal inline reader for IOT decoders */
typedef struct {
    const uint8_t* data;
    size_t size;
    size_t pos;
} IotReader;

static inline void iot_reader_init(IotReader* r, const uint8_t* data, size_t size) {
    r->data = data; r->size = size; r->pos = 0;
}

static inline size_t iot_reader_remaining(const IotReader* r) {
    return r->pos < r->size ? r->size - r->pos : 0;
}

static inline bool iot_reader_skip(IotReader* r, size_t n) {
    if (r->pos + n > r->size) return false;
    r->pos += n; return true;
}

static inline bool iot_read_u8(IotReader* r, uint8_t* out) {
    if (r->pos + 1 > r->size) return false;
    *out = r->data[r->pos++]; return true;
}

static inline bool iot_read_u16_le(IotReader* r, uint16_t* out) {
    if (r->pos + 2 > r->size) return false;
    *out = (uint16_t)r->data[r->pos] | ((uint16_t)r->data[r->pos+1] << 8);
    r->pos += 2; return true;
}

static inline bool iot_read_u16_be(IotReader* r, uint16_t* out) {
    if (r->pos + 2 > r->size) return false;
    *out = ((uint16_t)r->data[r->pos] << 8) | (uint16_t)r->data[r->pos+1];
    r->pos += 2; return true;
}

static inline bool iot_read_u32_le(IotReader* r, uint32_t* out) {
    if (r->pos + 4 > r->size) return false;
    *out = (uint32_t)r->data[r->pos] | ((uint32_t)r->data[r->pos+1] << 8) |
           ((uint32_t)r->data[r->pos+2] << 16) | ((uint32_t)r->data[r->pos+3] << 24);
    r->pos += 4; return true;
}

static inline bool iot_read_u32_be(IotReader* r, uint32_t* out) {
    if (r->pos + 4 > r->size) return false;
    *out = ((uint32_t)r->data[r->pos] << 24) | ((uint32_t)r->data[r->pos+1] << 16) |
           ((uint32_t)r->data[r->pos+2] << 8) | (uint32_t)r->data[r->pos+3];
    r->pos += 4; return true;
}

static inline const uint8_t* iot_reader_ptr(const IotReader* r) {
    return r->data + r->pos;
}

#ifdef __cplusplus
}
#endif

#endif /* IOT_DECODER_COMMON_H */
