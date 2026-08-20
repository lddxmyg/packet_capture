#ifndef DECODER_DEVICENET_H
#define DECODER_DEVICENET_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* devicenet_decoder_create(void);

#define DEVICENET_MAX_DATA_SIZE 8
#define DEVICENET_FRAME_HEADER_SIZE 5  /* CAN_ID(4LE) + DLC(1) */

typedef enum {
    DEVICENET_STATE_FRAME_HEADER,
    DEVICENET_STATE_DATA,
    DEVICENET_STATE_COMPLETE,
    DEVICENET_STATE_ERROR
} DevicenetState;

typedef struct DevicenetDecoderData_ DevicenetDecoderData;
typedef bool (*DevicenetStateHandler)(DevicenetDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    DevicenetState state;
    DevicenetStateHandler handler;
} DevicenetStateMachineEntry;

struct DevicenetDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    DevicenetState state;
    size_t bytes_needed;
    size_t data_received;

    /* Frame fields */
    uint32_t can_id;
    uint8_t group;
    uint8_t mac_id;
    uint8_t msg_id;
    uint8_t dlc;
    uint8_t frame_data[DEVICENET_MAX_DATA_SIZE];
    size_t frame_data_received;

    /* Explicit message fields */
    uint8_t service_code;
    uint8_t class_id;
    uint8_t instance_id;

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t explicit_count;
    uint32_t io_poll_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_DEVICENET_H */
