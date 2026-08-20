#!/usr/bin/env python3
import os
import re
import sys

# 音频解码器文件映射
audio_files = [
    ("src/decoders/audio/decode_m4a.c", "MEM_CATEGORY_M4A_DECODER"),
    ("src/decoders/audio/decode_mp3.c", "MEM_CATEGORY_MP3_DECODER"),
    ("src/decoders/audio/decode_ogg.c", "MEM_CATEGORY_OGG_DECODER"),
    ("src/decoders/audio/decode_wav.c", "MEM_CATEGORY_WAV_DECODER"),
    ("src/decoders/audio/decode_wma.c", "MEM_CATEGORY_WMA_DECODER"),
]

def update_file(filepath, category):
    print(f"处理文件: {filepath}")
    
    with open(filepath, 'r', encoding='utf-8') as f:
        content = f.read()
    
    # 1. 在创建函数中添加DECODER_CATEGORY_BEGIN
    # 查找模式: Decoder* <prefix>_decoder_create(void) {
    pattern_create = re.compile(r'(Decoder\*\s+\w+_decoder_create\s*\(void\)\s*\{)')
    
    def add_category_begin(match):
        return f"{match.group(1)}\n    DECODER_CATEGORY_BEGIN({category});"
    
    content = pattern_create.sub(add_category_begin, content, count=1)
    
    # 2. 修改第一个错误返回（decoder分配失败）
    pattern_decoder_fail = re.compile(r'if\s*\(\s*!decoder\s*\)\s*return\s*NULL\s*;')
    
    def fix_decoder_fail(match):
        return "if (!decoder) {\n        DECODER_CATEGORY_END();\n        return NULL;\n    }"
    
    content = pattern_decoder_fail.sub(fix_decoder_fail, content, count=1)
    
    # 3. 修改第二个错误返回（data分配失败）
    pattern_data_fail = re.compile(r'if\s*\(\s*!data\s*\)\s*\{[^}]*DECODER_FREE\(decoder\);[^}]*return\s*NULL;[^}]*\}')
    
    def fix_data_fail(match):
        return """if (!data) {
        DECODER_FREE(decoder);
        DECODER_CATEGORY_END();
        return NULL;
    }"""
    
    content = pattern_data_fail.sub(fix_data_fail, content, count=1)
    
    # 4. 在return decoder;之前添加DECODER_CATEGORY_END
    # 查找模式: return decoder; 在创建函数中
    pattern_return = re.compile(r'(\s*)return decoder;')
    
    def add_category_end(match):
        return f"{match.group(1)}DECODER_CATEGORY_END();\n{match.group(1)}return decoder;"
    
    # 只替换第一个匹配（应该是创建函数中的return）
    content = pattern_return.sub(add_category_end, content, count=1)
    
    # 5. 更新销毁函数
    pattern_destroy = re.compile(r'(static\s+void\s+\w+_decoder_destroy\s*\(Decoder\s*\*\s*decoder\)\s*\{)')
    
    def update_destroy(match):
        return f"{match.group(1)}\n    DECODER_CATEGORY_BEGIN({category});"
    
    content = pattern_destroy.sub(update_destroy, content, count=1)
    
    # 6. 在销毁函数末尾添加DECODER_CATEGORY_END
    # 查找模式: DECODER_FREE(decoder);\n}
    pattern_destroy_end = re.compile(r'(DECODER_FREE\(decoder\);)\s*\}')
    
    def update_destroy_end(match):
        return f"{match.group(1)}\n\n    DECODER_CATEGORY_END();\n}}"
    
    content = pattern_destroy_end.sub(update_destroy_end, content, count=1)
    
    # 写回文件
    with open(filepath, 'w', encoding='utf-8') as f:
        f.write(content)
    
    print(f"  完成: {filepath}")

def main():
    print("开始更新剩余的音频解码器文件...")
    
    for filepath, category in audio_files:
        if os.path.exists(filepath):
            update_file(filepath, category)
        else:
            print(f"警告: 文件不存在: {filepath}")
    
    print("所有音频解码器文件更新完成！")

if __name__ == "__main__":
    main()
