#include "decoders/iot/decoder_profibus_dp.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool profibus_init(Decoder* decoder);
static void profibus_reset(Decoder* decoder);
static size_t profibus_decode(Decoder* decoder, const uint8_t* data, size_t length,
                               bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* profibus_get_protocol(Decoder* decoder);
static void profibus_destroy(Decoder* decoder);

static bool handle_profibus_start_delimiter(ProfibusDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_profibus_frame_data(ProfibusDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_profibus_complete(ProfibusDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_profibus_error(ProfibusDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void profibus_expand_buffer(ProfibusDecoderData* data, size_t needed_size, int mem_category);
static ProfibusStateHandler profibus_get_state_handler(ProfibusState state);

static const ProfibusStateMachineEntry g_profibus_state_machine[] = {
    {PROFIBUS_STATE_START_DELIMITER, handle_profibus_start_delimiter},
    {PROFIBUS_STATE_FRAME_DATA,      handle_profibus_frame_data},
    {PROFIBUS_STATE_COMPLETE,        handle_profibus_complete},
    {PROFIBUS_STATE_ERROR,           handle_profibus_error},
};

static const char* profibus_fc_name(uint8_t fc) {
    switch (fc & 0x0F) {
    case 0x00: return "Time Event";
    case 0x03: return "SDN Low";
    case 0x04: return "SDN High";
    case 0x05: return "SDN";
    case 0x06: return "SDA Low";
    case 0x07: return "SDA High";
    case 0x09: return "SRD Low";
    case 0x0A: return "SRD High";
    case 0x0B: return "RES (response)";
    case 0x0C: return "DL (data low)";
    case 0x0D: return "DH (data high)";
    case 0x0E: return "RDL";
    case 0x0F: return "RDH";
    default:   return "Unknown";
    }
}

static void profibus_expand_buffer(ProfibusDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static ProfibusStateHandler profibus_get_state_handler(ProfibusState state) {
    for (size_t i = 0; i < sizeof(g_profibus_state_machine) / sizeof(g_profibus_state_machine[0]); i++) {
        if (g_profibus_state_machine[i].state == state)
            return g_profibus_state_machine[i].handler;
    }
    return handle_profibus_error;
}

/* ============================================================ */
/* State handlers                                                */
/* ============================================================ */

static bool handle_profibus_start_delimiter(ProfibusDecoderData* data,
                                             const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) return false;

    data->start_delimiter = buffer[*offset];
    (*offset)++;

    /* SC (Short Acknowledgement) - single byte frame, complete immediately */
    if (data->start_delimiter == PROFIBUS_SC) {
        LANG_PRINT_SIMPLE("  [Profibus DP] SC Short Acknowledgement\n",
                          "[Profibus DP] SC 短确认\n");
        data->sc_count++;
        data->frame_count++;
        data->state = PROFIBUS_STATE_COMPLETE;
        return true;
    }

    /* Determine frame_data_needed based on SD type */
    switch (data->start_delimiter) {
    case PROFIBUS_SD1:
        /* SD1: DA + SA + FC + FCS + ED = 5 bytes */
        data->frame_data_needed = 5;
        data->sd1_count++;
        break;
    case PROFIBUS_SD2:
        /* SD2: LE + LEr + SD2 + ... variable, need at least 2 bytes (LE+LEr) first */
        data->frame_data_needed = 2;
        data->sd2_count++;
        break;
    case PROFIBUS_SD3:
        /* SD3: DA + SA + FC + data[8] + FCS + ED = 13 bytes */
        data->frame_data_needed = 13;
        data->sd3_count++;
        break;
    case PROFIBUS_SD4:
        /* SD4: DA + SA = 2 bytes */
        data->frame_data_needed = 2;
        data->sd4_count++;
        break;
    default:
        LANG_PRINT("  [Profibus DP] Unknown start delimiter: 0x%02X\n",
                   "[Profibus DP] 未知起始定界符: 0x%02X\n", data->start_delimiter);
        data->state = PROFIBUS_STATE_ERROR;
        return true;
    }

    LANG_PRINT("  [Profibus DP] SD: 0x%02X\n",
               "[Profibus DP] SD: 0x%02X\n", data->start_delimiter);

    data->frame_data_received = 0;
    data->state = PROFIBUS_STATE_FRAME_DATA;
    return true;
}

static bool handle_profibus_frame_data(ProfibusDecoderData* data,
                                        const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    /* Collect frame_data_needed bytes */
    while (data->frame_data_received < data->frame_data_needed && *offset < buffer_size) {
        if (data->frame_data_received < PROFIBUS_MAX_FRAME_SIZE)
            data->frame_buffer[data->frame_data_received] = buffer[*offset];
        data->frame_data_received++;
        (*offset)++;

        /* SD2: after collecting LE+LEr, adjust needed to full frame */
        if (data->start_delimiter == PROFIBUS_SD2 && data->frame_data_received == 2) {
            data->le = data->frame_buffer[0];
            data->ler = data->frame_buffer[1];
            if (data->le != data->ler) {
                LANG_PRINT_SIMPLE("  [Profibus DP] [ANOMALY] LE != LEr\n",
                                  "[Profibus DP] [异常] LE != LEr\n");
                data->state = PROFIBUS_STATE_ERROR;
                return true;
            }
            /* Need: SD2_repeat(1) + data(LE) + FCS(1) + ED(1) = LE + 3 more */
            data->frame_data_needed = 2 + 1 + (size_t)data->le + 1 + 1;
        }
    }

    if (data->frame_data_received < data->frame_data_needed) return false;

    /* Parse based on SD type */
    switch (data->start_delimiter) {
    case PROFIBUS_SD1: {
        data->da = data->frame_buffer[0];
        data->sa = data->frame_buffer[1];
        data->fc = data->frame_buffer[2];
        data->fcs = data->frame_buffer[3];
        data->ed = data->frame_buffer[4];

        uint8_t calc_fcs = (data->da + data->sa + data->fc) & 0xFF;

        LANG_PRINT("  [Profibus DP] SD1: DA=%u, SA=%u, FC=0x%02X (%s)\n",
                   "[Profibus DP] SD1: DA=%u, SA=%u, FC=0x%02X (%s)\n",
                   data->da, data->sa, data->fc, profibus_fc_name(data->fc));

        if (calc_fcs != data->fcs) {
            LANG_PRINT_SIMPLE("  [Profibus DP] [ANOMALY] FCS mismatch\n",
                              "[Profibus DP] [异常] FCS不匹配\n");
            data->fcs_error_count++;
        }
        if (data->ed != PROFIBUS_ED) {
            LANG_PRINT_SIMPLE("  [Profibus DP] [ANOMALY] Missing end delimiter\n",
                              "[Profibus DP] [异常] 缺少结束定界符\n");
        }
        break;
    }
    case PROFIBUS_SD2: {
        /* frame_buffer: [LE, LEr, SD2_repeat, DA, SA, FC, ...data..., FCS, ED] */
        size_t idx = 3; /* skip LE, LEr, SD2_repeat */
        if (idx < data->frame_data_received) data->da = data->frame_buffer[idx++];
        if (idx < data->frame_data_received) data->sa = data->frame_buffer[idx++];
        if (idx < data->frame_data_received) data->fc = data->frame_buffer[idx++];

        /* Data unit: from idx to frame_data_received - 2 (FCS + ED) */
        size_t data_end = data->frame_data_received - 2;
        data->data_unit_len = 0;
        if (data_end > idx) {
            data->data_unit_len = data_end - idx;
            if (data->data_unit_len > PROFIBUS_MAX_FRAME_SIZE)
                data->data_unit_len = PROFIBUS_MAX_FRAME_SIZE;
            memcpy(data->data_unit, data->frame_buffer + idx, data->data_unit_len);
        }

        data->fcs = data->frame_buffer[data->frame_data_received - 2];
        data->ed = data->frame_buffer[data->frame_data_received - 1];

        /* Calculate FCS over DA+SA+FC+data */
        uint8_t calc_fcs = 0;
        for (size_t i = 3; i < data->frame_data_received - 2; i++)
            calc_fcs += data->frame_buffer[i];
        calc_fcs &= 0xFF;

        LANG_PRINT("  [Profibus DP] SD2: LE=%u, DA=%u, SA=%u, FC=0x%02X (%s)\n",
                   "[Profibus DP] SD2: LE=%u, DA=%u, SA=%u, FC=0x%02X (%s)\n",
                   data->le, data->da, data->sa, data->fc, profibus_fc_name(data->fc));

        if (calc_fcs != data->fcs) {
            LANG_PRINT_SIMPLE("  [Profibus DP] [ANOMALY] FCS mismatch\n",
                              "[Profibus DP] [异常] FCS不匹配\n");
            data->fcs_error_count++;
        }
        if (data->ed != PROFIBUS_ED) {
            LANG_PRINT_SIMPLE("  [Profibus DP] [ANOMALY] Missing end delimiter\n",
                              "[Profibus DP] [异常] 缺少结束定界符\n");
        }
        break;
    }
    case PROFIBUS_SD3: {
        data->da = data->frame_buffer[0];
        data->sa = data->frame_buffer[1];
        data->fc = data->frame_buffer[2];
        /* data[8] at indices 3..10, FCS at 11, ED at 12 */
        data->data_unit_len = 8;
        memcpy(data->data_unit, data->frame_buffer + 3, 8);
        data->fcs = data->frame_buffer[11];
        data->ed = data->frame_buffer[12];

        uint8_t calc_fcs = 0;
        for (size_t i = 0; i < 11; i++)
            calc_fcs += data->frame_buffer[i];
        calc_fcs &= 0xFF;

        LANG_PRINT("  [Profibus DP] SD3: DA=%u, SA=%u, FC=0x%02X (%s)\n",
                   "[Profibus DP] SD3: DA=%u, SA=%u, FC=0x%02X (%s)\n",
                   data->da, data->sa, data->fc, profibus_fc_name(data->fc));

        if (calc_fcs != data->fcs) {
            LANG_PRINT_SIMPLE("  [Profibus DP] [ANOMALY] FCS mismatch\n",
                              "[Profibus DP] [异常] FCS不匹配\n");
            data->fcs_error_count++;
        }
        break;
    }
    case PROFIBUS_SD4: {
        data->da = data->frame_buffer[0];
        data->sa = data->frame_buffer[1];
        LANG_PRINT("  [Profibus DP] SD4 Token: DA=%u, SA=%u\n",
                   "[Profibus DP] SD4 令牌: DA=%u, SA=%u\n",
                   data->da, data->sa);
        break;
    }
    }

    data->frame_count++;
    data->state = PROFIBUS_STATE_COMPLETE;
    return true;
}

static bool handle_profibus_complete(ProfibusDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [Profibus DP] Frame #%u complete\n",
               "[Profibus DP] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = PROFIBUS_STATE_START_DELIMITER;
        data->data_received = 0;
        data->frame_data_received = 0;
        return true;
    }
    return true;
}

static bool handle_profibus_error(ProfibusDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [Profibus DP] Error state\n", "[Profibus DP] 错误状态\n");
    data->error_count++;
    return false;
}

/* ============================================================ */
/* Decoder interface                                             */
/* ============================================================ */

Decoder* profibus_dp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_PROFIBUS_DP_DECODER);
    if (!decoder) { return NULL; }

    ProfibusDecoderData* d = (ProfibusDecoderData*)DEC_MALLOC_CAT(sizeof(ProfibusDecoderData), MEM_CATEGORY_PROFIBUS_DP_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(ProfibusDecoderData));
    strncpy(d->protocol, "profibus_dp", sizeof(d->protocol) - 1);
    d->state = PROFIBUS_STATE_START_DELIMITER;

    decoder->private_data = d;
    decoder->init = profibus_init;
    decoder->reset = profibus_reset;
    decoder->decode = profibus_decode;
    decoder->get_protocol = profibus_get_protocol;
    decoder->destroy = profibus_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_PROFIBUS_DP_DECODER;
    return decoder;
}

static bool profibus_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    ProfibusDecoderData* d = (ProfibusDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = PROFIBUS_STATE_START_DELIMITER;
    d->data_received = 0;
    d->frame_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->fcs_error_count = 0;
    d->sd1_count = 0;
    d->sd2_count = 0;
    d->sd3_count = 0;
    d->sd4_count = 0;
    d->sc_count = 0;
    return true;
}

static void profibus_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    ProfibusDecoderData* d = (ProfibusDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = PROFIBUS_STATE_START_DELIMITER;
    d->data_received = 0;
    d->frame_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->fcs_error_count = 0;
    d->sd1_count = 0;
    d->sd2_count = 0;
    d->sd3_count = 0;
    d->sd4_count = 0;
    d->sc_count = 0;
}

static size_t profibus_decode(Decoder* decoder, const uint8_t* data, size_t length,
                               bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    ProfibusDecoderData* d = (ProfibusDecoderData*)decoder->private_data;

    d->total_bytes += length;
    profibus_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        ProfibusStateHandler handler = profibus_get_state_handler(d->state);
        if (!handler) { d->state = PROFIBUS_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == PROFIBUS_STATE_ERROR) return 0;
            break;
        }
        if (d->state == PROFIBUS_STATE_COMPLETE) {
            if (offset >= d->buffer_size) break;
            continue;
        }
    }

    if (offset > 0) {
        size_t remaining = d->buffer_size - offset;
        if (remaining > 0)
            memmove(d->buffer, d->buffer + offset, remaining);
        d->buffer_size = remaining;
    }

    return 0;
}

static const char* profibus_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "profibus_dp";
    return ((ProfibusDecoderData*)decoder->private_data)->protocol;
}

static void profibus_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        ProfibusDecoderData* d = (ProfibusDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
