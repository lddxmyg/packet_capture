#!/bin/bash
# 更新音频解码器文件以使用内存统计模块

set -e

echo "开始更新音频解码器文件..."

# 定义音频解码器文件列表
audio_files=(
    "src/decoders/audio/decode_aac.c"
    "src/decoders/audio/decode_amr.c"
    "src/decoders/audio/decode_m4a.c"
    "src/decoders/audio/decode_mp3.c"
    "src/decoders/audio/decode_ogg.c"
    "src/decoders/audio/decode_wav.c"
    "src/decoders/audio/decode_wma.c"
)

# 定义分类映射
declare -A category_map=(
    ["decode_aac"]="MEM_CATEGORY_AAC_DECODER"
    ["decode_amr"]="MEM_CATEGORY_AMR_DECODER"
    ["decode_m4a"]="MEM_CATEGORY_M4A_DECODER"
    ["decode_mp3"]="MEM_CATEGORY_MP3_DECODER"
    ["decode_ogg"]="MEM_CATEGORY_OGG_DECODER"
    ["decode_wav"]="MEM_CATEGORY_WAV_DECODER"
    ["decode_wma"]="MEM_CATEGORY_WMA_DECODER"
)

# 处理每个文件
for file in "${audio_files[@]}"; do
    if [ ! -f "$file" ]; then
        echo "警告: 文件不存在: $file"
        continue
    fi
    
    filename=$(basename "$file" .c)
    echo "处理文件: $file"
    
    # 获取分类
    category="${category_map[$filename]}"
    if [ -z "$category" ]; then
        echo "错误: 未找到文件 $filename 的分类映射"
        exit 1
    fi
    
    echo "  分类: $category"
    
    # 1. 添加头文件包含（如果尚未包含）
    if ! grep -q '#include "memory_stats_helper.h"' "$file"; then
        # 在第一个#include之后添加
        sed -i '1s/^#include "decoders\/decode_/#include "memory_stats_helper.h"\n#include "decoders\/decode_/' "$file" 2>/dev/null || \
        sed -i '1s/^#include <stdlib.h>/#include "memory_stats_helper.h"\n#include <stdlib.h>/' "$file" 2>/dev/null || \
        echo "  警告: 无法自动添加头文件包含，可能需要手动处理"
    fi
    
    # 2. 替换内存函数
    sed -i 's/malloc(/DECODER_MALLOC(/g' "$file"
    sed -i 's/free(/DECODER_FREE(/g' "$file"
    sed -i 's/realloc(/DECODER_REALLOC(/g' "$file"
    sed -i 's/calloc(/DECODER_CALLOC(/g' "$file"
    
    echo "  基本替换完成"
    
    # 注意：添加DECODER_CATEGORY_BEGIN/END需要更复杂的处理
    # 这里只完成基本替换，需要手动添加分类上下文
done

echo "音频解码器文件更新完成！"
echo "注意：需要手动为每个文件的创建和销毁函数添加DECODER_CATEGORY_BEGIN/END宏"
