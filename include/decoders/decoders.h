#ifndef DECODERS_H
#define DECODERS_H

#include "decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

// 图片解码器工厂函数
Decoder* jpeg_decoder_create(void);
Decoder* png_decoder_create(void);
Decoder* gif_decoder_create(void);
Decoder* bmp_decoder_create(void);
Decoder* tiff_decoder_create(void);
Decoder* webp_decoder_create(void);
Decoder* svg_decoder_create(void);
Decoder* ico_decoder_create(void);
Decoder* heic_decoder_create(void);

// 音频解码器工厂函数
Decoder* mp3_decoder_create(void);
Decoder* wav_decoder_create(void);
Decoder* flac_decoder_create(void);
Decoder* aac_decoder_create(void);
Decoder* ogg_decoder_create(void);
Decoder* m4a_decoder_create(void);
Decoder* wma_decoder_create(void);
Decoder* amr_decoder_create(void);

// 视频解码器工厂函数
Decoder* mp4_decoder_create(void);
Decoder* avi_decoder_create(void);
Decoder* mov_decoder_create(void);
Decoder* mkv_decoder_create(void);
Decoder* flv_decoder_create(void);
Decoder* wmv_decoder_create(void);
Decoder* mpeg_decoder_create(void);
Decoder* rmvb_decoder_create(void);
Decoder* webm_decoder_create(void);

// IoT协议解码器工厂函数
Decoder* modbus_tcp_decoder_create(void);
Decoder* modbus_rtu_decoder_create(void);
Decoder* iec104_decoder_create(void);
Decoder* dnp3_decoder_create(void);
Decoder* ethernet_ip_decoder_create(void);
Decoder* profinet_decoder_create(void);
Decoder* ethercat_decoder_create(void);
Decoder* canopen_decoder_create(void);
Decoder* devicenet_decoder_create(void);
Decoder* cc_link_decoder_create(void);
Decoder* powerlink_decoder_create(void);
Decoder* opcua_decoder_create(void);
Decoder* profibus_dp_decoder_create(void);

// 网络协议解码器工厂函数
Decoder* rdp_decoder_create(void);

#ifdef __cplusplus
}
#endif

#endif // DECODERS_H
