// ============================================================================
// payload_cli.cpp — TV-PAYLOAD 适配器宿主端。
// stdin 行协议：V <msg_type_hex> <payload hex bytes...>
// 输出：VALID 1|0 ; WARN <count> ; ERR <first error or ->
// ============================================================================
#include "../../src/core/payload_codec.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

using namespace gw;

int main() {
    static PayloadCodec codec;
    codec.begin();
    char line[4096];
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
        printf("ERR %s\n", ok ? "-" : codec.last.error);
        fflush(stdout);
    }
    return 0;
}
