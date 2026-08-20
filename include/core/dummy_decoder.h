#ifndef DUMMY_DECODER_H
#define DUMMY_DECODER_H

#include "decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

// 创建模拟解码器
Decoder* dummy_decoder_create(void);

// 创建JPEG解码器
Decoder* jpeg_decoder_create(void);

// 创建PNG解码器
Decoder* png_decoder_create(void);

// 创建H.264解码器
Decoder* h264_decoder_create(void);

// 创建AAC解码器
Decoder* aac_decoder_create(void);

// 创建MP3解码器
Decoder* mp3_decoder_create(void);

#ifdef __cplusplus
}
#endif

#endif // DUMMY_DECODER_H