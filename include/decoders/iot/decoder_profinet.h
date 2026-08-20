#ifndef DECODER_PROFINET_H
#define DECODER_PROFINET_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* profinet_decoder_create(void);

#define PROFINET_DEFAULT_PORT 34964
#define PROFINET_FRAME_ID_SIZE 2
#define PROFINET_DCP_HEADER_SIZE 10  /* ServiceID(1)+ServiceType(1)+XID(4)+ResponseDelay(2)+DCPDataLen(2) */
#define PROFINET_MAX_DCP_DATA 1024

typedef enum {
    PROFINET_STATE_FRAME_ID,
    PROFINET_STATE_DCP_HEADER,
    PROFINET_STATE_DCP_BLOCKS,
    PROFINET_STATE_COMPLETE,
    PROFINET_STATE_ERROR
} ProfinetState;

typedef struct ProfinetDecoderData_ ProfinetDecoderData;
typedef bool (*ProfinetStateHandler)(ProfinetDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    ProfinetState state;
    ProfinetStateHandler handler;
} ProfinetStateMachineEntry;

struct ProfinetDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    ProfinetState state;
    size_t bytes_needed;
    size_t data_received;

    /* Frame fields */
    uint16_t frame_id;
    uint8_t service_id;
    uint8_t service_type;
    uint32_t xid;
    uint16_t response_delay;
    uint16_t dcp_data_len;

    /* DCP block data */
    uint8_t dcp_data[PROFINET_MAX_DCP_DATA];
    size_t dcp_data_received;

    /* IP fields */
    uint8_t ip_address[4];
    uint8_t subnet_mask[4];
    uint8_t gateway[4];

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t identify_count;
    uint32_t set_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_PROFINET_H */
