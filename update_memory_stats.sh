#!/bin/bash
# 脚本用于更新解码器文件以使用内存统计模块

set -e

# 定义分类映射（文件名前缀 -> 分类常量）
declare -A category_map=(
    ["decode_png"]="MEM_CATEGORY_PNG_DECODER"
    ["decode_gif"]="MEM_CATEGORY_GIF_DECODER"
    ["decode_bmp"]="MEM_CATEGORY_BMP_DECODER"
    ["decode_jpeg"]="MEM_CATEGORY_JPEG_DECODER"
    ["decode_tiff"]="MEM_CATEGORY_TIFF_DECODER"
    ["decode_webp"]="MEM_CATEGORY_WEBP_DECODER"
    ["decode_svg"]="MEM_CATEGORY_SVG_DECODER"
    ["decode_ico"]="MEM_CATEGORY_ICO_DECODER"
    ["decode_heic"]="MEM_CATEGORY_HEIC_DECODER"
    ["decode_aac"]="MEM_CATEGORY_AAC_DECODER"
    ["decode_amr"]="MEM_CATEGORY_AMR_DECODER"
    ["decode_flac"]="MEM_CATEGORY_FLAC_DECODER"
    ["decode_m4a"]="MEM_CATEGORY_M4A_DECODER"
    ["decode_mp3"]="MEM_CATEGORY_MP3_DECODER"
    ["decode_ogg"]="MEM_CATEGORY_OGG_DECODER"
    ["decode_wav"]="MEM_CATEGORY_WAV_DECODER"
    ["decode_wma"]="MEM_CATEGORY_WMA_DECODER"
    ["decode_avi"]="MEM_CATEGORY_AVI_DECODER"
    ["decode_flv"]="MEM_CATEGORY_FLV_DECODER"
    ["decode_mkv"]="MEM_CATEGORY_MKV_DECODER"
    ["decode_mov"]="MEM_CATEGORY_MOV_DECODER"
    ["decode_mp4"]="MEM_CATEGORY_MP4_DECODER"
    ["decode_mpeg"]="MEM_CATEGORY_MPEG_DECODER"
    ["decode_rmvb"]="MEM_CATEGORY_RMVB_DECODER"
    ["decode_webm"]="MEM_CATEGORY_WEBM_DECODER"
    ["decode_wmv"]="MEM_CATEGORY_WMV_DECODER"
    ["dummy_decoder"]="MEM_CATEGORY_DUMMY_DECODER"
)

# 处理每个文件
for file in src/decoders/image/*.c src/decoders/audio/*.c src/decoders/video/*.c src/dummy_decoder.c; do
    if [ ! -f "$file" ]; then
        continue
    fi
    
    filename=$(basename "$file" .c)
    echo "处理文件: $file"
    
    # 获取分类
    category="${category_map[$filename]}"
    if [ -z "$category" ]; then
        echo "警告: 未找到文件 $filename 的分类映射，使用 MEM_CATEGORY_UNKNOWN"
        category="MEM_CATEGORY_UNKNOWN"
    fi
    
    # 1. 添加头文件包含（如果尚未包含）
    if ! grep -q '#include "memory_stats_helper.h"' "$file"; then
        sed -i '1s/^#include "decoders\/decode_/#include "memory_stats_helper.h"\n#include "decoders\/decode_/' "$file" 2>/dev/null || \
        sed -i '1s/^#include <stdlib.h>/#include "memory_stats_helper.h"\n#include <stdlib.h>/' "$file" 2>/dev/null || \
        echo "无法添加头文件包含到 $file"
    fi
    
    # 2. 替换malloc -> DECODER_MALLOC
    sed -i 's/malloc(/DECODER_MALLOC(/g' "$file"
    
    # 3. 替换free( -> DECODER_FREE(
    sed -i 's/free(/DECODER_FREE(/g' "$file"
    
    # 4. 替换realloc( -> DECODER_REALLOC(
    sed -i 's/realloc(/DECODER_REALLOC(/g' "$file"
    
    # 5. 替换calloc( -> DECODER_CALLOC(
    sed -i 's/calloc(/DECODER_CALLOC(/g' "$file"
    
    echo "  基本替换完成"
    
    # 注意：更复杂的修改（添加DECODER_CATEGORY_BEGIN/END）需要手动处理
    # 因为需要找到特定函数的位置
done

echo "完成！注意：需要手动添加DECODER_CATEGORY_BEGIN/END到创建和销毁函数"
