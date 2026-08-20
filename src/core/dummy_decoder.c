#include "dummy_decoder.h"
#include "decoder_internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 解码器私有数据
typedef struct {
    char protocol[32];
    size_t total_bytes;
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
} DummyDecoderData;

// 解码器初始化
static bool dummy_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    DummyDecoderData* data = (DummyDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    return true;
}

// 重置解码器
static void dummy_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    DummyDecoderData* data = (DummyDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
}

// 模拟解码函数
static size_t dummy_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    DummyDecoderData* dummy_data = (DummyDecoderData*)decoder->private_data;

    // 更新统计
    dummy_data->total_bytes += length;

    // 简单模拟：如果数据包含"END"则认为是完整帧
    // 在实际解码器中，这里会进行实际的解码操作
    const char* end_marker = "END";
    size_t end_marker_len = strlen(end_marker);

    // 检查是否包含结束标记
    bool has_end_marker = false;
    if (length >= end_marker_len) {
        for (size_t i = 0; i <= length - end_marker_len; i++) {
            if (memcmp(data + i, end_marker, end_marker_len) == 0) {
                has_end_marker = true;
                break;
            }
        }
    }

    // 模拟解码输出：将输入数据复制到输出缓冲区（反转字节序作为示例）
    size_t output_size = length > output_capacity ? output_capacity : length;
    for (size_t i = 0; i < output_size; i++) {
        output_buffer[i] = data[output_size - 1 - i];  // 反转
    }

    printf("[%s解码器] 收到 %zu 字节，累计 %zu 字节，是否结束: %d\n",
           dummy_data->protocol, length, dummy_data->total_bytes, is_final || has_end_marker);

    return output_size;
}

// 获取协议名称
static const char* dummy_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    DummyDecoderData* data = (DummyDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void dummy_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        DummyDecoderData* data = (DummyDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// 创建解码器的通用函数
static Decoder* create_dummy_decoder(const char* protocol) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_DUMMY_DECODER);
    if (!decoder) return NULL;

    DummyDecoderData* data = (DummyDecoderData*)DEC_MALLOC_CAT(sizeof(DummyDecoderData), MEM_CATEGORY_DUMMY_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(DummyDecoderData));
    strncpy(data->protocol, protocol, sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    decoder->private_data = data;
    decoder->init = dummy_decoder_init;
    decoder->reset = dummy_decoder_reset;
    decoder->decode = dummy_decoder_decode;
    decoder->get_protocol = dummy_decoder_get_protocol;
    decoder->destroy = dummy_decoder_destroy;

    return decoder;
}



// 创建H.264解码器
Decoder* h264_decoder_create(void) {
    return create_dummy_decoder("h264");
}



// 创建通用模拟解码器
Decoder* dummy_decoder_create(void) {
    return create_dummy_decoder("dummy");
}