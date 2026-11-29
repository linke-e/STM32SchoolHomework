// ============================================================================
// payload_cli.cpp — TV-PAYLOAD 适配器宿主端。
// stdin 行协议：V <msg_type_hex> <payload hex bytes...>
// 输出（全部单行；文本字段经 sanitize 输出，CR-T02-3）：
//   VALID 1|0 ; WARN <count> ; ERR <first error or -> ; WARNTEXT <warn0>
// ============================================================================
#include "../../src/core/payload_codec.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

using namespace gw;

// CR-T02-3：错误/告警文本可能内嵌输入值（含换行等控制字节），输出前净化为
// 单行可打印（非可打印 → '?'），保证行协议稳定、防日志注入。
static void sanitize_line(const char* in, char* out, size_t cap) {
    size_t o = 0;
    for (const char* p = in; *p && o + 1 < cap; ++p) {
        unsigned char c = (unsigned char)*p;
        out[o++] = (c >= 0x20 && c <= 0x7E) ? (char)c : '?';
    }
    out[o] = 0;
}

int main() {
    static PayloadCodec codec;
    codec.begin();
    char line[4096];
    char clean[512];
    while (fgets(line, sizeof(line), stdin)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (n == 0 || line[0] == '#') continue;
        if (line[0] != 'V') continue;
        uint8_t type = (uint8_t)strtoul(line + 2, 0, 16);
        const char* p = line + 2;
        while (*p && *p != ' ') ++p;
        uint8_t buf[2048];
        int cnt = 0;
        while (*p && cnt < (int)sizeof(buf)) {
            while (*p == ' ') ++p;
            if (!*p) break;
            char tmp[3] = {p[0], p[1], 0};
            buf[cnt++] = (uint8_t)strtoul(tmp, 0, 16);
            p += 2;
        }
        bool ok = codec.validate(type, buf, (uint16_t)cnt);
        printf("VALID %d\n", ok ? 1 : 0);
        printf("WARN %u\n", (unsigned)codec.last.warn_count);
        sanitize_line(ok ? "-" : codec.last.error, clean, sizeof(clean));
        printf("ERR %s\n", clean);
        sanitize_line(codec.last.warn0, clean, sizeof(clean));
        printf("WARNTEXT %s\n", clean);
        sanitize_line(codec.last.warn_count > 1 ? codec.last.warn1 : "-", clean,
                      sizeof(clean));
        printf("WARNTEXT2 %s\n", clean);
        fflush(stdout);
    }
    return 0;
}
