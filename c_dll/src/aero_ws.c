/**
 * Aero Hand WebSocket C DLL Implementation
 *
 * License: Apache-2.0
 * Based on: TetherIA/aero-hand-open (https://github.com/TetherIA/aero-hand-open)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
    typedef int socklen_t;
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <netdb.h>
    #include <unistd.h>
    #include <fcntl.h>
    #include <errno.h>
    #include <pthread.h>
    typedef int SOCKET;
    #define SOCKET_ERROR -1
    #define INVALID_SOCKET -1
#endif

#include "aero_ws.h"
#include "../include/aero_ws_internal.h"

#ifdef _WIN32
    #include <bcrypt.h>
    #pragma comment(lib, "bcrypt.lib")
#endif

// ============================================
// 全局数据
// ============================================

static char g_error_msg[256] = {0};

// ============================================
// 内部函数
// ============================================

static void set_error(const char* msg) {
    strncpy(g_error_msg, msg, sizeof(g_error_msg) - 1);
    g_error_msg[sizeof(g_error_msg) - 1] = '\0';
}

static SOCKET create_socket(void) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return INVALID_SOCKET;
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) WSACleanup();
    return sock;
#else
    return socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#endif
}

static void close_socket(SOCKET sock) {
#ifdef _WIN32
    shutdown(sock, SD_BOTH);
    closesocket(sock);
    WSACleanup();
#else
    // Wake the receive thread blocked in recv()/select() before release.
    shutdown(sock, SHUT_RDWR);
    close(sock);
#endif
}

static int connect_socket(SOCKET sock, const char* host, int port, int timeout_ms) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((short)port);
    addr.sin_addr.s_addr = inet_addr(host);

    if (addr.sin_addr.s_addr == INADDR_NONE) {
        struct hostent* he = gethostbyname(host);
        if (he == NULL || he->h_addr_list[0] == NULL) {
            set_error("Failed to resolve host");
            return AERO_WS_ERROR;
        }
        memcpy(&addr.sin_addr, he->h_addr_list[0], he->h_length);
    }

#ifdef _WIN32
    u_long mode = 1;
    ioctlsocket(sock, FIONBIO, &mode);

    int result = connect(sock, (struct sockaddr*)&addr, sizeof(addr));
    if (result == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS && err != WSAEINVAL) {
            set_error("Connection failed");
            return AERO_WS_ERROR;
        }
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(sock, &fds);
        struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
        result = select(0, NULL, &fds, NULL, &tv);
        if (result <= 0) {
            set_error("Connection timeout");
            return AERO_WS_TIMEOUT;
        }
        int so_error = 0;
        int so_error_len = sizeof(so_error);
        getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&so_error, &so_error_len);
        if (so_error != 0) {
            set_error("Connection failed");
            return AERO_WS_ERROR;
        }
    }

    mode = 0;
    ioctlsocket(sock, FIONBIO, &mode);
    DWORD recv_timeout = (DWORD)timeout_ms;
    DWORD send_timeout = (DWORD)timeout_ms;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&recv_timeout, sizeof(recv_timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&send_timeout, sizeof(send_timeout));
#else
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        set_error("Connection failed");
        return AERO_WS_ERROR;
    }
#endif

    return AERO_WS_OK;
}

// Base64编码表
static const char base64_table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// 简单的Base64编码（用于WebSocket握手）
static void base64_encode(const unsigned char* in, int len, char* out) {
    int i, j;
    for (i = 0, j = 0; i < len; i += 3) {
        int a = in[i];
        int b = (i + 1 < len) ? in[i + 1] : 0;
        int c = (i + 2 < len) ? in[i + 2] : 0;

        out[j++] = base64_table[(a >> 2) & 0x3F];
        out[j++] = base64_table[((a << 4) | (b >> 4)) & 0x3F];
        out[j++] = (i + 1 < len) ? base64_table[((b << 2) | (c >> 6)) & 0x3F] : '=';
        out[j++] = (i + 2 < len) ? base64_table[c & 0x3F] : '=';
    }
    out[j] = '\0';
}

// 简单的 SHA1 计算（用于握手验证）
static void sha1_hash(const unsigned char* data, int len, unsigned char* out) {
    // RFC 3174 简化实现
    unsigned int h0 = 0x67452301;
    unsigned int h1 = 0xEFCDAB89;
    unsigned int h2 = 0x98BADCFE;
    unsigned int h3 = 0x10325476;
    unsigned int h4 = 0xC3D2E1F0;

    // WebSocket key (24 bytes) plus GUID (36 bytes) needs two SHA-1 blocks.
    if (len < 0 || len > 119) {
        memset(out, 0, 20);
        return;
    }
    unsigned char msg[128] = {0};
    memcpy(msg, data, (size_t)len);
    msg[len] = 0x80;

    // Append the original bit length at the end of the final block.
    int padded_len = len < 56 ? 64 : 128;
    unsigned long long bits = (unsigned long long)len * 8;
    for (int i = 0; i < 8; i++) {
        msg[padded_len - 8 + i] = (unsigned char)((bits >> (56 - i * 8)) & 0xFF);
    }

    for (int chunk = 0; chunk < padded_len; chunk += 64) {
        unsigned int w[80];
        for (int i = 0; i < 16; i++) {
            w[i] = ((unsigned int)msg[chunk + i * 4] << 24) |
                   ((unsigned int)msg[chunk + i * 4 + 1] << 16) |
                   ((unsigned int)msg[chunk + i * 4 + 2] << 8) |
                   ((unsigned int)msg[chunk + i * 4 + 3]);
        }
        for (int i = 16; i < 80; i++) {
            unsigned int v = w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16];
            w[i] = (v << 1) | (v >> 31);
        }

        unsigned int a = h0, b = h1, c = h2, d = h3, e = h4;

        for (int i = 0; i < 80; i++) {
            unsigned int f, k;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDC;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6;
            }

            unsigned int temp = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = d;
            d = c;
            c = (b << 30) | (b >> 2);
            b = a;
            a = temp;
        }

        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }

    for (int i = 0; i < 4; i++) {
        out[i] = (unsigned char)((h0 >> (24 - i * 8)) & 0xFF);
        out[i + 4] = (unsigned char)((h1 >> (24 - i * 8)) & 0xFF);
        out[i + 8] = (unsigned char)((h2 >> (24 - i * 8)) & 0xFF);
        out[i + 12] = (unsigned char)((h3 >> (24 - i * 8)) & 0xFF);
        out[i + 16] = (unsigned char)((h4 >> (24 - i * 8)) & 0xFF);
    }
}

// 简单的 JSON 解析辅助：跳过空白
static const char* json_skip_ws(const char* p) {
    while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}

// 解析 JSON 字符串字段（提取到 buffer，不含引号）
// 返回更新后的指针，-1 表示失败
static const char* json_parse_string(const char* p, char* out, int out_size) {
    p = json_skip_ws(p);
    if (*p != '"') return NULL;
    p++;
    int i = 0;
    while (*p && *p != '"' && i < out_size - 1) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') out[i++] = '\n';
            else if (*p == 'r') out[i++] = '\r';
            else if (*p == 't') out[i++] = '\t';
            else out[i++] = *p;
        } else {
            out[i++] = *p;
        }
        p++;
    }
    if (*p != '"') return NULL;
    out[i] = '\0';
    return p + 1;
}

// 解析 JSON 数字字段
static int json_parse_number(const char* p, double* out) {
    p = json_skip_ws(p);
    char* end;
    *out = strtod(p, &end);
    return (end != p) ? 0 : -1;
}

// 解析关节状态数组: "joints": [{...}, {...}]
// 返回解析出的关节数量，-1 表示失败
// 注意: AeroStates 使用 AeroJoint* joints 指针，我们分配内存
static int json_parse_joints_array(const char* p, AeroStates* states, int max_count) {
    if (p == NULL || states == NULL || max_count <= 0 ||
        (size_t)max_count > SIZE_MAX / sizeof(AeroJoint)) {
        return -1;
    }
    p = json_skip_ws(p);
    if (*p != '[') return -1;
    p++;
    int count = 0;

    // 分配临时数组（Caller负责释放）
    AeroJoint* joints = (AeroJoint*)malloc(sizeof(AeroJoint) * max_count);
    if (!joints) return -1;

    while (*p && *p != ']' && count < max_count) {
        p = json_skip_ws(p);
        if (*p != '{') break;
        p++;

        char joint_id[32] = {0};
        double angle = 0;
        double load = 0;
        int has_id = 0;

        while (*p && *p != '}') {
            p = json_skip_ws(p);
            if (strncmp(p, "\"joint_id\"", 10) == 0) {
                p += 10;
                p = json_skip_ws(p);
                if (*p == ':') p++;
                char id_buf[32];
                const char* next = json_parse_string(p, id_buf, sizeof(id_buf));
                if (next) {
                    strncpy(joint_id, id_buf, sizeof(joint_id) - 1);
                    has_id = 1;
                    p = next;
                }
            } else if (strncmp(p, "\"angle\"", 7) == 0) {
                p += 7;
                p = json_skip_ws(p);
                if (*p == ':') p++;
                json_parse_number(p, &angle);
                while (*p == '-' || (*p >= '0' && *p <= '9') || *p == '.') p++;
            } else if (strncmp(p, "\"load\"", 6) == 0) {
                p += 6;
                p = json_skip_ws(p);
                if (*p == ':') p++;
                json_parse_number(p, &load);
                while (*p == '-' || (*p >= '0' && *p <= '9') || *p == '.') p++;
            } else {
                p++;
            }
        }
        if (*p == '}') p++;

        if (has_id) {
            strncpy(joints[count].joint_id, joint_id, sizeof(joints[count].joint_id) - 1);
            joints[count].joint_id[sizeof(joints[count].joint_id) - 1] = '\0';
            joints[count].angle = (float)angle;
            joints[count].load = (float)load;
            count++;
        }

        p = json_skip_ws(p);
        if (*p == ',') p++;
    }

    if (*p == ']') p++;

    // 分配结果内存
    if (count > 0) {
        states->joints = (AeroJoint*)malloc(sizeof(AeroJoint) * count);
        if (states->joints) {
            memcpy(states->joints, joints, sizeof(AeroJoint) * count);
            states->count = count;
        } else {
            states->count = 0;
            count = -1;
        }
    } else {
        states->joints = NULL;
        states->count = 0;
    }
    free(joints);

    return count;
}

// 解析 states 响应 JSON: {"type": "states_response", "data": {"joints": [...]}}
int parse_states_response(const char* json, AeroStates* states, int max_count) {
    if (!json || !states || max_count <= 0) return -1;

    states->joints = NULL;
    states->count = 0;

    const char* p = json;

    // 找 "data" 字段
    while (*p) {
        if (strncmp(p, "\"data\"", 6) == 0) {
            p += 6;
            p = json_skip_ws(p);
            if (*p == ':') p++;
            p = json_skip_ws(p);

            // data 是对象，进去找 joints 数组
            if (*p == '{') {
                p++;
                while (*p && *p != '}') {
                    p = json_skip_ws(p);
                    if (strncmp(p, "\"joints\"", 8) == 0) {
                        p += 8;
                        p = json_skip_ws(p);
                        if (*p == ':') p++;
                        return json_parse_joints_array(p, states, max_count);
                    }
                    // 跳过其他字段
                    while (*p && *p != ',' && *p != '}') p++;
                    if (*p == ',') p++;
                }
            }
            break;
        }
        p++;
    }
    return -1;
}

// 生成随机字节：握手 Key 与 WebSocket mask 必须不可预测（RFC 6455 §5.3），
// 优先使用操作系统 CSPRNG；仅在系统熵源不可用时退回时间种子 rand()。
static int fill_os_random(unsigned char* buf, int len) {
#ifdef _WIN32
    return BCryptGenRandom(NULL, buf, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0 ? 0 : -1;
#else
    int fd = open("/dev/urandom", O_RDONLY);
    int filled = 0;
    if (fd < 0) return -1;
    while (filled < len) {
        long n = (long)read(fd, buf + filled, (size_t)(len - filled));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        filled += (int)n;
    }
    close(fd);
    return filled == len ? 0 : -1;
#endif
}

static void generate_random_bytes(unsigned char* buf, int len) {
    int i;
    if (len <= 0) return;
    if (fill_os_random(buf, len) == 0) return;

    // Fallback only when the OS entropy source fails: seed once and advance the
    // PRNG on every call, so repeated handshake keys/masks do not repeat.
    static int seeded = 0;
    static unsigned int fallback_counter = 0;
    if (!seeded) {
        srand((unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)buf);
        seeded = 1;
    }
    for (i = 0; i < len; i++) {
        buf[i] = (unsigned char)((rand() >> 8) ^ (fallback_counter++ & 0xFF));
    }
}

static int is_valid_joint_id_value(const char* joint_id) {
    if (joint_id == NULL || joint_id[0] == '\0') return 0;
    size_t len = strlen(joint_id);
    if (len >= 32) return 0;
    for (size_t i = 0; i < len; i++) {
        char c = joint_id[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return 0;
    }
    return 1;
}

static int is_valid_angle_value(float angle) {
    if (angle != angle) return 0;
    return angle >= -30.0f && angle <= 90.0f;
}

static int is_valid_duration_value(int duration_ms) {
    return duration_ms >= 0 && duration_ms <= 5000;
}

static int send_all(SOCKET sock, const char* data, int size) {
    int sent = 0;
    while (sent < size) {
        int written = send(sock, data + sent, size - sent, 0);
        if (written <= 0) return -1;
        sent += written;
    }
    return 0;
}

static int recv_exact(SOCKET sock, char* data, int size) {
    int received = 0;
    while (received < size) {
        int n = recv(sock, data + received, size - received, 0);
        if (n <= 0) return -1;
        received += n;
    }
    return 0;
}

/* A WebSocket upgrade may share its TCP packet with the first frame. Store
 * only the unconsumed bytes for this socket; never treat HTTP bytes as frames. */
static int recv_exact_buffered(SOCKET sock, char* data, int size,
                               char* pending, int* pending_len) {
    int copied = *pending_len < size ? *pending_len : size;
    if (copied) {
        memcpy(data, pending, copied);
        memmove(pending, pending + copied, (size_t)(*pending_len - copied));
        *pending_len -= copied;
    }
    return recv_exact(sock, data + copied, size - copied);
}

// WebSocket握手
static int websocket_handshake(SOCKET sock, const char* host, int port,
                               char* pending, int* pending_len) {
    char request[512];
    char response[512];
    // Base64编码16字节需要 ceil(16/3)*4 = 22字符，加上填充和null terminator
    char key[30];  // 留有余量

    // 生成随机key
    unsigned char random_bytes[16];
    generate_random_bytes(random_bytes, 16);
    base64_encode(random_bytes, 16, key);

    snprintf(request, sizeof(request),
        "GET / HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "Origin: aero-hand\r\n"
        "\r\n",
        host, port, key
    );

    if (send_all(sock, request, (int)strlen(request)) != 0) {
        set_error("Failed to send handshake");
        return AERO_WS_ERROR;
    }

    int received = 0;
    char* end = NULL;
    while (received < (int)sizeof(response) - 1) {
        int n = recv(sock, response + received, (int)sizeof(response) - 1 - received, 0);
        if (n <= 0) {
            set_error("Handshake failed - incomplete response");
            return AERO_WS_ERROR;
        }
        received += n;
        response[received] = '\0';
        end = strstr(response, "\r\n\r\n");
        if (end != NULL) break;
    }
    if (end == NULL) {
        set_error("Handshake failed - headers too large");
        return AERO_WS_ERROR;
    }
    int header_len = (int)(end - response) + 4;
    *pending_len = received - header_len;
    if (*pending_len) memcpy(pending, response + header_len, (size_t)*pending_len);
    response[header_len] = '\0';

    // 检查 HTTP 101 Switching Protocols
    if (strncmp(response, "HTTP/1.1 101", 12) != 0 &&
        strncmp(response, "HTTP/1.0 101", 12) != 0) {
        set_error("Handshake failed - server did not respond with 101");
        return AERO_WS_ERROR;
    }

    // 验证 Sec-WebSocket-Accept 头存在
    char* accept_header = strstr(response, "Sec-WebSocket-Accept:");
    if (accept_header == NULL) {
        set_error("Handshake failed - no Sec-WebSocket-Accept header");
        return AERO_WS_ERROR;
    }

    // RFC 6455: Accept = base64(SHA1(Sec-WebSocket-Key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
    const char* guid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    unsigned char combined[64];
    int key_len = (int)strlen(key);
    memcpy(combined, key, key_len);
    memcpy(combined + key_len, guid, strlen(guid));

    unsigned char sha1_result[20];
    sha1_hash(combined, key_len + (int)strlen(guid), sha1_result);

    char expected_accept[32];
    base64_encode(sha1_result, 20, expected_accept);

    // 提取响应中的 Accept 值并比较
    char* accept_start = accept_header + strlen("Sec-WebSocket-Accept:");
    while (*accept_start == ' ' || *accept_start == '\t') accept_start++;
    char* accept_end = accept_start;
    while (*accept_end && *accept_end != '\r' && *accept_end != '\n') accept_end++;
    int accept_len = (int)(accept_end - accept_start);

    if (accept_len != 28 || strncmp(accept_start, expected_accept, 28) != 0) {
        set_error("Handshake failed - Sec-WebSocket-Accept mismatch");
        return AERO_WS_ERROR;
    }

    return AERO_WS_OK;
}

// WebSocket发送帧 (客户端必须mask)
static int websocket_send(SOCKET sock, const char* data, int len) {
    if (len <= 0) len = (int)strlen(data);
    if (len <= 0) return AERO_WS_INVALID_PARAM;

    // 构造WebSocket帧 (client-to-server必须设置mask bit)
    // 帧头: 2字节(最小) + mask key(4字节) + payload
    // 最大可能: 2 + 8(extended len) + 4(mask) + len
    // 但我们限制payload为65535，所以最大帧: 2 + 2 + 4 + 65535 = 65543
    char frame[16];  // 仅存头部，实际数据直接send
    char mask_key[4];

    // 生成随机mask key
    generate_random_bytes((unsigned char*)mask_key, 4);

    frame[0] = 0x81;  // FIN + text frame (client-to-server)
    int mask_bit = 0x80;  // MASK bit 必须为1

    int header_len;
    if (len < 126) {
        frame[1] = mask_bit | (unsigned char)len;
        header_len = 2;
    } else if (len < 65536) {
        frame[1] = mask_bit | 126;
        frame[2] = (len >> 8) & 0xFF;
        frame[3] = len & 0xFF;
        header_len = 4;
    } else {
        // 超出支持范围
        set_error("Payload too large");
        return AERO_WS_SEND_ERROR;
    }

    // 发送帧头
    if (send_all(sock, frame, header_len) != 0) {
        return AERO_WS_SEND_ERROR;
    }

    // 发送mask key
    if (send_all(sock, mask_key, 4) != 0) {
        return AERO_WS_SEND_ERROR;
    }

    // 发送mask后的payload (使用临时buffer避免修改原数据)
    char masked[4096];
    int chunk_size = sizeof(masked);
    int sent_total = 0;

    while (sent_total < len) {
        int chunk = (len - sent_total < chunk_size) ? (len - sent_total) : chunk_size;
        for (int i = 0; i < chunk; i++) {
            masked[i] = data[sent_total + i] ^ mask_key[(sent_total + i) % 4];
        }
        if (send_all(sock, masked, chunk) != 0) {
            return AERO_WS_SEND_ERROR;
        }
        sent_total += chunk;
    }

    return AERO_WS_OK;
}

// 客户端发送的控制帧（Pong/Close）同样必须带 mask（RFC 6455 §5.1）。
static int websocket_send_control_masked(SOCKET sock, unsigned char opcode, const char* payload, int len) {
    unsigned char frame[6 + 125];
    unsigned char mask_key[4];
    if (len < 0 || len > 125) return AERO_WS_INVALID_PARAM;

    generate_random_bytes(mask_key, 4);
    frame[0] = (unsigned char)(0x80 | opcode);
    frame[1] = (unsigned char)(0x80 | len);
    memcpy(frame + 2, mask_key, 4);
    for (int i = 0; i < len; i++) {
        frame[6 + i] = (unsigned char)payload[i] ^ mask_key[i % 4];
    }
    return send_all(sock, (const char*)frame, 6 + len);
}

// WebSocket接收（服务器响应，无需mask）
static int websocket_recv(struct AeroWSContext* ctx, char* buffer, int buf_size, int timeout_ms) {
    SOCKET sock = ctx->sock;
    if (buf_size <= 0) return AERO_WS_INVALID_PARAM;
    for (;;) {
        if (ctx->handshake_pending_len == 0) {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(sock, &fds);
            struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
            int result = select((int)sock + 1, &fds, NULL, NULL, &tv);
            if (result <= 0) return result == 0 ? 0 : -1;
        }

        unsigned char header[10];
        if (recv_exact_buffered(sock, (char*)header, 2, ctx->handshake_pending,
                                &ctx->handshake_pending_len) != 0) return -1;
        int fin = (header[0] & 0x80) != 0;
        int opcode = header[0] & 0x0F;
        int masked = (header[1] & 0x80) != 0;
        uint64_t length = header[1] & 0x7F;
        if (length == 126) {
            if (recv_exact_buffered(sock, (char*)header + 2, 2, ctx->handshake_pending,
                                    &ctx->handshake_pending_len) != 0) return -1;
            length = ((uint64_t)header[2] << 8) | header[3];
        } else if (length == 127) {
            if (recv_exact_buffered(sock, (char*)header + 2, 8, ctx->handshake_pending,
                                    &ctx->handshake_pending_len) != 0) return -1;
            length = 0;
            for (int i = 2; i < 10; i++) length = (length << 8) | header[i];
        }
        if (masked || length >= (uint64_t)buf_size ||
            length + (uint64_t)ctx->fragment_len >= (uint64_t)buf_size ||
            length + (uint64_t)ctx->fragment_len >= sizeof(ctx->fragment) ||
            (opcode >= 8 && (!fin || length > 125)) ||
            (opcode != WS_OP_TEXT && opcode != 0 && opcode != WS_OP_PING &&
             opcode != WS_OP_PONG && opcode != WS_OP_CLOSE)) {
            set_error("Invalid or oversized WebSocket frame");
            return -1;
        }
        char payload[4096];
        if (recv_exact_buffered(sock, payload, (int)length, ctx->handshake_pending,
                                &ctx->handshake_pending_len) != 0) return -1;
        if (opcode == WS_OP_PING) {
            if (websocket_send_control_masked(sock, WS_OP_PONG, payload, (int)length) != 0) return -1;
            continue;
        }
        if (opcode == WS_OP_PONG) continue;
        if (opcode == WS_OP_CLOSE) {
            websocket_send_control_masked(sock, WS_OP_CLOSE, NULL, 0);
            set_error("WebSocket connection closed");
            return -1;
        }
        if (opcode == 0 && !ctx->fragment_active) {
            set_error("Unexpected WebSocket continuation");
            return -1;
        }
        if (opcode == WS_OP_TEXT && ctx->fragment_active) {
            set_error("Nested WebSocket text frame");
            return -1;
        }
        if (opcode == WS_OP_TEXT && !fin) ctx->fragment_active = 1;
        if (ctx->fragment_active) {
            memcpy(ctx->fragment + ctx->fragment_len, payload, (size_t)length);
            ctx->fragment_len += (int)length;
            if (!fin) continue;
            memcpy(buffer, ctx->fragment, (size_t)ctx->fragment_len);
            buffer[ctx->fragment_len] = '\0';
            int count = ctx->fragment_len;
            ctx->fragment_active = 0;
            ctx->fragment_len = 0;
            return count;
        }
        memcpy(buffer, payload, (size_t)length);
        buffer[length] = '\0';
        return (int)length;
    }
}

// ============================================
// API实现
// ============================================

const char* aero_ws_version(void) {
    return "1.0.0";
}

const char* aero_ws_get_error(void) {
    return g_error_msg;
}

AeroWSHandle aero_ws_create(const char* host, int port) {
    if (host == NULL || port <= 0 || port > 65535) {
        set_error("Invalid parameters");
        return NULL;
    }

    struct AeroWSContext* ctx = (struct AeroWSContext*)malloc(sizeof(struct AeroWSContext));
    if (ctx == NULL) {
        set_error("Out of memory");
        return NULL;
    }

    memset(ctx, 0, sizeof(struct AeroWSContext));
    strncpy(ctx->host, host, sizeof(ctx->host) - 1);
    ctx->port = port;
    ctx->sock = INVALID_SOCKET;
    ctx->connected = 0;
    ctx->running = 0;
    ctx->states_pending = false;

#ifdef _WIN32
    ctx->states_mutex = CreateMutex(NULL, FALSE, NULL);
    ctx->states_cv = CreateEvent(NULL, FALSE, FALSE, NULL);
#else
    pthread_mutex_init(&ctx->states_mutex, NULL);
    pthread_cond_init(&ctx->states_cv, NULL);
#endif

    return (AeroWSHandle)ctx;
}

void aero_ws_destroy(AeroWSHandle handle) {
    if (handle == NULL) return;

    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;
    aero_ws_disconnect(handle);

#ifdef _WIN32
    if (ctx->states_mutex) CloseHandle(ctx->states_mutex);
    if (ctx->states_cv) CloseHandle(ctx->states_cv);
#else
    pthread_mutex_destroy(&ctx->states_mutex);
    pthread_cond_destroy(&ctx->states_cv);
#endif

    free(ctx);
}

int aero_ws_connect(AeroWSHandle handle, int timeout_ms) {
    if (handle == NULL || timeout_ms <= 0) return AERO_WS_INVALID_PARAM;

    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;

    // Reconnecting must not leak the previous socket or receive thread.
    if (ctx->connected || ctx->sock != INVALID_SOCKET) {
        aero_ws_disconnect(handle);
    }

    ctx->handshake_pending_len = 0;
    ctx->fragment_len = 0;
    ctx->fragment_active = 0;
    ctx->sock = create_socket();
    if (ctx->sock == INVALID_SOCKET) {
        set_error("Failed to create socket");
        return AERO_WS_ERROR;
    }

    int result = connect_socket(ctx->sock, ctx->host, ctx->port, timeout_ms);
    if (result != AERO_WS_OK) {
        close_socket(ctx->sock);
        ctx->sock = INVALID_SOCKET;
        return result;
    }

    result = websocket_handshake(ctx->sock, ctx->host, ctx->port,
                                 ctx->handshake_pending, &ctx->handshake_pending_len);
    if (result != AERO_WS_OK) {
        close_socket(ctx->sock);
        ctx->sock = INVALID_SOCKET;
        return result;
    }

    ctx->connected = 1;

    if (ctx->connect_cb) {
        ctx->connect_cb(1, ctx->connect_userdata);
    }

    return AERO_WS_OK;
}

void aero_ws_disconnect(AeroWSHandle handle) {
    if (handle == NULL) return;

    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;

    ctx->running = 0;

    SOCKET sock = ctx->sock;
    if (sock != INVALID_SOCKET) {
        ctx->sock = INVALID_SOCKET;
        close_socket(sock);
    }

#ifdef _WIN32
    if (ctx->thread) {
        WaitForSingleObject(ctx->thread, INFINITE);
        CloseHandle(ctx->thread);
        ctx->thread = NULL;
    }
#else
    if (ctx->thread) {
        pthread_join(ctx->thread, NULL);
        ctx->thread = 0;
    }
#endif

    if (ctx->connected && ctx->connect_cb) {
        ctx->connect_cb(0, ctx->connect_userdata);
    }

    ctx->connected = 0;
}

int aero_ws_is_connected(AeroWSHandle handle) {
    if (handle == NULL) return 0;
    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;
    return ctx->connected;
}

void aero_ws_set_connect_callback(AeroWSHandle handle, ConnectionCallback callback, void* userdata) {
    if (handle == NULL) return;
    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;
    ctx->connect_cb = callback;
    ctx->connect_userdata = userdata;
}

void aero_ws_set_message_callback(AeroWSHandle handle, MessageCallback callback, void* userdata) {
    if (handle == NULL) return;
    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;
    ctx->message_cb = callback;
    ctx->message_userdata = userdata;
}

int aero_ws_set_joint(AeroWSHandle handle, const char* joint_id, float angle, int duration_ms) {
    if (handle == NULL || !is_valid_joint_id_value(joint_id) || !is_valid_angle_value(angle) || !is_valid_duration_value(duration_ms)) {
        return AERO_WS_INVALID_PARAM;
    }

    char json[512];
    int written = snprintf(json, sizeof(json),
        "{\"type\":\"joint_control\",\"timestamp\":%ld,\"data\":{\"joint_id\":\"%s\",\"angle\":%.1f,\"duration_ms\":%d}}",
        (long)time(NULL), joint_id, angle, duration_ms
    );
    if (written < 0 || written >= (int)sizeof(json)) return AERO_WS_INVALID_PARAM;

    return aero_ws_send_raw(handle, json);
}

int aero_ws_set_joints(AeroWSHandle handle, AeroJoint* joints, int count, int duration_ms) {
    if (handle == NULL || joints == NULL || count <= 0 || count > JOINT_COUNT || !is_valid_duration_value(duration_ms)) {
        return AERO_WS_INVALID_PARAM;
    }

    char json[4096];
    int used = snprintf(json, sizeof(json),
        "{\"type\":\"multi_joint_control\",\"timestamp\":%ld,\"data\":{\"joints\":[",
        (long)time(NULL)
    );
    if (used < 0 || used >= (int)sizeof(json)) return AERO_WS_INVALID_PARAM;

    for (int i = 0; i < count; i++) {
        if (!is_valid_joint_id_value(joints[i].joint_id) || !is_valid_angle_value(joints[i].angle)) {
            return AERO_WS_INVALID_PARAM;
        }
        int remaining = (int)sizeof(json) - used;
        int written = snprintf(json + used, remaining, "%s{\"joint_id\":\"%s\",\"angle\":%.1f}",
            (i > 0) ? "," : "", joints[i].joint_id, joints[i].angle);
        if (written < 0 || written >= remaining) return AERO_WS_INVALID_PARAM;
        used += written;
    }

    int remaining = (int)sizeof(json) - used;
    int written = snprintf(json + used, remaining, "],\"duration_ms\":%d}}", duration_ms);
    if (written < 0 || written >= remaining) return AERO_WS_INVALID_PARAM;

    return aero_ws_send_raw(handle, json);
}

int aero_ws_get_states(AeroWSHandle handle, AeroStates* states, int max_count) {
    if (handle == NULL || states == NULL || max_count <= 0) return AERO_WS_INVALID_PARAM;

    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;

    if (!ctx->connected || ctx->sock == INVALID_SOCKET) {
        return AERO_WS_NOT_CONNECTED;
    }

    states->joints = NULL;
    states->count = 0;

#ifdef _WIN32
    WaitForSingleObject(ctx->states_mutex, INFINITE);
    ctx->states_pending = true;
    ctx->states_response[0] = '\0';
    ctx->states_response_len = 0;
    ResetEvent(ctx->states_cv);
    ReleaseMutex(ctx->states_mutex);
#else
    pthread_mutex_lock(&ctx->states_mutex);
    ctx->states_pending = true;
    ctx->states_response[0] = '\0';
    ctx->states_response_len = 0;
    pthread_mutex_unlock(&ctx->states_mutex);
#endif

    char json[256];
    snprintf(json, sizeof(json),
        "{\"type\":\"get_states\",\"timestamp\":%ld}",
        (long)time(NULL)
    );

    if (websocket_send(ctx->sock, json, (int)strlen(json)) != AERO_WS_OK) {
#ifdef _WIN32
        WaitForSingleObject(ctx->states_mutex, INFINITE);
        ctx->states_pending = false;
        ReleaseMutex(ctx->states_mutex);
#else
        pthread_mutex_lock(&ctx->states_mutex);
        ctx->states_pending = false;
        pthread_mutex_unlock(&ctx->states_mutex);
#endif
        return AERO_WS_SEND_ERROR;
    }

    if (ctx->running) {
#ifdef _WIN32
        DWORD wait_result = WaitForSingleObject(ctx->states_cv, 5000);
        WaitForSingleObject(ctx->states_mutex, INFINITE);
        if (wait_result != WAIT_OBJECT_0) {
            ctx->states_pending = false;
            ReleaseMutex(ctx->states_mutex);
            set_error("get_states timeout");
            return AERO_WS_TIMEOUT;
        }
        int parsed = parse_states_response(ctx->states_response, states, max_count);
        ReleaseMutex(ctx->states_mutex);
#else
        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += 5;

        pthread_mutex_lock(&ctx->states_mutex);
        int wait_result = 0;
        while (ctx->states_pending && wait_result == 0) {
            wait_result = pthread_cond_timedwait(&ctx->states_cv, &ctx->states_mutex, &deadline);
        }
        if (ctx->states_pending) {
            ctx->states_pending = false;
            pthread_mutex_unlock(&ctx->states_mutex);
            set_error("get_states timeout");
            return AERO_WS_TIMEOUT;
        }
        int parsed = parse_states_response(ctx->states_response, states, max_count);
        pthread_mutex_unlock(&ctx->states_mutex);
#endif
        if (parsed < 0) {
            set_error("Failed to parse states response");
            return AERO_WS_ERROR;
        }
        return parsed;
    }

    char buffer[4096];
    int waited = 0;
    const int timeout_ms = 5000;
    const int poll_interval = 100;

    while (waited < timeout_ms) {
        int len = websocket_recv(ctx, buffer, sizeof(buffer) - 1, poll_interval);
        if (len < 0) {
#ifdef _WIN32
            WaitForSingleObject(ctx->states_mutex, INFINITE);
            ctx->states_pending = false;
            ReleaseMutex(ctx->states_mutex);
#else
            pthread_mutex_lock(&ctx->states_mutex);
            ctx->states_pending = false;
            pthread_mutex_unlock(&ctx->states_mutex);
#endif
            set_error("get_states receive failed");
            return AERO_WS_RECV_ERROR;
        }
        if (len > 0) {
            if (strstr(buffer, "\"type\"") && strstr(buffer, "\"states_response\"")) {
                int parsed = parse_states_response(buffer, states, max_count);
#ifdef _WIN32
                WaitForSingleObject(ctx->states_mutex, INFINITE);
                ctx->states_pending = false;
                ReleaseMutex(ctx->states_mutex);
#else
                pthread_mutex_lock(&ctx->states_mutex);
                ctx->states_pending = false;
                pthread_mutex_unlock(&ctx->states_mutex);
#endif
                if (parsed < 0) {
                    set_error("Failed to parse states response");
                    return AERO_WS_ERROR;
                }
                return parsed;
            }
            if (ctx->message_cb) {
                ctx->message_cb(buffer, ctx->message_userdata);
            }
        }
        waited += poll_interval;
    }

#ifdef _WIN32
    WaitForSingleObject(ctx->states_mutex, INFINITE);
    ctx->states_pending = false;
    ReleaseMutex(ctx->states_mutex);
#else
    pthread_mutex_lock(&ctx->states_mutex);
    ctx->states_pending = false;
    pthread_mutex_unlock(&ctx->states_mutex);
#endif
    set_error("get_states timeout");
    return AERO_WS_TIMEOUT;
}

void aero_ws_free_states(AeroStates* states) {
    if (states == NULL) return;
    free(states->joints);
    states->joints = NULL;
    states->count = 0;
}

int aero_ws_homing(AeroWSHandle handle) {
    if (handle == NULL) return AERO_WS_INVALID_PARAM;

    char json[256];
    snprintf(json, sizeof(json),
        "{\"type\":\"homing\",\"timestamp\":%ld}",
        (long)time(NULL)
    );

    return aero_ws_send_raw(handle, json);
}

int aero_ws_send_raw(AeroWSHandle handle, const char* json) {
    if (handle == NULL || json == NULL) return AERO_WS_INVALID_PARAM;

    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;

    if (!ctx->connected || ctx->sock == INVALID_SOCKET) {
        return AERO_WS_NOT_CONNECTED;
    }

    if (websocket_send(ctx->sock, json, (int)strlen(json)) != AERO_WS_OK) {
        return AERO_WS_SEND_ERROR;
    }

    return AERO_WS_OK;
}

// 接收线程函数（Windows）
#ifdef _WIN32
static DWORD WINAPI receive_thread(LPVOID param) {
#else
static void* receive_thread(void* param) {
#endif
    struct AeroWSContext* ctx = (struct AeroWSContext*)param;
    char buffer[4096];

    while (ctx->running && ctx->connected) {
        int len = websocket_recv(ctx, buffer, sizeof(buffer) - 1, 100);
        if (len > 0) {
            int handled_states = 0;
            if (strstr(buffer, "\"type\"") && strstr(buffer, "\"states_response\"")) {
#ifdef _WIN32
                WaitForSingleObject(ctx->states_mutex, INFINITE);
                if (ctx->states_pending) {
                    int copy_len = len < (int)sizeof(ctx->states_response) - 1 ? len : (int)sizeof(ctx->states_response) - 1;
                    memcpy(ctx->states_response, buffer, copy_len);
                    ctx->states_response[copy_len] = '\0';
                    ctx->states_response_len = copy_len;
                    ctx->states_pending = false;
                    SetEvent(ctx->states_cv);
                    handled_states = 1;
                }
                ReleaseMutex(ctx->states_mutex);
#else
                pthread_mutex_lock(&ctx->states_mutex);
                if (ctx->states_pending) {
                    int copy_len = len < (int)sizeof(ctx->states_response) - 1 ? len : (int)sizeof(ctx->states_response) - 1;
                    memcpy(ctx->states_response, buffer, copy_len);
                    ctx->states_response[copy_len] = '\0';
                    ctx->states_response_len = copy_len;
                    ctx->states_pending = false;
                    pthread_cond_signal(&ctx->states_cv);
                    handled_states = 1;
                }
                pthread_mutex_unlock(&ctx->states_mutex);
#endif
            }
            if (!handled_states && ctx->message_cb) {
                ctx->message_cb(buffer, ctx->message_userdata);
            }
        } else if (len < 0) {
            break;
        }
    }

    ctx->running = 0;
    ctx->connected = 0;

    if (ctx->connect_cb) {
        ctx->connect_cb(0, ctx->connect_userdata);
    }

#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

int aero_ws_start_receive(AeroWSHandle handle) {
    if (handle == NULL) return AERO_WS_INVALID_PARAM;

    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;
    if (!ctx->connected) return AERO_WS_NOT_CONNECTED;
    if (ctx->running) return AERO_WS_OK;

    ctx->running = 1;

#ifdef _WIN32
    ctx->thread = CreateThread(NULL, 0, receive_thread, ctx, 0, NULL);
    if (ctx->thread == NULL) {
        ctx->running = 0;
        return AERO_WS_ERROR;
    }
#else
    if (pthread_create(&ctx->thread, NULL, receive_thread, ctx) != 0) {
        ctx->running = 0;
        return AERO_WS_ERROR;
    }
#endif

    return AERO_WS_OK;
}

void aero_ws_stop_receive(AeroWSHandle handle) {
    if (handle == NULL) return;
    struct AeroWSContext* ctx = (struct AeroWSContext*)handle;
    ctx->running = 0;
}
