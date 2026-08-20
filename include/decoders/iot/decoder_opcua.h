#ifndef DECODER_OPCUA_H
#define DECODER_OPCUA_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* opcua_decoder_create(void);

#define OPCUA_DEFAULT_PORT 4840
#define OPCUA_HEADER_SIZE 8   /* type(3)+chunk(1)+size(4) */
#define OPCUA_MAX_BODY_SIZE 65536

typedef enum {
    OPCUA_STATE_MSG_HEADER,
    OPCUA_STATE_MSG_BODY,
    OPCUA_STATE_COMPLETE,
    OPCUA_STATE_ERROR
} OpcuaState;

typedef struct OpcuaDecoderData_ OpcuaDecoderData;
typedef bool (*OpcuaStateHandler)(OpcuaDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    OpcuaState state;
    OpcuaStateHandler handler;
} OpcuaStateMachineEntry;

struct OpcuaDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    OpcuaState state;
    size_t bytes_needed;
    size_t data_received;

    /* Message header */
    char msg_type[4];
    uint8_t chunk_type;
    uint32_t msg_size;

    /* Body buffer */
    uint8_t* body_buffer;
    size_t body_capacity;
    size_t body_received;
    size_t body_length;  /* msg_size - 8 */

    /* HEL/ACK fields */
    uint32_t protocol_version;
    uint32_t recv_buffer_size;
    uint32_t send_buffer_size;
    uint32_t max_message_size;
    uint32_t max_chunk_count;
    char endpoint_url[256];

    /* ERR fields */
    uint32_t error_code;
    char error_reason[256];

    /* OPN/CLO/MSG fields */
    uint32_t secure_channel_id;
    uint32_t token_id;
    uint32_t sequence_number;
    uint32_t request_id;

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t hello_count;
    uint32_t msg_count;
    uint32_t error_msg_count;

    /* Memory category for category-aware allocation */
    int mem_category;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_OPCUA_H */
