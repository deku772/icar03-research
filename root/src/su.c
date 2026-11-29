/* iCAR03 su - bridge to the vendor's unauthenticated root telnetd (127.0.0.1:23) */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static int rootfd(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(23);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { close(fd); return -1; }
    return fd;
}

static char *strip_iac_cr(char *buf, size_t n, size_t *outlen) {
    char *o = malloc(n + 1); size_t i = 0, k = 0;
    while (i < n) {
        unsigned char c = (unsigned char)buf[i];
        if (c == 0xff && i + 1 < n) {
            unsigned char t = (unsigned char)buf[i+1];
            if (t == 0xff) { i += 2; o[k++] = (char)0xff; continue; }
            if (t == 0xfa) {
                size_t j = i + 2;
                while (j + 1 < n && !((unsigned char)buf[j] == 0xff && (unsigned char)buf[j+1] == 0xf0)) j++;
                i = j + 2; continue;
            }
            i += 3; continue;
        }
        if (c == '\r') {
            if (i + 1 < n && buf[i+1] == '\r') { i += 2; o[k++] = '\n'; continue; }
            if (i + 1 < n && buf[i+1] == '\n') { i += 2; o[k++] = '\n'; continue; }
            i++; o[k++] = '\n'; continue;
        }
        o[k++] = (char)c; i++;
    }
    o[k] = 0; *outlen = k;
    return o;
}

/* marker looks like SUX12345 */
static int scan_marker(const char *s, size_t n, size_t from, size_t *mstart, size_t *mend) {
    for (size_t i = from; i + 5 < n; i++) {
        if (strncmp(s + i, "SUX", 3)) continue;
        size_t j = i + 3, d = 0;
        while (j < n && s[j] >= '0' && s[j] <= '9') { j++; d++; }
        if (d >= 4) { *mstart = i; *mend = j; return 1; }
    }
    return 0;
}

int main(int argc, char **argv) {
    char *cmd = NULL;
    if (argc >= 3 && strcmp(argv[1], "-c") == 0) cmd = argv[2];
    else if (argc >= 2) {
        size_t len = 0; for (int i = 1; i < argc; i++) len += strlen(argv[i]) + 2;
        cmd = calloc(1, len + 1);
        for (int i = 1; i < argc; i++) { strcat(cmd, argv[i]); if (i + 1 < argc) strcat(cmd, " "); }
    }
    int fd = rootfd();
    if (fd < 0) { fprintf(stderr, "su: root channel 127.0.0.1:23 unreachable\n"); return 1; }

    if (cmd) {
        char *pkt;
        asprintf(&pkt,
            "M=SUX$RANDOM$RANDOM\necho $M\n%s\necho $M\nexit\n", cmd);
        if (write(fd, pkt, strlen(pkt)) < 0) { perror("su: write"); return 1; }
        struct timeval tv = { 8, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        size_t cap = 1 << 16, len = 0;
        char *buf = malloc(cap); ssize_t r;
        while ((r = read(fd, buf + len, cap - len - 1)) > 0) {
            len += r;
            if (len + 4096 >= cap) { cap <<= 1; buf = realloc(buf, cap); }
        }
        size_t n; char *s = strip_iac_cr(buf, len, &n);
        size_t s1, e1, s2, e2;
        if (!(scan_marker(s, n, 0, &s1, &e1) && scan_marker(s, n, e1, &s2, &e2))) {
            fwrite(s, 1, n, stdout); return 0;
        }
        char *blk = strndup(s + e1, s2 - e1);
        char *first = strdup(cmd);
        char *nl = strchr(first, '\n'); if (nl) *nl = 0;

        char *save = NULL, *line = strtok_r(blk, "\n", &save);
        int emitted = 0;
        while (line) {
            char *t = line;
            /* strip leading prompt: ":/ # ", "127|:/ # ", "1|:/ # " */
            char *bar = strchr(t, '|');
            if (bar && bar - t < 4 && strstr(bar, ":/ #")) t = bar + 1;
            if (!strncmp(t, ":/ #", 4)) { t += 4; if (*t == ' ') t++; }
            while (*t == ' ') t++;
            size_t tl = strlen(t);
            while (tl && (t[tl-1] == ' ')) t[--tl] = 0;

            int skip = 0;
            if (!*t) skip = !emitted;
            else if (!strcmp(t, first)) skip = 1;
            else if (!strcmp(t, "echo $M") || !strcmp(t, "exit")) skip = 1;
            else if (!strncmp(t, "M=SUX", 5)) skip = 1;

            if (!skip) { printf("%s\n", t); emitted = 1; }
            line = strtok_r(NULL, "\n", &save);
        }
        free(blk); free(first);
        return 0;
    }

    struct pollfd p[2] = {{0, POLLIN, 0}, {fd, POLLIN, 0}};
    char b[4096];
    for (;;) {
        if (poll(p, 2, -1) < 0) break;
        if (p[1].revents & (POLLIN | POLLHUP)) {
            ssize_t n = read(fd, b, sizeof b);
            if (n <= 0) break;
            size_t k = 0; char out[4096];
            for (ssize_t i = 0; i < n; i++) {
                if ((unsigned char)b[i] == 0xff) { i += 2; continue; }
                if (b[i] == '\r') continue;
                out[k++] = b[i];
            }
            if (k) write(1, out, k);
        }
        if (p[0].revents & POLLIN) {
            ssize_t n = read(0, b, sizeof b);
            if (n <= 0) break;
            size_t k = 0; char out[8192];
            for (ssize_t i = 0; i < n; i++) { out[k++] = b[i]; if (b[i] == '\n') out[k++] = '\r'; }
            if (write(fd, out, k) < 0) break;
        }
    }
    return 0;
}
