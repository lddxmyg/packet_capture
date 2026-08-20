#ifndef DECODER_ETHERNET_IP_H
#define DECODER_ETHERNET_IP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* ethernet_ip_decoder_create(void);

#define ETHERNET_IP_ENCAP_HEADER_SIZE 24
#define ETHERNET_IP_DEFAULT_PORT 44818
#define ETHERNET_IP_MAX_CMD_DATA 4096

typedef enum {
    EIP_STATE_ENCAP_HEADER,
    EIP_STATE_COMMAND_DATA,
    EIP_STATE_COMPLETE,
    EIP_STATE_ERROR
} EthernetIpState;

typedef struct EthernetIpDecoderData_ EthernetIpDecoderData;
typedef bool (*EipStateHandler)(EthernetIpDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    EthernetIpState state;
    EipStateHandler handler;
} EipStateMachineEntry;

struct EthernetIpDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    EthernetIpState state;
    size_t bytes_needed;
    size_t data_received;

    /* Encapsulation header fields */
    uint16_t command;
    uint16_t enc_length;
    uint32_t session_handle;
    uint32_t status;
    uint32_t options;

    /* Command data buffer */
    uint8_t* cmd_data;
    size_t cmd_data_capacity;
    size_t cmd_data_received;

    /* CIP fields */
    uint8_t cip_service;
    uint16_t cpf_item_count;

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t register_count;
    uint32_t sendrr_count;

    /* Memory category for category-aware allocation */
    int mem_category;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_ETHERNET_IP_H */
