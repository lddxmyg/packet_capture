#include "language_mode.h"
#include <stdio.h>

// Default language mode is English
static LanguageMode current_language_mode = LANGUAGE_MODE_ENGLISH;

// Get current language mode
LanguageMode get_language_mode(void) {
    return current_language_mode;
}

// Set language mode
void set_language_mode(LanguageMode mode) {
    if (mode == LANGUAGE_MODE_ENGLISH || mode == LANGUAGE_MODE_CHINESE) {
        current_language_mode = mode;
        printf("Language mode set to: %s\n",
               mode == LANGUAGE_MODE_ENGLISH ? "English" : "Chinese");
    } else {
        printf("Warning: Invalid language mode %d, keeping current mode\n", mode);
    }
}

// Check if current mode is English
bool is_english_mode(void) {
    return current_language_mode == LANGUAGE_MODE_ENGLISH;
}

// Check if current mode is Chinese
bool is_chinese_mode(void) {
    return current_language_mode == LANGUAGE_MODE_CHINESE;
}