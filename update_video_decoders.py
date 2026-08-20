#!/usr/bin/env python3
import os
import re
import sys

# 视频解码器文件映射
video_files = [
    ("src/decoders/video/decode_avi.c", "MEM_CATEGORY_AVI_DECODER"),
    ("src/decoders/video/decode_flv.c", "MEM_CATEGORY_FLV_DECODER"),
    ("src/decoders/video/decode_mkv.c", "MEM_CATEGORY_MKV_DECODER"),
    ("src/decoders/video/decode_mov.c", "MEM_CATEGORY_MOV_DECODER"),
    ("src/decoders/video/decode_mp4.c", "MEM_CATEGORY_MP4_DECODER"),
    ("src/decoders/video/decode_mpeg.c", "MEM_CATEGORY_MPEG_DECODER"),
    ("src/decoders/video/decode_rmvb.c", "MEM_CATEGORY_RMVB_DECODER"),
    ("src/decoders/video/decode_webm.c", "MEM_CATEGORY_WEBM_DECODER"),
    ("src/decoders/video/decode_wmv.c", "MEM_CATEGORY_WMV_DECODER"),
]

# 还需要更新HEIC图像解码器
image_files = [
    ("src/decoders/image/decode_heic.c", "MEM_CATEGORY_HEIC_DECODER"),
]

def update_file(filepath, category):
    print(f"处理文件: {filepath}")
    
    with open(filepath, 'r', encoding='utf-8') as f:
        content = f.read()
    
    # 1. 首先确保包含memory_stats_helper.h
    if '#include "memory_stats_helper.h"' not in content:
        # 在第一个#include之后添加
        lines = content.split('\n')
        for i, line in enumerate(lines):
            if line.strip().startswith('#include'):
                # 在第一个#include行后插入
                lines.insert(i + 1, '#include "memory_stats_helper.h"')
                break
        content = '\n'.join(lines)
    
    # 2. 替换所有内存函数
    content = content.replace('malloc(', 'DECODER_MALLOC(')
    content = content.replace('free(', 'DECODER_FREE(')
    content = content.replace('realloc(', 'DECODER_REALLOC(')
    content = content.replace('calloc(', 'DECODER_CALLOC(')
    
    # 3. 在创建函数中添加DECODER_CATEGORY_BEGIN
    # 查找模式: Decoder* <prefix>_decoder_create(void) {
    pattern_create = re.compile(r'(Decoder\*\s+\w+_decoder_create\s*\(void\)\s*\{)')
    
    def add_category_begin(match):
        return f"{match.group(1)}\n    DECODER_CATEGORY_BEGIN({category});"
    
    content = pattern_create.sub(add_category_begin, content, count=1)
    
    # 4. 修改第一个错误返回（decoder分配失败）
    pattern_decoder_fail = re.compile(r'if\s*\(\s*!decoder\s*\)\s*return\s*NULL\s*;')
    
    def fix_decoder_fail(match):
        return "if (!decoder) {\n        DECODER_CATEGORY_END();\n        return NULL;\n    }"
    
    content = pattern_decoder_fail.sub(fix_decoder_fail, content, count=1)
    
    # 5. 修改第二个错误返回（data分配失败）
    pattern_data_fail = re.compile(r'if\s*\(\s*!data\s*\)\s*\{[^}]*DECODER_FREE\(decoder\);[^}]*return\s*NULL;[^}]*\}')
    
    def fix_data_fail(match):
        return """if (!data) {
        DECODER_FREE(decoder);
        DECODER_CATEGORY_END();
        return NULL;
    }"""
    
    content = pattern_data_fail.sub(fix_data_fail, content, count=1)
    
    # 6. 在return decoder;之前添加DECODER_CATEGORY_END
    # 查找模式: return decoder; 在创建函数中
    pattern_return = re.compile(r'(\s*)return decoder;')
    
    def add_category_end(match):
        return f"{match.group(1)}DECODER_CATEGORY_END();\n{match.group(1)}return decoder;"
    
    # 只替换第一个匹配（应该是创建函数中的return）
    content = pattern_return.sub(add_category_end, content, count=1)
    
    # 7. 更新销毁函数
    pattern_destroy = re.compile(r'(static\s+void\s+\w+_decoder_destroy\s*\(Decoder\s*\*\s*decoder\)\s*\{)')
    
    def update_destroy(match):
        return f"{match.group(1)}\n    DECODER_CATEGORY_BEGIN({category});"
    
    content = pattern_destroy.sub(update_destroy, content, count=1)
    
    # 8. 在销毁函数末尾添加DECODER_CATEGORY_END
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
    print("开始更新视频解码器和剩余图像解码器文件...")
    
    all_files = video_files + image_files
    
    for filepath, category in all_files:
        if os.path.exists(filepath):
            update_file(filepath, category)
        else:
            print(f"警告: 文件不存在: {filepath}")
    
    print("所有视频和图像解码器文件更新完成！")

if __name__ == "__main__":
    main()
