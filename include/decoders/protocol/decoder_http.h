#ifndef DECODER_HTTP_H
#define DECODER_HTTP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// HTTP解码器创建函数
Decoder* http_decoder_create(void);

// 设置文件提取的会话信息和保存目录
void http_decoder_set_file_output(Decoder* decoder,
                                  uint32_t src_ip, uint16_t src_port,
                                  uint32_t dst_ip, uint16_t dst_port,
                                  const char* save_dir);

// 设置保存目录（全局默认，若不设置则使用 ./http_files）
void http_decoder_set_default_save_dir(const char* dir);

// HTTP方法定义
#define HTTP_METHOD_GET     "GET"
#define HTTP_METHOD_POST    "POST"
#define HTTP_METHOD_PUT     "PUT"
#define HTTP_METHOD_DELETE  "DELETE"
#define HTTP_METHOD_HEAD    "HEAD"
#define HTTP_METHOD_OPTIONS "OPTIONS"
#define HTTP_METHOD_TRACE   "TRACE"
#define HTTP_METHOD_CONNECT "CONNECT"
#define HTTP_METHOD_PATCH   "PATCH"

// HTTP版本
#define HTTP_VERSION_10     "HTTP/1.0"
#define HTTP_VERSION_11     "HTTP/1.1"
#define HTTP_VERSION_20     "HTTP/2.0"

// HTTP状态码
#define HTTP_STATUS_OK                  200
#define HTTP_STATUS_CREATED             201
#define HTTP_STATUS_ACCEPTED            202
#define HTTP_STATUS_NO_CONTENT          204
#define HTTP_STATUS_MOVED_PERMANENTLY   301
#define HTTP_STATUS_FOUND               302
#define HTTP_STATUS_NOT_MODIFIED        304
#define HTTP_STATUS_BAD_REQUEST         400
#define HTTP_STATUS_UNAUTHORIZED        401
#define HTTP_STATUS_FORBIDDEN           403
#define HTTP_STATUS_NOT_FOUND           404
#define HTTP_STATUS_METHOD_NOT_ALLOWED  405
#define HTTP_STATUS_INTERNAL_ERROR      500
#define HTTP_STATUS_NOT_IMPLEMENTED     501
#define HTTP_STATUS_BAD_GATEWAY         502
#define HTTP_STATUS_SERVICE_UNAVAILABLE 503

// 常用HTTP头字段
#define HTTP_HEADER_HOST            "Host"
#define HTTP_HEADER_USER_AGENT      "User-Agent"
#define HTTP_HEADER_ACCEPT          "Accept"
#define HTTP_HEADER_CONTENT_TYPE    "Content-Type"
#define HTTP_HEADER_CONTENT_LENGTH  "Content-Length"
#define HTTP_HEADER_CONNECTION      "Connection"
#define HTTP_HEADER_COOKIE          "Cookie"
#define HTTP_HEADER_SET_COOKIE      "Set-Cookie"
#define HTTP_HEADER_AUTHORIZATION   "Authorization"
#define HTTP_HEADER_CACHE_CONTROL   "Cache-Control"
#define HTTP_HEADER_TRANSFER_ENCODING "Transfer-Encoding"

// HTTP解码器状态定义
typedef enum {
    HTTP_STATE_REQUEST_LINE,    // 等待请求行或状态行
    HTTP_STATE_HEADERS,         // 解析头部
    HTTP_STATE_BODY,            // 解析消息体
    HTTP_STATE_CHUNK_SIZE,      // 解析chunk大小（chunked编码）
    HTTP_STATE_CHUNK_DATA,      // 解析chunk数据
    HTTP_STATE_CHUNK_TRAILER,   // 解析chunk尾部
    HTTP_STATE_COMPLETE,        // 解析完成
    HTTP_STATE_ERROR            // 错误状态
} HttpState;

// HTTP消息类型
typedef enum {
    HTTP_MESSAGE_REQUEST,
    HTTP_MESSAGE_RESPONSE,
    HTTP_MESSAGE_UNKNOWN
} HttpMessageType;

// HTTP头字段
typedef struct HttpHeader {
    char name[128];
    char value[512];
    struct HttpHeader* next;
} HttpHeader;

// HTTP请求信息
typedef struct {
    char method[16];
    char uri[1024];
    char version[16];
    HttpHeader* headers;
    uint8_t* body;
    size_t body_length;
    size_t content_length;
    bool is_chunked;
} HttpRequest;

// HTTP响应信息
typedef struct {
    char version[16];
    int status_code;
    char reason_phrase[128];
    HttpHeader* headers;
    uint8_t* body;
    size_t body_length;
    size_t content_length;
    bool is_chunked;
} HttpResponse;

// HTTP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    HttpState state;
    size_t bytes_needed;
    size_t data_received;

    // 消息类型
    HttpMessageType message_type;

    // 当前解析的消息
    HttpRequest request;
    HttpResponse response;

    // 解析状态
    size_t line_start;
    size_t header_count;
    size_t body_received;
    size_t chunk_size;
    size_t chunk_received;

    // 统计信息
    uint32_t request_count;
    uint32_t response_count;
    uint32_t error_count;

    // === 文件提取功能 ===
    uint32_t src_ip;              // 会话来源IP
    uint32_t dst_ip;              // 会话目的IP
    uint16_t src_port;            // 会话来源端口
    uint16_t dst_port;            // 会话目的端口
    char     save_dir[256];       // 保存目录路径
    bool     file_save_enabled;   // 是否启用文件保存

    uint8_t* file_body_buf;       // 文件体累积缓冲区
    size_t   file_body_len;       // 已累积的体长度
    size_t   file_body_cap;       // 缓冲区容量
    bool     file_is_chunked;     // 是否分块编码累积
} HttpDecoderData;

// 状态处理函数类型
typedef bool (*HttpStateHandler)(HttpDecoderData* data, const uint8_t* buffer,
                                  size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    HttpState state;
    HttpStateHandler handler;
} HttpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_HTTP_H */
