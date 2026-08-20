#include "decoders/protocol/decoder_http.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#ifdef _MSC_VER
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define mkdir_impl(path) _mkdir(path)
#else
#include <sys/stat.h>
#define mkdir_impl(path) mkdir(path, 0755)
#endif

/* ---- 文件提取配置 ---- */
#define HTTP_FILE_SAVE_DIR      "./http_files"
#define HTTP_FILE_MIN_SIZE      1024       /* 小于1KB的不保存 (text/html等) */
#define HTTP_FILE_MIN_SAVE_SIZE 64         /* 二进制类型最小保存尺寸 */

static char g_default_save_dir[256] = HTTP_FILE_SAVE_DIR;
static int  g_save_dir_initialized = 0;

/* 解析默认保存目录为exe所在目录下的http_files */
static void init_default_save_dir(void) {
    if (g_save_dir_initialized) return;
    g_save_dir_initialized = 1;

#ifdef _WIN32
    char exe_path[512];
    DWORD len = GetModuleFileNameA(NULL, exe_path, sizeof(exe_path) - 1);
    if (len > 0 && len < sizeof(exe_path)) {
        exe_path[len] = '\0';
        /* 找到最后一个反斜杠/斜杠 */
        char* last_sep = NULL;
        for (int i = (int)len - 1; i >= 0; i--) {
            if (exe_path[i] == '\\' || exe_path[i] == '/') {
                exe_path[i] = '\0';
                break;
            }
        }
        snprintf(g_default_save_dir, sizeof(g_default_save_dir),
                 "%s/http_files", exe_path);
    }
#endif
}

// 内部函数声明
static bool http_decoder_init(Decoder* decoder);
static void http_decoder_reset(Decoder* decoder);
static size_t http_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* http_decoder_get_protocol(Decoder* decoder);
static void http_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_request_line(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_headers(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_body(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_chunk_size(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_chunk_data(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_chunk_trailer(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_complete(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_error(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(HttpDecoderData* data, size_t needed_size);
static HttpStateHandler get_state_handler(HttpState state);
static size_t find_line_end(const uint8_t* buffer, size_t start, size_t end);
static void parse_request_line(HttpDecoderData* data, const char* line);
static void parse_status_line(HttpDecoderData* data, const char* line);
static void parse_header_line(HttpDecoderData* data, const char* line);
static HttpHeader* add_header(HttpHeader** head, const char* name, const char* value);
static void free_headers(HttpHeader* head);
static const char* get_header_value(HttpHeader* head, const char* name);
static const char* get_status_text(int status_code);

// 状态机映射表
static const HttpStateMachineEntry g_state_machine[] = {
    {HTTP_STATE_REQUEST_LINE, handle_request_line},
    {HTTP_STATE_HEADERS, handle_headers},
    {HTTP_STATE_BODY, handle_body},
    {HTTP_STATE_CHUNK_SIZE, handle_chunk_size},
    {HTTP_STATE_CHUNK_DATA, handle_chunk_data},
    {HTTP_STATE_CHUNK_TRAILER, handle_chunk_trailer},
    {HTTP_STATE_COMPLETE, handle_complete},
    {HTTP_STATE_ERROR, handle_error},
};

// 获取状态码描述
static const char* get_status_text(int status_code) {
    switch (status_code) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    default: return "Unknown";
    }
}

// 创建HTTP解码器
Decoder* http_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_HTTP_DECODER);
    if (!decoder) {
        return NULL;
    }

    HttpDecoderData* data = (HttpDecoderData*)DEC_MALLOC_CAT(sizeof(HttpDecoderData), MEM_CATEGORY_HTTP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(HttpDecoderData));
    strncpy(data->protocol, "http", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始状态为等待请求行
    data->state = HTTP_STATE_REQUEST_LINE;
    data->bytes_needed = 0;
    data->data_received = 0;
    data->message_type = HTTP_MESSAGE_UNKNOWN;

    decoder->private_data = data;
    decoder->init = http_decoder_init;
    decoder->reset = http_decoder_reset;
    decoder->decode = http_decoder_decode;
    decoder->get_protocol = http_decoder_get_protocol;
    decoder->destroy = http_decoder_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;

    decoder->mem_category = MEM_CATEGORY_HTTP_DECODER;
    return decoder;
}

// 初始化解码器
static bool http_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    HttpDecoderData* data = (HttpDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = HTTP_STATE_REQUEST_LINE;
    data->bytes_needed = 0;
    data->data_received = 0;
    data->message_type = HTTP_MESSAGE_UNKNOWN;
    data->request_count = 0;
    data->response_count = 0;
    data->error_count = 0;
    return true;
}

// 重置解码器
static void http_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    HttpDecoderData* data = (HttpDecoderData*)decoder->private_data;

    free_headers(data->request.headers);
    free_headers(data->response.headers);

    /* 清理文件提取缓冲区 */
    if (data->file_body_buf) {
        DEC_FREE_CAT(data->file_body_buf);
        data->file_body_buf = NULL;
        data->file_body_len = 0;
        data->file_body_cap = 0;
    }

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = HTTP_STATE_REQUEST_LINE;
    data->bytes_needed = 0;
    data->data_received = 0;
    data->message_type = HTTP_MESSAGE_UNKNOWN;

    memset(&data->request, 0, sizeof(HttpRequest));
    memset(&data->response, 0, sizeof(HttpResponse));

    data->line_start = 0;
    data->header_count = 0;
    data->body_received = 0;
    data->chunk_size = 0;
    data->chunk_received = 0;
}

// 扩展缓冲区
static void expand_buffer(HttpDecoderData* data, size_t needed_size) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) {
        new_capacity = needed_size + 4096;
    }

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, MEM_CATEGORY_HTTP_DECODER);
    if (new_buffer) {
        data->buffer = new_buffer;
        data->buffer_capacity = new_capacity;
    }
}

// 获取状态处理函数
static HttpStateHandler get_state_handler(HttpState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_error;
}

// 查找行结束符
static size_t find_line_end(const uint8_t* buffer, size_t start, size_t end) {
    for (size_t i = start; i < end - 1; i++) {
        if (buffer[i] == '\r' && buffer[i + 1] == '\n') {
            return i;
        }
    }
    return (size_t)-1;
}

// 添加HTTP头
static HttpHeader* add_header(HttpHeader** head, const char* name, const char* value) {
    HttpHeader* header = (HttpHeader*)DEC_MALLOC_CAT(sizeof(HttpHeader), MEM_CATEGORY_HTTP_DECODER);
    if (!header) return NULL;

    strncpy(header->name, name, sizeof(header->name) - 1);
    header->name[sizeof(header->name) - 1] = '\0';
    strncpy(header->value, value, sizeof(header->value) - 1);
    header->value[sizeof(header->value) - 1] = '\0';
    header->next = *head;
    *head = header;

    return header;
}

// 释放HTTP头链表
static void free_headers(HttpHeader* head) {
    while (head) {
        HttpHeader* next = head->next;
        DEC_FREE_CAT(head);
        head = next;
    }
}

// 获取HTTP头值
static const char* get_header_value(HttpHeader* head, const char* name) {
    HttpHeader* current = head;
    while (current) {
        if (strcasecmp(current->name, name) == 0) {
            return current->value;
        }
        current = current->next;
    }
    return NULL;
}

// 解析请求行
static void parse_request_line(HttpDecoderData* data, const char* line) {
    char method[16] = {0};
    char uri[1024] = {0};
    char version[16] = {0};

    if (sscanf(line, "%15s %1023s %15s", method, uri, version) == 3) {
        strncpy(data->request.method, method, sizeof(data->request.method) - 1);
        strncpy(data->request.uri, uri, sizeof(data->request.uri) - 1);
        strncpy(data->request.version, version, sizeof(data->request.version) - 1);
        data->message_type = HTTP_MESSAGE_REQUEST;
        data->request_count++;

        LANG_PRINT("  [HTTP] Request: %s %s %s\n",
                   "[HTTP] 请求：%s %s %s\n",
                   method, uri, version);
    }
}

// 解析状态行
static void parse_status_line(HttpDecoderData* data, const char* line) {
    char version[16] = {0};
    int status_code = 0;
    char reason[128] = {0};

    if (sscanf(line, "%15s %d %127[^\r\n]", version, &status_code, reason) >= 2) {
        strncpy(data->response.version, version, sizeof(data->response.version) - 1);
        data->response.status_code = status_code;
        strncpy(data->response.reason_phrase, reason, sizeof(data->response.reason_phrase) - 1);
        data->message_type = HTTP_MESSAGE_RESPONSE;
        data->response_count++;

        LANG_PRINT("  [HTTP] Response: %s %d %s\n",
                   "[HTTP] 响应：%s %d %s\n",
                   version, status_code, reason);
    }
}

// 解析头部行
static void parse_header_line(HttpDecoderData* data, const char* line) {
    const char* colon = strchr(line, ':');
    if (!colon) return;

    size_t name_len = colon - line;
    if (name_len >= 128) name_len = 127;

    char name[128] = {0};
    strncpy(name, line, name_len);
    name[name_len] = '\0';

    // 跳过冒号和空格
    const char* value = colon + 1;
    while (*value == ' ' || *value == '\t') value++;

    if (data->message_type == HTTP_MESSAGE_REQUEST) {
        add_header(&data->request.headers, name, value);
    } else if (data->message_type == HTTP_MESSAGE_RESPONSE) {
        add_header(&data->response.headers, name, value);
    }

    data->header_count++;

    LANG_PRINT("  [HTTP] Header: %s: %s\n",
               "[HTTP] 头部：%s: %s\n",
               name, value);

    // 检查特殊头部
    if (strcasecmp(name, "Content-Length") == 0) {
        size_t content_length = atoi(value);
        if (data->message_type == HTTP_MESSAGE_REQUEST) {
            data->request.content_length = content_length;
        } else {
            data->response.content_length = content_length;
        }
        LANG_PRINT("  [HTTP] Content-Length: %zu\n",
                   "[HTTP] 内容长度：%zu\n",
                   content_length);
    } else if (strcasecmp(name, "Transfer-Encoding") == 0) {
        if (strstr(value, "chunked")) {
            if (data->message_type == HTTP_MESSAGE_REQUEST) {
                data->request.is_chunked = true;
            } else {
                data->response.is_chunked = true;
            }
            LANG_PRINT_SIMPLE("  [HTTP] Chunked encoding detected\n",
                              "[HTTP] 检测到分块编码\n");
        }
    }
}

// 处理请求行/状态行状态
static bool handle_request_line(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t line_end = find_line_end(buffer, *offset, buffer_size);
    if (line_end == (size_t)-1) {
        return false; // 需要更多数据
    }

    // 提取行内容
    size_t line_len = line_end - *offset;
    char line[2048] = {0};
    if (line_len >= sizeof(line)) line_len = sizeof(line) - 1;
    memcpy(line, buffer + *offset, line_len);
    line[line_len] = '\0';

    // 判断是请求还是响应
    if (strncmp(line, "HTTP/", 5) == 0) {
        parse_status_line(data, line);
    } else {
        parse_request_line(data, line);
    }

    *offset = line_end + 2; // 跳过\r\n
    data->state = HTTP_STATE_HEADERS;
    data->header_count = 0;

    return true;
}

// 处理头部状态
static bool handle_headers(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (*offset < buffer_size) {
        size_t line_end = find_line_end(buffer, *offset, buffer_size);
        if (line_end == (size_t)-1) {
            return false; // 需要更多数据
        }

        size_t line_len = line_end - *offset;

        // 空行表示头部结束
        if (line_len == 0) {
            *offset = line_end + 2; // 跳过\r\n

            // 检查是否有消息体
            bool has_body = false;
            if (data->message_type == HTTP_MESSAGE_REQUEST) {
                has_body = data->request.content_length > 0 || data->request.is_chunked;
            } else if (data->message_type == HTTP_MESSAGE_RESPONSE) {
                has_body = data->response.content_length > 0 || data->response.is_chunked;
            }

            if (has_body) {
                if ((data->message_type == HTTP_MESSAGE_REQUEST && data->request.is_chunked) ||
                    (data->message_type == HTTP_MESSAGE_RESPONSE && data->response.is_chunked)) {
                    data->state = HTTP_STATE_CHUNK_SIZE;
                } else {
                    data->state = HTTP_STATE_BODY;
                    data->body_received = 0;
                }
            } else {
                data->state = HTTP_STATE_COMPLETE;
            }

            LANG_PRINT("  [HTTP] Headers complete, %zu headers parsed\n",
                       "[HTTP] 头部解析完成，共 %zu 个头部\n",
                       data->header_count);

            return true;
        }

        // 解析头部行
        char line[2048] = {0};
        if (line_len >= sizeof(line)) line_len = sizeof(line) - 1;
        memcpy(line, buffer + *offset, line_len);
        line[line_len] = '\0';

        parse_header_line(data, line);

        *offset = line_end + 2; // 跳过\r\n
    }

    return false;
}

// ============================================================
// 文件提取辅助函数
// ============================================================

/* Content-Type → 文件扩展名映射 */
static const char* guess_ext_from_content_type(const char* content_type) {
    if (!content_type) return ".bin";

    static const struct { const char* mime; const char* ext; } map[] = {
        {"image/jpeg",          ".jpg"},
        {"image/png",           ".png"},
        {"image/gif",           ".gif"},
        {"image/bmp",           ".bmp"},
        {"image/webp",          ".webp"},
        {"image/svg",           ".svg"},
        {"image/tiff",          ".tiff"},
        {"image/x-icon",        ".ico"},
        {"image/heic",          ".heic"},
        {"audio/mpeg",          ".mp3"},
        {"audio/mp3",           ".mp3"},
        {"audio/wav",           ".wav"},
        {"audio/x-wav",         ".wav"},
        {"audio/flac",          ".flac"},
        {"audio/aac",           ".aac"},
        {"audio/ogg",           ".ogg"},
        {"audio/mp4",           ".m4a"},
        {"audio/x-ms-wma",      ".wma"},
        {"video/mp4",           ".mp4"},
        {"video/x-msvideo",     ".avi"},
        {"video/quicktime",     ".mov"},
        {"video/x-matroska",    ".mkv"},
        {"video/x-flv",         ".flv"},
        {"video/x-ms-wmv",      ".wmv"},
        {"video/mpeg",          ".mpg"},
        {"video/webm",          ".webm"},
        {"application/pdf",     ".pdf"},
        {"application/zip",     ".zip"},
        {"application/x-gzip",  ".gz"},
        {"application/x-tar",   ".tar"},
        {"application/x-7z-compressed", ".7z"},
        {"application/x-rar-compressed", ".rar"},
        {"application/x-msdownload", ".exe"},
        {"application/x-msi",   ".msi"},
        {"application/xml",     ".xml"},
        {"text/html",           ".html"},
        {"text/css",            ".css"},
        {"text/javascript",     ".js"},
        {"application/json",    ".json"},
        {"application/octet-stream", ".bin"},
        {"application/x-www-form-urlencoded", ".postdata"},
    };

    /* Extract base MIME (strip charset etc) */
    char mime[128];
    strncpy(mime, content_type, sizeof(mime) - 1);
    mime[sizeof(mime) - 1] = '\0';
    char* semi = strchr(mime, ';');
    if (semi) *semi = '\0';
    /* Trim trailing space */
    char* end = mime + strlen(mime) - 1;
    while (end >= mime && (*end == ' ' || *end == '\t')) *end-- = '\0';

    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcasecmp(mime, map[i].mime) == 0) return map[i].ext;
    }
    return ".bin";
}

/* 从Content-Disposition或URI中提取文件名 */
static void extract_filename(char* out, size_t out_size,
                             const char* content_disposition,
                             const char* uri,
                             const char* content_type) {
    /* Priority 1: Content-Disposition filename */
    if (content_disposition) {
        const char* fn = strstr(content_disposition, "filename=");
        if (fn) {
            fn += 9; /* skip "filename=" */
            while (*fn == '"' || *fn == '\'') fn++;
            size_t i = 0;
            while (i < out_size - 1 && *fn && *fn != '"' && *fn != '\''
                   && *fn != ';' && *fn != '\r' && *fn != '\n') {
                out[i++] = *fn++;
            }
            out[i] = '\0';
            if (i > 0) return;
        }
    }

    /* Priority 2: extract from URI path */
    if (uri && uri[0]) {
        /* Find last '/' and last '?' */
        const char* path_end = strchr(uri, '?');
        if (!path_end) path_end = uri + strlen(uri);
        const char* slash = uri;
        const char* last_slash = uri;
        while (slash != NULL && slash < path_end) {
            slash = (const char*)memchr(slash + 1, '/', path_end - slash - 1);
            if (slash) last_slash = slash;
        }
        if (last_slash[0] == '/') last_slash++;
        size_t name_len = path_end - last_slash;
        if (name_len > 0 && name_len < 200) {
            size_t copy = name_len < out_size - 1 ? name_len : out_size - 1;
            memcpy(out, last_slash, copy);
            out[copy] = '\0';
            /* If filename has an extension, use it */
            if (strrchr(out, '.') != NULL) return;
        }
    }

    /* Priority 3: "download" + extension from Content-Type */
    const char* ext = guess_ext_from_content_type(content_type);
    snprintf(out, out_size, "download%s", ext);
}

/* 确保保存目录存在 */
static void ensure_save_dir(const char* dir) {
    if (!dir || dir[0] == '\0') return;
    mkdir_impl(dir);
}

/* 构建五元组文件名并保存 HTTP body 到磁盘 */
static void save_http_file(HttpDecoderData* data) {
    if (!data->file_save_enabled || !data->file_body_buf || data->file_body_len == 0)
        return;

    init_default_save_dir();

    /* 确定源/目的方向 (哪个是内容来源) */
    const char* content_type = NULL;
    const char* content_disp  = NULL;
    const char* uri = NULL;

    if (data->message_type == HTTP_MESSAGE_RESPONSE) {
        content_type = get_header_value(data->response.headers, "Content-Type");
        content_disp  = get_header_value(data->response.headers, "Content-Disposition");
        uri = data->request.uri; /* 请求的URI */
    } else if (data->message_type == HTTP_MESSAGE_REQUEST) {
        content_type = get_header_value(data->request.headers, "Content-Type");
        content_disp  = get_header_value(data->request.headers, "Content-Disposition");
        uri = data->request.uri;
    }

    /* 过滤: 跳过极小响应 (html页等，除非有Content-Disposition) */
    size_t min_save = (content_disp != NULL) ? HTTP_FILE_MIN_SAVE_SIZE : HTTP_FILE_MIN_SIZE;
    if (data->file_body_len < min_save) {
        goto cleanup;
    }

    /* 提取文件名 */
    char fname[256];
    extract_filename(fname, sizeof(fname), content_disp, uri, content_type);

    /* 确保目录存在 */
    const char* dir = data->save_dir;
    if (!dir || dir[0] == '\0') dir = g_default_save_dir;
    ensure_save_dir(dir);

    /* 构建五元组文件名: {srcIP}_{srcPort}_{dstIP}_{dstPort}_http_{filename} */
    char fullpath[512];
    snprintf(fullpath, sizeof(fullpath),
             "%s/%u.%u.%u.%u_%u_%u.%u.%u.%u_%u_%s_%s",
             dir,
             (data->src_ip >> 24) & 0xFF, (data->src_ip >> 16) & 0xFF,
             (data->src_ip >> 8) & 0xFF, data->src_ip & 0xFF,
             data->src_port,
             (data->dst_ip >> 24) & 0xFF, (data->dst_ip >> 16) & 0xFF,
             (data->dst_ip >> 8) & 0xFF, data->dst_ip & 0xFF,
             data->dst_port,
             "http", fname);

    /* 写入文件 */
    FILE* fp = fopen(fullpath, "wb");
    if (fp) {
        size_t written = fwrite(data->file_body_buf, 1, data->file_body_len, fp);
        fclose(fp);
        LANG_PRINT("  [HTTP FILE] Saved: %s (%zu bytes)\n",
                   "[HTTP文件] 已保存: %s (%zu 字节)\n",
                   fullpath, written);
    } else {
        LANG_PRINT("  [HTTP FILE] Failed to write: %s\n",
                   "[HTTP文件] 写入失败: %s\n", fullpath);
    }

cleanup:
    DEC_FREE_CAT(data->file_body_buf);
    data->file_body_buf = NULL;
    data->file_body_len = 0;
    data->file_body_cap = 0;
}

/* 向文件缓冲区追加body数据 */
static void append_file_body(HttpDecoderData* data, const uint8_t* buf, size_t len) {
    if (!data->file_save_enabled || len == 0) return;

    if (!data->file_body_buf) {
        size_t cap = len > 4096 ? len * 2 : 8192;
        data->file_body_buf = (uint8_t*)DEC_MALLOC_CAT(cap, MEM_CATEGORY_HTTP_DECODER);
        if (!data->file_body_buf) return;
        data->file_body_cap = cap;
        data->file_body_len = 0;
    }

    /* 扩容 */
    if (data->file_body_len + len > data->file_body_cap) {
        size_t new_cap = data->file_body_cap * 2;
        while (new_cap < data->file_body_len + len) new_cap *= 2;
        uint8_t* new_buf = (uint8_t*)DEC_REALLOC_CAT(data->file_body_buf, new_cap, MEM_CATEGORY_HTTP_DECODER);
        if (!new_buf) return;
        data->file_body_buf = new_buf;
        data->file_body_cap = new_cap;
    }

    memcpy(data->file_body_buf + data->file_body_len, buf, len);
    data->file_body_len += len;
}

// 处理消息体状态
static bool handle_body(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t content_length = 0;
    if (data->message_type == HTTP_MESSAGE_REQUEST) {
        content_length = data->request.content_length;
    } else if (data->message_type == HTTP_MESSAGE_RESPONSE) {
        content_length = data->response.content_length;
    }

    size_t available = buffer_size - *offset;
    size_t remaining = content_length - data->body_received;
    size_t to_read = available < remaining ? available : remaining;

    /* 累积body数据用于文件提取 */
    if (to_read > 0) {
        append_file_body(data, buffer + *offset, to_read);
    }

    data->body_received += to_read;
    *offset += to_read;

    LANG_PRINT("  [HTTP] Body: received %zu/%zu bytes\n",
               "[HTTP] 消息体：已接收 %zu/%zu 字节\n",
               data->body_received, content_length);

    if (data->body_received >= content_length) {
        data->state = HTTP_STATE_COMPLETE;
        return true;
    }

    return false;
}

// 处理chunk大小状态
static bool handle_chunk_size(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t line_end = find_line_end(buffer, *offset, buffer_size);
    if (line_end == (size_t)-1) {
        return false; // 需要更多数据
    }

    size_t line_len = line_end - *offset;
    char line[128] = {0};
    if (line_len >= sizeof(line)) line_len = sizeof(line) - 1;
    memcpy(line, buffer + *offset, line_len);
    line[line_len] = '\0';

    // 解析chunk大小（十六进制）
    data->chunk_size = strtoul(line, NULL, 16);
    *offset = line_end + 2; // 跳过\r\n

    LANG_PRINT("  [HTTP] Chunk size: %zu bytes\n",
               "[HTTP] 块大小：%zu 字节\n",
               data->chunk_size);

    if (data->chunk_size == 0) {
        // 最后一个chunk
        data->state = HTTP_STATE_CHUNK_TRAILER;
    } else {
        data->state = HTTP_STATE_CHUNK_DATA;
        data->chunk_received = 0;
    }

    return true;
}

// 处理chunk数据状态
static bool handle_chunk_data(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t available = buffer_size - *offset;
    size_t remaining = data->chunk_size - data->chunk_received;
    size_t to_read = available < remaining ? available : remaining;

    /* 累积chunk数据用于文件提取 */
    if (to_read > 0) {
        append_file_body(data, buffer + *offset, to_read);
    }

    data->chunk_received += to_read;
    *offset += to_read;

    if (data->chunk_received >= data->chunk_size) {
        // 读取chunk后的\r\n
        if (*offset + 2 <= buffer_size) {
            *offset += 2;
            data->state = HTTP_STATE_CHUNK_SIZE;
            return true;
        }
    }

    return false;
}

// 处理chunk尾部状态
static bool handle_chunk_trailer(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t line_end = find_line_end(buffer, *offset, buffer_size);
    if (line_end == (size_t)-1) {
        return false;
    }

    size_t line_len = line_end - *offset;
    if (line_len == 0) {
        // 空行，chunked传输结束
        *offset = line_end + 2;
        data->state = HTTP_STATE_COMPLETE;
        LANG_PRINT_SIMPLE("  [HTTP] Chunked transfer complete\n",
                          "[HTTP] 分块传输完成\n");
        return true;
    }

    // 跳过trailer头部
    *offset = line_end + 2;
    return true;
}

// 处理完成状态
static bool handle_complete(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [HTTP] Message parsing complete - Requests: %u, Responses: %u, Errors: %u\n",
               "[HTTP] 消息解析完成 - 请求：%u，响应：%u，错误：%u\n",
               data->request_count, data->response_count, data->error_count);

    /* 保存提取的文件 (body/chunked累积的数据) */
    if (data->file_body_buf && data->file_body_len > 0) {
        save_http_file(data);
    }
    /* 确保清理 (save_http_file内部已清理, 但如果没有满足保存条件仍需清理) */
    if (data->file_body_buf) {
        DEC_FREE_CAT(data->file_body_buf);
        data->file_body_buf = NULL;
        data->file_body_len = 0;
        data->file_body_cap = 0;
    }

    // 检查是否还有更多数据（pipeline）
    if (*offset < buffer_size) {
        // 重置状态机，准备解析下一个消息
        free_headers(data->request.headers);
        free_headers(data->response.headers);
        memset(&data->request, 0, sizeof(HttpRequest));
        memset(&data->response, 0, sizeof(HttpResponse));

        data->state = HTTP_STATE_REQUEST_LINE;
        data->header_count = 0;
        data->body_received = 0;
        data->chunk_size = 0;
        data->chunk_received = 0;
        data->message_type = HTTP_MESSAGE_UNKNOWN;
        return true;
    }

    return true;
}

// 处理错误状态
static bool handle_error(HttpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("  [HTTP] Error state encountered\n", "[HTTP] 遇到错误状态\n");
    data->error_count++;
    return false;
}

// HTTP解码函数
static size_t http_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    HttpDecoderData* http_data = (HttpDecoderData*)decoder->private_data;

    // 更新统计
    http_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(http_data, http_data->buffer_size + length);
    if (http_data->buffer_capacity < http_data->buffer_size + length) {
        return 0;
    }

    memcpy(http_data->buffer + http_data->buffer_size, data, length);
    http_data->buffer_size += length;

    // 解析HTTP数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < http_data->buffer_size) {
        HttpStateHandler handler = get_state_handler(http_data->state);
        if (!handler) {
            LANG_PRINT("  [HTTP] Error: No handler for state %d\n",
                      "[HTTP] 错误：状态 %d 没有处理函数\n",
                      http_data->state);
            http_data->state = HTTP_STATE_ERROR;
            return 0;
        }

        bool success = handler(http_data, http_data->buffer, http_data->buffer_size, &offset);

        if (!success) {
            if (http_data->state == HTTP_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (http_data->state == HTTP_STATE_COMPLETE) {
            processed = offset;
            // 继续处理可能的下一个消息
            if (offset < http_data->buffer_size) {
                continue;
            }
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = http_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(http_data->buffer, http_data->buffer + processed, remaining);
        }
        http_data->buffer_size = remaining;
    }

    LANG_PRINT("  [HTTP] Processed %zu bytes, total %zu bytes, is_final: %d\n",
               "[HTTP] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\n",
               length, http_data->total_bytes, is_final);

    // HTTP解码器主要用于协议分析，不产生输出数据
    return 0;
}

// 获取协议名称
static const char* http_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    HttpDecoderData* data = (HttpDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void http_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        HttpDecoderData* data = (HttpDecoderData*)decoder->private_data;
        free_headers(data->request.headers);
        free_headers(data->response.headers);
        if (data->file_body_buf) DEC_FREE_CAT(data->file_body_buf);
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// ============================================================
// 公开 API
// ============================================================

void http_decoder_set_file_output(Decoder* decoder,
                                  uint32_t src_ip, uint16_t src_port,
                                  uint32_t dst_ip, uint16_t dst_port,
                                  const char* save_dir) {
    if (!decoder || !decoder->private_data) return;
    HttpDecoderData* data = (HttpDecoderData*)decoder->private_data;

    data->src_ip   = src_ip;
    data->src_port = src_port;
    data->dst_ip   = dst_ip;
    data->dst_port = dst_port;
    data->file_save_enabled = true;

    if (save_dir && save_dir[0]) {
        strncpy(data->save_dir, save_dir, sizeof(data->save_dir) - 1);
        data->save_dir[sizeof(data->save_dir) - 1] = '\0';
    } else {
        strncpy(data->save_dir, g_default_save_dir, sizeof(data->save_dir) - 1);
        data->save_dir[sizeof(data->save_dir) - 1] = '\0';
    }
}

void http_decoder_set_default_save_dir(const char* dir) {
    if (dir && dir[0]) {
        strncpy(g_default_save_dir, dir, sizeof(g_default_save_dir) - 1);
        g_default_save_dir[sizeof(g_default_save_dir) - 1] = '\0';
    }
}

