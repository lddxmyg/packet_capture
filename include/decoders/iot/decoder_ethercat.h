#ifndef DECODER_ETHERCAT_H
#define DECODER_ETHERCAT_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* ethercat_decoder_create(void);

#define ECAT_HEADER_SIZE 2
#define ECAT_DATAGRAM_HEADER_SIZE 10  /* cmd(1)+idx(1)+adp(2)+ado(2)+len_flags(2)+irq(2) */
#define ECAT_WKC_SIZE 2
#define ECAT_MAX_DATAGRAM_DATA 1500

typedef enum {
    ECAT_STATE_HEADER,
    ECAT_STATE_DATAGRAMS,
    ECAT_STATE_COMPLETE,
    ECAT_STATE_ERROR
} EthercatState;

typedef struct EthercatDecoderData_ EthercatDecoderData;
typedef bool (*EthercatStateHandler)(EthercatDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    EthercatState state;
    EthercatStateHandler handler;
} EthercatStateMachineEntry;

struct EthercatDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    EthercatState state;
    size_t bytes_needed;
    size_t data_received;

    /* Frame header */
    uint16_t frame_length;
    uint8_t frame_type;

    /* Current datagram */
    uint8_t dg_cmd;
    uint8_t dg_idx;
    uint16_t dg_adp;
    uint16_t dg_ado;
    uint16_t dg_length;
    bool dg_more;
    uint16_t dg_wkc;
    uint32_t datagram_count;

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t datagram_total_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_ETHERCAT_H */
