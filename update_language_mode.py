#!/usr/bin/env python3
"""
批量更新解码器文件，添加语言模式支持
将printf语句替换为LANG_PRINT宏
"""

import os
import re
import sys

def process_file(filepath):
    """处理单个文件，替换printf语句"""
    print(f"Processing: {filepath}")

    with open(filepath, 'r', encoding='utf-8') as f:
        content = f.read()

    # 检查是否已经包含language_mode.h
    if '#include "language_mode.h"' not in content:
        # 在包含memory_stats_helper.h之后添加language_mode.h
        if '#include "memory_stats_helper.h"' in content:
            content = content.replace(
                '#include "memory_stats_helper.h"',
                '#include "memory_stats_helper.h"\n#include "language_mode.h"'
            )
        else:
            # 如果没有memory_stats_helper.h，在第一个#include之后添加
            lines = content.split('\n')
            for i, line in enumerate(lines):
                if line.strip().startswith('#include'):
                    # 在第一个#include之后插入
                    lines.insert(i + 1, '#include "language_mode.h"')
                    content = '\n'.join(lines)
                    break

    # 简单的printf替换模式
    # 这个正则表达式匹配简单的printf语句，但不处理复杂的格式
    # 对于复杂的printf语句，需要手动处理

    # 先替换简单的printf("字符串\n")模式
    pattern1 = r'printf\("([^"%\n]+)\\n"\);'

    def replace_simple(match):
        english_str = match.group(1)
        # 尝试生成中文版本（这里需要手动映射，但我们现在只是占位符）
        chinese_str = english_str  # 暂时使用相同的字符串
        return f'LANG_PRINT_SIMPLE("{english_str}\\n", "// TODO: 添加中文翻译 {english_str}\\n");'

    # 先处理简单的无参数printf
    simple_printf_pattern = r'printf\("([^"%\n]+)\\n"\);\s*'
    content = re.sub(simple_printf_pattern, lambda m: f'LANG_PRINT_SIMPLE("{m.group(1)}\\n", "// TODO: 添加中文翻译 {m.group(1)}\\n");', content)

    # 处理带格式的printf
    # 这个更复杂，需要更精确的解析
    # 对于这个脚本，我们只做简单的替换，复杂的需要手动处理

    # 保存文件
    with open(filepath, 'w', encoding='utf-8') as f:
        f.write(content)

    print(f"  Updated: {filepath}")
    return True

def main():
    # 处理所有C/C++源文件
    source_dirs = [
        'src/decoders/image',
        'src/decoders/audio',
        'src/decoders/video',
        'src',
        'example',
        'tests'
    ]

    processed_files = 0

    for dir_path in source_dirs:
        if not os.path.exists(dir_path):
            continue

        for filename in os.listdir(dir_path):
            if filename.endswith('.c') or filename.endswith('.cpp') or filename.endswith('.cc'):
                filepath = os.path.join(dir_path, filename)
                if process_file(filepath):
                    processed_files += 1

    print(f"\nProcessed {processed_files} files")
    print("\nNote: This script only does basic replacements.")
    print("Complex printf statements with format specifiers need manual review.")
    print("Please check the files and update Chinese translations where needed.")

if __name__ == '__main__':
    main()