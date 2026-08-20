#ifndef DECODER_POWERLINK_H
#define DECODER_POWERLINK_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* powerlink_decoder_create(void);

#define POWERLINK_MSG_TYPE_SIZE 3  /* type(1)+dst(1)+src(1) */
#define POWERLINK_MAX_PAYLOAD 1500

typedef enum {
    POWERLINK_STATE_MSG_TYPE,
    POWERLINK_STATE_DATA,
    POWERLINK_STATE_COMPLETE,
    POWERLINK_STATE_ERROR
} PowerlinkState;

typedef struct PowerlinkDecoderData_ PowerlinkDecoderData;
typedef bool (*PowerlinkStateHandler)(PowerlinkDecoderData* data,
                                       const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    PowerlinkState state;
    PowerlinkStateHandler handler;
} PowerlinkStateMachineEntry;

struct PowerlinkDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    PowerlinkState state;
    size_t bytes_needed;
    size_t data_received;

    /* Frame fields */
    uint8_t msg_type;
    uint8_t destination;
    uint8_t source;

    /* SoC fields */
    uint8_t soc_flags;
    uint32_t net_time;

    /* PReq/PRes fields */
    uint8_t nm_status;
    uint8_t pres_flags;
    uint16_t payload_size;

    /* ASnd fields */
    uint8_t asnd_service_id;
    uint8_t asnd_flags;
    uint8_t nmt_command;

    /* Data length needed for current msg_type */
    size_t msg_data_length;
    size_t msg_data_received;

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t soc_count;
    uint32_t preq_count;
    uint32_t pres_count;
    uint32_t asnd_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_POWERLINK_H */
