#ifndef DECODER_CANOPEN_H
#define DECODER_CANOPEN_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* canopen_decoder_create(void);

/* CANopen constants */
#define CANOPEN_MAX_DATA_SIZE  8
#define CANOPEN_FRAME_HEADER_SIZE 5  /* COB-ID(4LE) + DLC(1) */

/* Function codes (COB-ID >> 7) */
#define CANOPEN_FC_NMT         0x0
#define CANOPEN_FC_SYNC_EMCY   0x1
#define CANOPEN_FC_TIME        0x2
#define CANOPEN_FC_TPDO1       0x3
#define CANOPEN_FC_RPDO1       0x4
#define CANOPEN_FC_TPDO2       0x5
#define CANOPEN_FC_RPDO2       0x6
#define CANOPEN_FC_TPDO3       0x7
#define CANOPEN_FC_RPDO3       0x8
#define CANOPEN_FC_TPDO4       0x9
#define CANOPEN_FC_RPDO4       0xA
#define CANOPEN_FC_TSDO        0xB
#define CANOPEN_FC_RSDO        0xC
#define CANOPEN_FC_HEARTBEAT   0xE

/* Decoder states */
typedef enum {
    CANOPEN_STATE_FRAME_HEADER,   /* Waiting for COB-ID(4) + DLC(1) = 5 bytes */
    CANOPEN_STATE_DATA,           /* Waiting for DLC bytes of data */
    CANOPEN_STATE_COMPLETE,       /* Frame parsed */
    CANOPEN_STATE_ERROR           /* Error */
} CanopenState;

/* State handler typedef */
typedef struct CanopenDecoderData_ CanopenDecoderData;
typedef bool (*CanopenStateHandler)(CanopenDecoderData* data,
                                    const uint8_t* buffer, size_t buffer_size, size_t* offset);

/* State machine entry */
typedef struct {
    CanopenState state;
    CanopenStateHandler handler;
} CanopenStateMachineEntry;

/* CANopen decoder private data */
struct CanopenDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    CanopenState state;
    size_t bytes_needed;
    size_t data_received;

    /* Current frame fields */
    uint32_t cob_id;
    uint8_t function_code;
    uint8_t node_id;
    uint8_t dlc;
    uint8_t frame_data[CANOPEN_MAX_DATA_SIZE];
    size_t frame_data_received;

    /* NMT fields */
    uint8_t nmt_command;
    uint8_t nmt_node_id;

    /* SDO fields */
    uint8_t command_specifier;
    uint16_t sdo_index;
    uint8_t sdo_subindex;

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t nmt_count;
    uint32_t sdo_count;
    uint32_t pdo_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_CANOPEN_H */
