// test_nimd.c - niche/edge-case tester for nimd NGP server (fixed reader)
// Assumes nimd is already running on localhost:PORT.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <ctype.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#define BUF_SZ 4096

static int  connect_to_server(int port);
static int  send_all(int fd, const char *buf, size_t len);
static int  recv_accum(int fd, char *buf, size_t sz, int total_timeout_ms);
static void hex_dump(const char *label, const char *buf, int n);
static void build_ngp(char *out, size_t outsz, const char *type, int nf, const char *f1, const char *f2, const char *f3);

// individual tests
static int test_name_exact_72(int port);
static int test_open_empty_name(int port);
static int test_multi_message_single_send(int port);
static int test_unknown_type(int port);
static int test_whitespace_move(int port);
// static int test_move_before_open(int port);
// static int test_invalid_numeric_forfeit(int port);

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s PORT\n", argv[0]);
        return 1;
    }
    int port = atoi(argv[1]);
    if (port <= 0 || port > 65535) {
        fprintf(stderr, "Bad port: %s\n", argv[1]);
        return 1;
    }
    int fails = 0;
    if (!test_name_exact_72(port))        fails++;
    if (!test_open_empty_name(port))      fails++;
    if (!test_multi_message_single_send(port)) fails++;
    if (!test_unknown_type(port))         fails++;
    if (!test_whitespace_move(port))      fails++;
    // if (!test_move_before_open(port))     fails++;
    // if (!test_invalid_numeric_forfeit(port)) fails++;
    if (fails == 0) {
        printf("\nALL TESTS PASSED\n");
        return 0;
    } else {
        printf("\n%d TEST(S) FAILED\n", fails);
        return 1;
    }
}

static int connect_to_server(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }
    struct sockaddr_in adr;
    memset(&adr, 0, sizeof(adr));
    adr.sin_family = AF_INET;
    adr.sin_port   = htons(port);
    adr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&adr, sizeof(adr)) < 0) {
        perror("connect");
        close(fd);
        return -1;
    }
    return fd;
}

static int send_all(int fd, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("send");
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

/*
 * recv_accum: accumulate all data available within total_timeout_ms.
 *  loop select/recv until there's a pause in data or timeout
 * Returns number of bytes stored in buf, or -1 on error.
 */
static int recv_accum(int fd, char *buf, size_t sz, int total_timeout_ms) {
    int total= 0;
    int remaining = total_timeout_ms;
    while (remaining > 0 && total < (int)sz - 1) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv;
        // use small slices
        int slice = remaining > 100 ? 100 : remaining;
        tv.tv_sec  = slice / 1000;
        tv.tv_usec = (slice % 1000) * 1000;
        int rc = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (rc < 0) {
            perror("select");
            return -1;
        }
        if (rc == 0) {
            // no more data this slice
            remaining -= slice;
            // if  already have some data, break; otherwise continue trying
            if (total > 0) break;
            continue;
        }
        ssize_t n = recv(fd, buf + total, sz - 1 - total, 0);
        if (n < 0) {
            perror("recv");
            return -1;
        }
        if (n == 0) {
            // EOF
            break;
        }
        total += (int)n;
        // heuristic: small messages are usually done in one or two recvs
        //  just loop until timeout or no more data
    }
    buf[total] = '\0';
    return total;
}

static void hex_dump(const char *label, const char *buf, int n) {
    printf("%s (%d bytes):\n", label, n);
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (isprint(c)) printf("%c", c);
        else printf("\\x%02x", c);
    }
    printf("\n");
}
static void build_ngp(char *out, size_t outsz,
                      const char *type,
                      int nf, const char *f1,
                      const char *f2, const char *f3) {
    char payload[256];
    int  p = 0;
    for (int i = 0; i < 4 && type[i]; i++) {
        payload[p++] = type[i];
    }
    payload[p++] = '|';
    const char *fs[3] = { f1, f2, f3 };
    for (int i = 0; i < nf; i++) {
        const char *f = fs[i];
        if (!f) f = "";
        int fl = (int)strlen(f);
        if (p + fl + 1 >= (int)sizeof(payload)) break;
        memcpy(payload + p, f, fl);
        p += fl;
        payload[p++] = '|';
    }
    int mlen = p;
    if (mlen > 99) mlen = 99; // protocol limit, but  won't hit it here

    snprintf(out, outsz, "0|%02d|%.*s", mlen, mlen, payload);
}

// Test 1: name length boundary: exactly 72 chars should be accepted (WAIT)
static int test_name_exact_72(int port) {
    printf("\n[TEST] name_exact_72\n");
    int fd = connect_to_server(port);
    if (fd < 0) return 0;
    char name[73 + 1];
    memset(name, 'A', 72);
    name[72] = '\0';
    char msg[256];
    build_ngp(msg, sizeof(msg), "OPEN", 1, name, NULL, NULL);
    printf("SEND: %s\n", msg);
    if (send_all(fd, msg, strlen(msg)) < 0) {
        close(fd);
        return 0;
    }
    char buf[BUF_SZ];
    int n = recv_accum(fd, buf, sizeof(buf), 1000);
    if (n <= 0) {
        printf("FAIL: no response / error\n");
        close(fd);
        return 0;
    }
    hex_dump("RECV", buf, n);
    if (strstr(buf, "WAIT|")) {
        printf("PASS: 72-char name accepted (WAIT)\n");
        close(fd);
        return 1;
    } else {
        printf("FAIL: expected WAIT for 72-char name\n");
        close(fd);
        return 0;
    }
}

// Test 2: empty name (OPEN with empty field) ->  server treats as Long Name
static int test_open_empty_name(int port) {
    printf("\n[TEST] open_empty_name\n");
    int fd = connect_to_server(port);
    if (fd < 0) return 0;
    const char *msg = "0|06|OPEN||";
    printf("SEND: %s\n", msg);
    if (send_all(fd, msg, strlen(msg)) < 0) {
        close(fd);
        return 0;
    }
    char buf[BUF_SZ];
    int n = recv_accum(fd, buf, sizeof(buf), 1000);
    if (n <= 0) {
        printf("FAIL: no response / error\n");
        close(fd);
        return 0;
    }
    hex_dump("RECV", buf, n);
    // ho() does nl == 0 -> "21 Long Name"
    if (strstr(buf, "FAIL|21 Long Name|")) {
        printf("PASS: empty name rejected with 21 Long Name\n");
        close(fd);
        return 1;
    } else {
        printf("FAIL: expected 21 Long Name for empty name\n");
        close(fd);
        return 0;
    }
}

// Test 3: multiple messages in one TCP send:
//   OPEN Alice, then immediately MOVE 0 1 (before game starts).
// Expect: WAIT, then FAIL 24 Not Playing.
static int test_multi_message_single_send(int port) {
    printf("\n[TEST] multi_message_single_send\n");
    int fd = connect_to_server(port);
    if (fd< 0) return 0;
    char m1[128], m2[128];
    build_ngp(m1, sizeof(m1), "OPEN", 1, "Alice", NULL, NULL);
    build_ngp(m2, sizeof(m2), "MOVE", 2, "0", "1", NULL);
    char combo[256];
    snprintf(combo, sizeof(combo), "%s%s", m1, m2);
    printf("SEND (combined): %s\n", combo);
    if (send_all(fd, combo, strlen(combo)) < 0) {
        close(fd);
        return 0;
    }
    char buf[BUF_SZ];
    int n = recv_accum(fd, buf, sizeof(buf), 1000);
    if (n<= 0) {
        printf("FAIL: no response / error\n");
        close(fd);
        return 0;
    }
    hex_dump("RECV", buf, n);
    if (strstr(buf, "WAIT|") && strstr(buf, "FAIL|24 Not Playing|")) {
        printf("PASS: combined OPEN+MOVE -> WAIT then FAIL 24\n");
        close(fd);
        return 1;
    } else {
        printf("FAIL: expected WAIT + FAIL 24 Not Playing in combined-send test\n");
        close(fd);
        return 0;
    }
}

// Test 4: unknown message type from client -> 10 Invalid
static int test_unknown_type(int port) {
    printf("\n[TEST] unknown_type\n");
    int fd = connect_to_server(port);
    if (fd < 0) return 0;
    const char *msg = "0|05|XXXX|";
    printf("SEND: %s\n", msg);
    if (send_all(fd, msg, strlen(msg)) < 0) {
        close(fd);
        return 0;
    }
    char buf[BUF_SZ];
    int n = recv_accum(fd, buf, sizeof(buf), 1000);
    if (n<= 0) {
        printf("FAIL: no response / error\n");
        close(fd);
        return 0;
    }
    hex_dump("RECV", buf, n);
    if (strstr(buf, "FAIL|10 Invalid|")) {
        printf("PASS: unknown type -> FAIL 10 Invalid\n");
        close(fd);
        return 1;
    } else {
        printf("FAIL: expected FAIL 10 Invalid for unknown type\n");
        close(fd);
        return 0;
    }
}

// Test 5: MOVE with whitespace around numbers (e.g., " 0 " and " 1 ").
static int test_whitespace_move(int port) {
    printf("\n[TEST] whitespace_move\n");
    int a = connect_to_server(port);
    int b = connect_to_server(port);
    if (a < 0 || b < 0) {
        if (a >= 0) close(a);
        if (b >= 0) close(b);
        return 0;
    }
    char msg[128];
    char buf[BUF_SZ];
    int  n;
    build_ngp(msg, sizeof(msg), "OPEN", 1, "Alice", NULL, NULL);
    printf("SEND Alice: %s\n", msg);
    send_all(a, msg, strlen(msg));
    build_ngp(msg, sizeof(msg), "OPEN", 1, "Bob", NULL, NULL);
    printf("SEND Bob:   %s\n", msg);
    send_all(b, msg, strlen(msg));
    // Drain from both sockets
    n = recv_accum(a, buf, sizeof(buf), 1000);
    if (n > 0) hex_dump("Alice initial", buf, n);
    n = recv_accum(b, buf, sizeof(buf), 1000);
    if (n > 0) hex_dump("Bob initial", buf, n);
    // It's Alice's turn initially Send MOVE with spaces: " 0 " and " 1 ".
    const char *pile = " 0 ";
    const char *qty  = " 1 ";
    build_ngp(msg, sizeof(msg), "MOVE", 2, pile, qty, NULL);
    printf("SEND Alice MOVE (whitespace): %s\n", msg);
    send_all(a, msg, strlen(msg));
    int ok = 1;
    n = recv_accum(a, buf, sizeof(buf), 1000);
    if (n> 0) {
        hex_dump("Alice after MOVE", buf, n);
        if (strstr(buf, "FAIL|")) ok = 0;
    }
    n = recv_accum(b, buf, sizeof(buf), 1000);
    if (n > 0) {
        hex_dump("Bob after MOVE", buf, n);
        if (strstr(buf, "FAIL|")) ok = 0;
    }
    close(a);
    close(b);
    if (ok) {
        printf("PASS: MOVE with whitespace parsed successfully\n");
        return 1;
    } else {
        printf("FAIL: MOVE with whitespace caused FAIL\n");
        return 0;
    }
}

