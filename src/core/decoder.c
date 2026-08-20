#include "decoder.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 解码器管理器内部结构
struct DecoderEntry {
    char* protocol;
    DecoderFactoryFunc factory;
    struct DecoderEntry* next;
};

struct DecoderManager {
    struct DecoderEntry* entries;
    size_t count;
};

// 创建解码器管理器
DecoderManager* decoder_manager_create(void) {
    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_DECODER_MANAGER);

    DecoderManager* manager = (DecoderManager*)DECODER_MALLOC(sizeof(DecoderManager));
    if (manager) {
        manager->entries = NULL;
        manager->count = 0;
    }

    DECODER_CATEGORY_END();
    return manager;
}

// 销毁解码器管理器
void decoder_manager_destroy(DecoderManager* manager) {
    if (!manager) return;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_DECODER_MANAGER);

    struct DecoderEntry* entry = manager->entries;
    while (entry) {
        struct DecoderEntry* next = entry->next;
        DECODER_FREE(entry->protocol);
        DECODER_FREE(entry);
        entry = next;
    }
    DECODER_FREE(manager);

    DECODER_CATEGORY_END();
}

// 注册解码器工厂函数
bool decoder_manager_register(DecoderManager* manager, const char* protocol, DecoderFactoryFunc factory) {
    if (!manager || !protocol || !factory) return false;

    // 检查是否已注册
    struct DecoderEntry* entry = manager->entries;
    while (entry) {
        if (strcmp(entry->protocol, protocol) == 0) {
            // 已存在，更新工厂函数
            entry->factory = factory;
            return true;
        }
        entry = entry->next;
    }

    // 创建新条目
    entry = (struct DecoderEntry*)DECODER_MALLOC(sizeof(struct DecoderEntry));
    if (!entry) return false;

    // 复制协议字符串
    if (protocol) {
        size_t len = strlen(protocol) + 1;
        entry->protocol = (char*)DECODER_MALLOC(len);
        if (entry->protocol) {
            memcpy(entry->protocol, protocol, len);
        }
    } else {
        entry->protocol = NULL;
    }

    if (!entry->protocol) {
        DECODER_FREE(entry);
        return false;
    }

    entry->factory = factory;
    entry->next = manager->entries;
    manager->entries = entry;
    manager->count++;

    return true;
}

// 根据协议名称创建解码器
Decoder* decoder_manager_create_decoder(DecoderManager* manager, const char* protocol) {
    if (!manager || !protocol) return NULL;

    struct DecoderEntry* entry = manager->entries;
    while (entry) {
        if (strcmp(entry->protocol, protocol) == 0) {
            return entry->factory();
        }
        entry = entry->next;
    }

    return NULL;
}

// 解码数据
size_t decoder_decode(Decoder* decoder, const uint8_t* data, size_t length, bool is_final,
                     uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->decode) return 0;
    return decoder->decode(decoder, data, length, is_final, output_buffer, output_capacity);
}

// 获取解码器支持的协议
const char* decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->get_protocol) return NULL;
    return decoder->get_protocol(decoder);
}

// 初始化解码器
bool decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->init) return false;
    return decoder->init(decoder);
}

// 重置解码器状态
void decoder_reset(Decoder* decoder) {
    if (decoder && decoder->reset) {
        decoder->reset(decoder);
    }
}

// 销毁解码器
void decoder_destroy(Decoder* decoder) {
    if (decoder && decoder->destroy) {
        decoder->destroy(decoder);
    }
}

// 获取解码器元数据（默认实现）
DecoderMetadata* decoder_get_metadata(Decoder* decoder) {
    if (!decoder || !decoder->get_metadata) {
        // 返回空的元数据结构
        DECODER_CATEGORY_BEGIN(MEM_CATEGORY_DECODER);
        DecoderMetadata* metadata = (DecoderMetadata*)DECODER_MALLOC(sizeof(DecoderMetadata));
        if (!metadata) {
            DECODER_CATEGORY_END();
            return NULL;
        }

        memset(metadata, 0, sizeof(DecoderMetadata));
        metadata->format_name = "Unknown";
        metadata->codec_name = "Unknown";
        metadata->mime_type = "application/octet-stream";

        DECODER_CATEGORY_END();
        return metadata;
    }

    return (DecoderMetadata*)decoder->get_metadata(decoder);
}

// 释放元数据
void decoder_free_metadata(DecoderMetadata* metadata) {
    if (!metadata) return;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_DECODER);

    // 释放格式特定数据
    if (metadata->format_specific_data) {
        DECODER_FREE(metadata->format_specific_data);
    }

    DECODER_FREE(metadata);

    DECODER_CATEGORY_END();
}