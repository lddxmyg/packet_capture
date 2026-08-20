#ifndef MEMORY_STATS_HELPER_H
#define MEMORY_STATS_HELPER_H

#include "memory_stats.h"
#include <string.h>

#ifdef MEMORY_STATS_ENABLED

// 解码器分类辅助宏
#define DECODER_CATEGORY_BEGIN(category) \
    do { \
        memory_stats_push_category(category); \
    } while(0)

#define DECODER_CATEGORY_END() \
    do { \
        memory_stats_pop_category(); \
    } while(0)

// 解码器作用域分类（RAII风格）
#define DECODER_SCOPE_CATEGORY(category) \
    DECODER_CATEGORY_BEGIN(category); \
    for (int __decoder_scope_done = 0; !__decoder_scope_done; __decoder_scope_done = 1, DECODER_CATEGORY_END())

// 解码器特定的内存分配宏
#define DECODER_MALLOC(size) \
    media_malloc_debug(size, memory_stats_get_current_category(), __FILE__, __LINE__)

#define DECODER_CALLOC(num, size) \
    media_calloc_debug(num, size, memory_stats_get_current_category(), __FILE__, __LINE__)

#define DECODER_REALLOC(ptr, size) \
    media_realloc_debug(ptr, size, memory_stats_get_current_category(), __FILE__, __LINE__)

#define DECODER_FREE(ptr) \
    media_free_debug(ptr, __FILE__, __LINE__)

// 新宏：通过 Decoder* 的 mem_category 字段直接传递分类（无需分类栈）
#define DEC_MALLOC(dec, sz)          media_malloc_debug(sz, (dec)->mem_category, __FILE__, __LINE__)
#define DEC_CALLOC(dec, n, sz)       media_calloc_debug(n, sz, (dec)->mem_category, __FILE__, __LINE__)
#define DEC_REALLOC(dec, ptr, sz)    media_realloc_debug(ptr, sz, (dec)->mem_category, __FILE__, __LINE__)
#define DEC_FREE(dec, ptr)           media_free_debug(ptr, __FILE__, __LINE__)

// 无 Decoder* 时使用（create 函数中，decoder 尚未完全初始化）
#define DEC_MALLOC_CAT(sz, cat)      media_malloc_debug(sz, cat, __FILE__, __LINE__)
#define DEC_CALLOC_CAT(n, sz, cat)   media_calloc_debug(n, sz, cat, __FILE__, __LINE__)
#define DEC_REALLOC_CAT(ptr, sz, cat) media_realloc_debug(ptr, sz, cat, __FILE__, __LINE__)
#define DEC_FREE_CAT(ptr)            media_free_debug(ptr, __FILE__, __LINE__)

// 字符串复制（使用DECODER_MALLOC）
// 注意：这个宏在MSVC中可能无法工作，因为使用了语句表达式
// 作为替代，使用函数decoder_strdup
#ifdef _MSC_VER
    #define DECODER_STRDUP(str) _decoder_strdup_impl(str)
    static inline char* _decoder_strdup_impl(const char* str) {
        if (!str) return NULL;
        size_t len = strlen(str) + 1;
        char* dst = (char*)DECODER_MALLOC(len);
        if (dst) memcpy(dst, str, len);
        return dst;
    }
#else
    #define DECODER_STRDUP(str) \
        ({ \
            const char* __src = (str); \
            char* __dst = NULL; \
            if (__src) { \
                size_t __len = strlen(__src) + 1; \
                __dst = (char*)DECODER_MALLOC(__len); \
                if (__dst) memcpy(__dst, __src, __len); \
            } \
            __dst; \
        })
#endif

#else // MEMORY_STATS_ENABLED未定义

// 禁用内存统计时的空定义
#define DECODER_CATEGORY_BEGIN(category) do {} while(0)
#define DECODER_CATEGORY_END() do {} while(0)
#define DECODER_SCOPE_CATEGORY(category) do {} while(0)

#define DECODER_MALLOC(size) malloc(size)
#define DECODER_CALLOC(num, size) calloc(num, size)
#define DECODER_REALLOC(ptr, size) realloc(ptr, size)
#define DECODER_FREE(ptr) free(ptr)

// 新宏：非统计模式下的简单映射
#define DEC_MALLOC(dec, sz)          malloc(sz)
#define DEC_CALLOC(dec, n, sz)       calloc(n, sz)
#define DEC_REALLOC(dec, ptr, sz)    realloc(ptr, sz)
#define DEC_FREE(dec, ptr)           free(ptr)

#define DEC_MALLOC_CAT(sz, cat)      malloc(sz)
#define DEC_CALLOC_CAT(n, sz, cat)   calloc(n, sz)
#define DEC_REALLOC_CAT(ptr, sz, cat) realloc(ptr, sz)
#define DEC_FREE_CAT(ptr)            free(ptr)

#ifdef _MSC_VER
    #define DECODER_STRDUP(str) _decoder_strdup_impl_no_stat(str)
    static inline char* _decoder_strdup_impl_no_stat(const char* str) {
        if (!str) return NULL;
        return _strdup(str);
    }
#else
    #define DECODER_STRDUP(str) \
        ({ \
            const char* __src = (str); \
            char* __dst = NULL; \
            if (__src) { \
                __dst = strdup(__src); \
            } \
            __dst; \
        })
#endif

#endif // MEMORY_STATS_ENABLED

#endif // MEMORY_STATS_HELPER_H