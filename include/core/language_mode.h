#ifndef LANGUAGE_MODE_H
#define LANGUAGE_MODE_H

#include <stdbool.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// Language modes
typedef enum {
    LANGUAGE_MODE_ENGLISH = 0,
    LANGUAGE_MODE_CHINESE = 1
} LanguageMode;

// Language mode management functions
LanguageMode get_language_mode(void);
void set_language_mode(LanguageMode mode);
bool is_english_mode(void);
bool is_chinese_mode(void);

// Helper macros for printf statements
#ifdef ENABLE_LANGUAGE_MODE
    #define LANG_PRINT(english_fmt, chinese_fmt, ...) \
        do { \
            if (is_english_mode()) { \
                printf(english_fmt, ##__VA_ARGS__); \
            } else { \
                printf(chinese_fmt, ##__VA_ARGS__); \
            } \
        } while(0)

    #define LANG_PRINT_SIMPLE(english_str, chinese_str) \
        do { \
            if (is_english_mode()) { \
                printf("%s", english_str); \
            } else { \
                printf("%s", chinese_str); \
            } \
        } while(0)

    // For conditional strings (e.g., yes/no or 有/无)
    #define LANG_CONDITIONAL(english_true, english_false, chinese_true, chinese_false, condition) \
        (is_english_mode() ? ((condition) ? (english_true) : (english_false)) : ((condition) ? (chinese_true) : (chinese_false)))
#else
    // Default to English if language mode is not enabled
    #define LANG_PRINT(english_fmt, chinese_fmt, ...) printf(english_fmt, ##__VA_ARGS__)
    #define LANG_PRINT_SIMPLE(english_str, chinese_str) printf("%s", english_str)
    #define LANG_CONDITIONAL(english_true, english_false, chinese_true, chinese_false, condition) \
        ((condition) ? (english_true) : (english_false))
#endif

#ifdef __cplusplus
}
#endif

#endif // LANGUAGE_MODE_H