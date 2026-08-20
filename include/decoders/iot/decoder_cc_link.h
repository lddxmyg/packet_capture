#ifndef DECODER_CC_LINK_H
#define DECODER_CC_LINK_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* cc_link_decoder_create(void);

#define CC_LINK_DEFAULT_PORT 61450
#define CC_LINK_MAGIC "CCLK"
#define CC_LINK_MAGIC_SIZE 4
#define CC_LINK_HEADER_SIZE 8  /* proto_ver(1)+frame_type(1)+seq_no(2)+payload_len(2)+station_type(1)+station_no(1) */

/* Decoder states */
typedef enum {
    CC_LINK_STATE_MAGIC,      /* Waiting for 4-byte "CCLK" magic */
    CC_LINK_STATE_HEADER,     /* Waiting for 8-byte header */
    CC_LINK_STATE_PAYLOAD,    /* Waiting for payload_length bytes */
    CC_LINK_STATE_COMPLETE,
    CC_LINK_STATE_ERROR
} CcLinkState;

typedef struct CcLinkDecoderData_ CcLinkDecoderData;
typedef bool (*CcLinkStateHandler)(CcLinkDecoderData* data,
                                    const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    CcLinkState state;
    CcLinkStateHandler handler;
} CcLinkStateMachineEntry;

struct CcLinkDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    CcLinkState state;
    size_t bytes_needed;
    size_t data_received;

    /* Parsed fields */
    uint8_t proto_ver;
    uint8_t frame_type;
    uint16_t seq_no;
    uint16_t payload_length;
    uint8_t station_type;
    uint8_t station_no;

    /* Cyclic RWr fields */
    uint16_t rwr_offset;
    uint16_t rwr_count;

    /* Payload buffer */
    uint8_t payload_data[1024];
    size_t payload_received;

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t cyclic_count;
    uint32_t transient_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_CC_LINK_H */
