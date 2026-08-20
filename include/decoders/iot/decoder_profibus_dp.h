#ifndef DECODER_PROFIBUS_DP_H
#define DECODER_PROFIBUS_DP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* profibus_dp_decoder_create(void);

/* Start delimiters */
#define PROFIBUS_SD1 0x10
#define PROFIBUS_SD2 0x68
#define PROFIBUS_SD3 0xA2
#define PROFIBUS_SD4 0xDC
#define PROFIBUS_SC  0xE5
#define PROFIBUS_ED  0x16

#define PROFIBUS_MAX_FRAME_SIZE 256

typedef enum {
    PROFIBUS_STATE_START_DELIMITER,
    PROFIBUS_STATE_FRAME_DATA,
    PROFIBUS_STATE_COMPLETE,
    PROFIBUS_STATE_ERROR
} ProfibusState;

typedef struct ProfibusDecoderData_ ProfibusDecoderData;
typedef bool (*ProfibusStateHandler)(ProfibusDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    ProfibusState state;
    ProfibusStateHandler handler;
} ProfibusStateMachineEntry;

struct ProfibusDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* State machine */
    ProfibusState state;
    size_t bytes_needed;
    size_t data_received;

    /* Frame fields */
    uint8_t start_delimiter;
    uint8_t da;
    uint8_t sa;
    uint8_t fc;
    uint8_t fcs;
    uint8_t ed;

    /* SD2 specific */
    uint8_t le;   /* length */
    uint8_t ler;  /* length repeated */
    uint8_t data_unit[PROFIBUS_MAX_FRAME_SIZE];
    size_t data_unit_len;

    /* Frame data needed (varies by SD type) */
    size_t frame_data_needed;
    size_t frame_data_received;
    uint8_t frame_buffer[PROFIBUS_MAX_FRAME_SIZE];

    /* Statistics */
    uint32_t frame_count;
    uint32_t error_count;
    uint32_t fcs_error_count;
    uint32_t sd1_count;
    uint32_t sd2_count;
    uint32_t sd3_count;
    uint32_t sd4_count;
    uint32_t sc_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_PROFIBUS_DP_H */
