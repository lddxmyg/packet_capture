# 项目长期记忆（packet_capture）

## 工程现实 vs 文档偏差（重要）
- `README.md` 与 `DECODER_STRUCTURE.md` 已过时：README 仅描述 jpeg/png/gif/bmp、h264/aac/mp3 等少数格式并自称“模拟/模板实现”。`CLAUDE.md` 已声明以它为准。
- 解码器**并非都是模板桩**：PNG 有真实分块解析（IHDR/PLTE/pHYs/tRNS），HTTP 有真实请求行/状态行/头解析状态机。最大单文件 SMB 1309 行、WMV 1023、HTTP 955。
- `example/main.c` 末尾注释 “Current decoders are template implementations…” 与现实矛盾，是过时 boilerplate，会误导新人，建议修正。
- 全仓真实 TODO 仅 1 处：`src/decoders/video/decoder_wmv.c:786`（WMV 头部解析）。grep 的 “XXX” 多为注释误报（如 "XXX message"）。

## 构建与测试
- 主平台 Windows / MSVC，CMake。`build/` 与 `build-mingw/` 已存在产物。
- 54 个解码器实现，57 个测试文件，全部在 CMakeLists 中注册且存在（测试与源码一一对应，无孤儿/缺失）。
- 解码器代码禁用原生 malloc/free，统一 `DECODER_*` / `DEC_*` 宏；已扫描确认 0 处违规。

## TLS MITM 代理与统一合并工具（2026-08-23 新增）
- **`tls_proxy`**（`src/proxy/tls_proxy.c` + `tls_proxy_main.c`，OpenSSL 3.6.3/MSYS2）：显式 CONNECT 代理 + 自签 CA + 动态伪造叶子证书(SAN=host) + 双 TLS 桥接明文。已替代被删的被动 decoder_tls。**关键环境坑：此 OpenSSL 构建上 `PEM_read_*`/`PEM_write_*` 的 FILE* 版本都会静默失败**——读写 PEM 必须走内存 BIO（read_x509_file/read_pkey_file/write_pem_file）；否则 CA 每次启动重生成、信任库失效（曾导致 ERR_CERT_AUTHORITY_INVALID）。
- **`packet_capture`（统一程序，main 已重写）**：抓包+代理彻底合并，单分析管线。关键架构：**工作队列 + 单引擎线程**——代理/抓包线程只入队（队列项含真实五元组），主线程出队后统一走 `protocol_dispatcher`/`session_manager_process_packet`，维持 SessionManager 单线程不变式。解密 HTTPS 以 `app_protocol="http"` 注入，与真实抓包同表展示。**条件编译 `HAVE_OPENSSL`**：有 OpenSSL 编统一版（4 源+链 OpenSSL），无则降级纯抓包版（3 源，不消失，`-P` 不可用）。
- 命令行：`packet_capture`（无参=交互选网卡抓包 + **自动起解密代理 8080**）；`-i` 抓包（同样自动代理）；`-P <port>` 指定代理端口（可纯代理）；`-P 0` 禁用代理恢复纯抓包；可选 `-r` pcap / `-L` 明文日志 / `-o` JSON / `-n` 最大包数 / `-p` 非混杂 / `-v` verbose。**无周期打印**：实时会话视图由 `capture_shell.exe` 按需拉取（`sessions/top/session <N>/protocols/bandwidth/watch`，SHM pull 模型）。CA 文件 `mitm_ca.crt/.key` 首次运行生成，需装入客户端信任库。原 capture_main 备份为 `src/capture/capture_main.c.orig.bak`；`capture_mitm_main.c` 已删除。
- 环境坑：Git Bash（PortableGit）**无 pkill**；`taskkill /F`（单斜杠）可用。Windows 下代理监听**不用 SO_REUSEADDR**（其语义允许多 socket 绑同端口 → 幽灵监听），端口冲突应在 `tls_proxy_create` 即显式失败。
- **握手失败降噪**：tls_proxy 对客户端/上游握手失败分侧打印（客户端侧附 CA 安装提示），同 host 60s 限流（fail_log 表 + mutex）。浏览器未信任 CA 是 client handshake failed 的主因。
- 已知限制：仅 HTTP/1.1 明文（无 HTTP/2 帧）；cert-pinning App 拒绝伪造证书（通用 MITM 限制）。MSVC `build/` 尚未重编新 packet_capture（仅 MinGW 验证）。
- **DNS 解码器打印**：每个 DNS 会话只打印一条 `[DNS] <域名> -> <答案>`（仅响应方向，带换行；答案含 A/AAAA/CNAME/多答案/NXDOMAIN）。其他解码器（SMTP/FTP 等）仍有无换行 LANG_PRINT 粘连问题，未批量收敛。
