cmake_minimum_required(VERSION 3.14)
project(MediaDecoder LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# 设置UTF-8编码支持
if(MSVC)
    add_compile_options(/utf-8)
    # 禁用安全警告和POSIX弃用警告
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
endif()

# 包含目录
include_directories(include)
include_directories(include/core)
include_directories(include/decoders)
include_directories(include/session)
include_directories(include/capture)

# 解码器源文件
file(GLOB IMAGE_DECODERS src/decoders/image/*.c)
file(GLOB AUDIO_DECODERS src/decoders/audio/*.c)
file(GLOB VIDEO_DECODERS src/decoders/video/*.c)
file(GLOB IOT_DECODERS src/decoders/iot/*.c)
file(GLOB PROTOCOL_DECODERS src/decoders/protocol/*.c)

# 基础源文件
file(GLOB CORE_SRC src/core/*.c)
file(GLOB SESSION_SRC src/session/*.c)

# 所有源文件
set(ALL_SRC_FILES
    ${CORE_SRC}
    ${SESSION_SRC}
    src/capture/packet_parser.c
    ${IMAGE_DECODERS}
    ${AUDIO_DECODERS}
    ${VIDEO_DECODERS}
    ${IOT_DECODERS}
    ${PROTOCOL_DECODERS}
)

# 主库
add_library(media_decoder STATIC ${ALL_SRC_FILES})

# Windows需要winsock2 (packet_parser.c使用ntohl/ntohs)
if(WIN32)
    target_link_libraries(media_decoder ws2_32)
endif()

# 添加内存统计定义
if(ENABLE_MEMORY_STATS)
    # 启用内存统计功能，但不重载标准函数
    target_compile_definitions(media_decoder PRIVATE MEMORY_STATS_ENABLED)
    message(STATUS "内存统计已启用")
endif()

# 启用语言模式支持
target_compile_definitions(media_decoder PRIVATE ENABLE_LANGUAGE_MODE)
message(STATUS "语言模式支持已启用")

# 示例程序
add_executable(decoder_example example/main.c)
target_link_libraries(decoder_example media_decoder)

# ============================================================
# 抓包程序 (需要 Npcap SDK)
# ============================================================
# 使用方法:
#   cmake .. -DNPCAP_SDK_DIR=C:/npcap-sdk
# 或设置环境变量 NPCAP_SDK_DIR
# 下载地址: https://npcap.com/dist/npcap-sdk-1.13.zip
option(ENABLE_PACKET_CAPTURE "Build packet capture program (requires Npcap SDK)" ON)
set(NPCAP_SDK_DIR "" CACHE PATH "Path to Npcap SDK (e.g. C:/npcap-sdk)")

if(ENABLE_PACKET_CAPTURE)
    # 尝试查找 Npcap SDK
    set(_NPCAP_FOUND FALSE)

    # 优先使用用户指定路径
    if(NPCAP_SDK_DIR)
        set(_NPCAP_SEARCH_DIRS "${NPCAP_SDK_DIR}")
    else()
        # 尝试常见安装路径
        set(_NPCAP_SEARCH_DIRS
            "$ENV{NPCAP_SDK_DIR}"
            "C:/npcap-sdk"
            "${CMAKE_SOURCE_DIR}/npcap-sdk"
            "${CMAKE_SOURCE_DIR}/third_party/npcap-sdk"
        )
    endif()

    foreach(_DIR ${_NPCAP_SEARCH_DIRS})
        if(EXISTS "${_DIR}/Include/pcap.h")
            set(_NPCAP_INCLUDE_DIR "${_DIR}/Include")
            if(CMAKE_SIZEOF_VOID_P EQUAL 8)
                set(_NPCAP_LIB_DIR "${_DIR}/Lib/x64")
            else()
                set(_NPCAP_LIB_DIR "${_DIR}/Lib")
            endif()
            set(_NPCAP_FOUND TRUE)
            message(STATUS "Found Npcap SDK: ${_DIR}")
            break()
        endif()
    endforeach()

    if(_NPCAP_FOUND)
        # 抓包程序
        add_executable(packet_capture
            src/capture/capture_main.c
            src/capture/packet_capture.c
            src/capture/shm_writer.c
        )
        target_include_directories(packet_capture PRIVATE
            include
            include/core
            include/decoders
            include/session
            include/capture
            ${_NPCAP_INCLUDE_DIR}
        )
        target_link_directories(packet_capture PRIVATE ${_NPCAP_LIB_DIR})
        target_link_libraries(packet_capture media_decoder wpcap ws2_32)

        if(ENABLE_MEMORY_STATS)
            target_compile_definitions(packet_capture PRIVATE MEMORY_STATS_ENABLED)
        endif()
        target_compile_definitions(packet_capture PRIVATE ENABLE_LANGUAGE_MODE)

        # 监控 Shell (独立可执行文件，不依赖 Npcap)
        add_executable(capture_shell
            src/capture/capture_shell.c
        )
        target_include_directories(capture_shell PRIVATE
            include
            include/core
            include/capture
        )
        target_link_libraries(capture_shell ws2_32)

        message(STATUS "抓包程序已启用")
    else()
        message(STATUS "Npcap SDK not found - packet_capture will not be built")
        message(STATUS "  Set -DNPCAP_SDK_DIR=<path> to enable")
        message(STATUS "  Download from: https://npcap.com/dist/npcap-sdk-1.13.zip")
    endif()
endif()

# ============================================================
# TLS MITM 代理 (需要 OpenSSL)
# ============================================================
# 把原被动 TLS 解码器替换为可解密明文的 MITM 代理 (类似 mitmproxy/Charles)。
# 显式 CONNECT 模式: 客户端把本代理设为 HTTP 代理, 代理持有自签 CA,
# 对目标域名动态伪造证书, 与客户端/真实服务器各建一条 TLS 连接并桥接明文。
# 用法: tls_proxy -p 8080  (首次运行生成 ca.crt/ca.key, 需装进客户端信任库)
option(ENABLE_TLS_PROXY "Build TLS MITM proxy (requires OpenSSL)" ON)

if(ENABLE_TLS_PROXY)
    find_package(OpenSSL QUIET)
    if(OpenSSL_FOUND)
        add_executable(tls_proxy
            src/proxy/tls_proxy.c
            src/proxy/tls_proxy_main.c
        )
        target_include_directories(tls_proxy PRIVATE
            include
            include/core
            include/decoders
            include/session
            include/capture
            include/proxy
            ${OPENSSL_INCLUDE_DIR}
        )
        target_link_libraries(tls_proxy
            OpenSSL::SSL
            OpenSSL::Crypto
            ws2_32
        )
        if(ENABLE_MEMORY_STATS)
            target_compile_definitions(tls_proxy PRIVATE MEMORY_STATS_ENABLED)
        endif()
        target_compile_definitions(tls_proxy PRIVATE ENABLE_LANGUAGE_MODE)
        message(STATUS "TLS MITM 代理已启用 (OpenSSL ${OPENSSL_VERSION})")
    else()
        message(STATUS "OpenSSL not found - tls_proxy will not be built")
        message(STATUS "  MSYS2: pacman -S mingw-w64-ucrt-x86_64-openssl ; 其他: 设置 OPENSSL_ROOT_DIR")
    endif()
endif()

# ============================================================
# 统一抓包 + MITM 代理 (需要 Npcap SDK + OpenSSL)
# ============================================================
# 方案三：彻底合并。抓包线程与代理线程各自把工作项（真实五元组 + 明文/原始载荷）
# 推入一个线程安全队列；主线程（唯一的 SessionManager 持有者）出队，统一走同一套
# 解码管线（HTTP 解码、事务匹配、文件提取）。解密的 HTTPS 以 app_protocol="http" 注入。
# 依赖: Npcap SDK (来自上面的 ENABLE_PACKET_CAPTURE 发现) 与 OpenSSL
#       (来自上面的 ENABLE_TLS_PROXY 发现, 或下方兜底发现)。
if(NOT OpenSSL_FOUND)
    find_package(OpenSSL QUIET)
endif()

if(_NPCAP_FOUND AND OpenSSL_FOUND)
    add_executable(capture_mitm
        src/capture/capture_mitm_main.c
        src/capture/packet_capture.c
        src/proxy/tls_proxy.c
    )
    target_include_directories(capture_mitm PRIVATE
        include
        include/core
        include/decoders
        include/session
        include/capture
        include/proxy
        ${_NPCAP_INCLUDE_DIR}
        ${OPENSSL_INCLUDE_DIR}
    )
    target_link_directories(capture_mitm PRIVATE ${_NPCAP_LIB_DIR})
    target_link_libraries(capture_mitm
        media_decoder
        wpcap
        ws2_32
        OpenSSL::SSL
        OpenSSL::Crypto
    )
    if(ENABLE_MEMORY_STATS)
        target_compile_definitions(capture_mitm PRIVATE MEMORY_STATS_ENABLED)
    endif()
    target_compile_definitions(capture_mitm PRIVATE ENABLE_LANGUAGE_MODE)
    message(STATUS "统一抓包+MITM代理 capture_mitm 已启用")
else()
    message(STATUS "capture_mitm 未构建: 需要 Npcap SDK (${_NPCAP_FOUND}) 与 OpenSSL (${OpenSSL_FOUND})")
endif()

# 安装目标（可选）
install(TARGETS media_decoder ARCHIVE DESTINATION lib)
install(TARGETS decoder_example RUNTIME DESTINATION bin)
install(DIRECTORY include/ DESTINATION include/media_decoder)

# 内存统计选项
option(ENABLE_MEMORY_STATS "Enable memory statistics and tracking" ON)

# 测试目标 (可选)
option(BUILD_TESTS "Build tests" ON)

if(BUILD_TESTS)
    # 启用测试支持
    enable_testing()
    # 启用C++支持
    enable_language(CXX)

    # 尝试查找系统安装的GoogleTest。
    # 注意: MSVC 下不信任 PATH 中 msys64/ucrt64 的 MinGW 版 gtest
    # (其头文件不在默认 include 路径, libgtest 是 GCC ABI, 与 MSVC 不兼容),
    # 因此 MSVC 一律走 FetchContent 从源码构建; MinGW/GNU 优先系统 gtest。
    set(GTEST_LINK_TARGET GTest::gtest)
    set(_GTest_use_system FALSE)
    if(NOT MSVC)
        find_package(GTest QUIET)
        if(GTest_FOUND)
            set(_GTest_use_system TRUE)
            message(STATUS "Found system GTest: ${GTEST_LIBRARIES}")
        endif()
    endif()

    if(NOT _GTest_use_system)
        message(STATUS "Using FetchContent to build GoogleTest...")
        # 使用FetchContent下载GoogleTest (钉住 v1.17.0, 与 MinGW 系统版一致)。
        # 注意: 用 URL tarball 而非 GIT_REPOSITORY —— 本机全局 insteadOf 规则会把
        # github.com 的 git 操作改写为 gitclone.com 镜像, 该镜像 push/克隆极不稳定;
        # file(DOWNLOAD) 走 CMake 自身 HTTP 客户端, 不受该规则影响。
        include(FetchContent)
        FetchContent_Declare(
            googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
            URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
            DOWNLOAD_EXTRACT_TIMESTAMP ON
        )

        # 设置为不构建gtest的测试，避免递归
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

        FetchContent_MakeAvailable(googletest)

        # 设置GTest_FOUND为真
        set(GTest_FOUND TRUE)
    endif()

    if(GTest_FOUND)
        # 所有测试统一到一个可执行文件中
        add_executable(media_decoder_tests
            tests/main_test.cpp
            # 图片解码器测试
            tests/image/test_decoder_png.cc
            tests/image/test_decoder_gif.cc
            tests/image/test_decoder_svg.cc
            tests/image/test_decoder_jpeg.cc
            tests/image/test_decoder_bmp.cc
            tests/image/test_decoder_ico.cc
            tests/image/test_decoder_webp.cc
            tests/image/test_decoder_heic.cc
            tests/image/test_decoder_tiff.cc
            # 视频解码器测试
            tests/video/test_decoder_avi.cc
            tests/video/test_decoder_mkv.cc
            tests/video/test_decoder_mp4.cc
            tests/video/test_decoder_mov.cc
            tests/video/test_decoder_flv.cc
            tests/video/test_decoder_wmv.cc
            tests/video/test_decoder_mpeg.cc
            tests/video/test_decoder_webm.cc
            tests/video/test_decoder_rmvb.cc
            # 音频解码器测试
            tests/audio/test_decoder_aac.cc
            tests/audio/test_decoder_mp3.cc
            tests/audio/test_decoder_m4a.cc
            tests/audio/test_decoder_ogg.cc
            tests/audio/test_decoder_flac.cc
            tests/audio/test_decoder_wav.cc
            tests/audio/test_decoder_wma.cc
            tests/audio/test_decoder_amr.cc
            # 框架测试
            tests/test_framework.cc
            # 全解码器健壮性测试
            tests/test_robustness.cc
            # IoT协议解码器测试
            tests/iot/test_decoder_modbus_tcp.cc
            tests/iot/test_decoder_modbus_rtu.cc
            tests/iot/test_decoder_iec104.cc
            tests/iot/test_decoder_dnp3.cc
            tests/iot/test_decoder_ethernet_ip.cc
            tests/iot/test_decoder_profinet.cc
            tests/iot/test_decoder_ethercat.cc
            tests/iot/test_decoder_canopen.cc
            tests/iot/test_decoder_devicenet.cc
            tests/iot/test_decoder_cc_link.cc
            tests/iot/test_decoder_powerlink.cc
            tests/iot/test_decoder_opcua.cc
            tests/iot/test_decoder_profibus_dp.cc
            # 应用层协议解码器测试
            tests/protocol/test_decoder_http.cc
            tests/protocol/test_decoder_dns.cc
            tests/protocol/test_decoder_ftp.cc
            tests/protocol/test_decoder_smtp.cc
            tests/protocol/test_decoder_pop3.cc
            tests/protocol/test_decoder_snmp.cc
            tests/protocol/test_decoder_smb.cc
            tests/protocol/test_decoder_imap.cc
            tests/protocol/test_decoder_dhcp.cc
            tests/protocol/test_decoder_tftp.cc
            tests/protocol/test_decoder_telnet.cc
            tests/protocol/test_decoder_ssh.cc
            tests/protocol/test_decoder_rdp.cc
            # 会话/流管理测试
            tests/protocol/test_session_manager.cc
            # 协议分发器测试
            tests/protocol/test_protocol_dispatcher.cc
        )
        target_link_libraries(media_decoder_tests media_decoder ${GTEST_LINK_TARGET})
        target_include_directories(media_decoder_tests PRIVATE include)

        # 设置C++标准 (gtest 1.17+ 需要 C++17)
        set_target_properties(media_decoder_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

        # 添加测试
        add_test(NAME media_decoder_tests COMMAND media_decoder_tests)

        # 添加自定义目标运行测试
        add_custom_target(run_tests
            COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
            DEPENDS media_decoder_tests
            COMMENT "Running tests..."
        )
    endif()
endif()