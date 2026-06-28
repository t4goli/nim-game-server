#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define MAX_CLIENTS FD_SETSIZE
#define MAX_NAME_LEN 72
#define BUF_SIZE 256

typedef enum {
    ST_FREE = 0,
    ST_INIT,
    ST_WAIT,
    ST_PLAY
} CState;

struct Gm;
typedef struct Cl {
    int    fd;
    CState st;
    char   n[MAX_NAME_LEN + 1];   // name
    int    o;                     // open_received
    struct Gm *g;                 // game ptr
    int    pnum;                  // player num (1 or 2)

    char   buf[BUF_SIZE];
    int    blen;
} Cl;

typedef struct Gm {
    Cl  *p1;
    Cl  *p2;
    int  piles[5];
    int  np;      // next player
    int  over;
} Gm;

typedef enum {
    MT_UNK = 0,
    MT_OPEN,
    MT_WAIT,
    MT_NAME,
    MT_PLAY,
    MT_MOVE,
    MT_OVER,
    MT_FAIL
} MType;

typedef struct Msg {
    MType t;
    int   nf;
    char *f[4];
} Msg;

static Cl cls[MAX_CLIENTS];
static void  ic(void);
static int   clsock(const char *ps);
static void  ml(int lfd);
static void  hnc(int lfd);
static void  hcr(Cl *c);
static int   pom(Cl *c, Msg *m, int *inv);
static MType dt(const char *s);
static void  hm(Cl *c, const Msg *m);
static void  sfc(Cl *c, const char *err);
static void  sngp(int fd, const char *type, int nf, const char *f1, const char *f2, const char *f3);
static void  sw(Cl *c);
static void  tmw(void);
static void  sg(Cl *a, Cl *b);
static void  bts(const Gm *g, char *buf, size_t sz);
static void  snp(Gm *g);
static void  spb(const Gm *g);
static void  hmv(Cl *c, const Msg *m);
static void  cc(Cl *c);
static void  hd(Cl *c);
static int   nap(const char *n, Cl *self);
static void  ho(Cl *c, const Msg *m);

static void ic(void) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        cls[i].fd   = -1;
        cls[i].st   = ST_FREE;
        cls[i].blen = 0;
        cls[i].o    = 0;
        cls[i].g    = NULL;
        cls[i].pnum = 0;
        cls[i].n[0] = '\0';
    }
}

static Cl *acl(void) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (cls[i].st == ST_FREE && cls[i].fd < 0) return &cls[i];
    }
    return NULL;
}

static int clsock(const char *ps) {
    int port = atoi(ps);
    if (port <= 0 || port > 65535) {
        fprintf(stderr, "bad port: %s\n", ps);
        exit(1);
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        exit(1);
    }
    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in adr;
    memset(&adr, 0, sizeof(adr));
    adr.sin_family      = AF_INET;
    adr.sin_addr.s_addr = htonl(INADDR_ANY);
    adr.sin_port        = htons(port);
    if (bind(fd, (struct sockaddr *)&adr, sizeof(adr)) < 0) {
        perror("bind");
        close(fd);
        exit(1);
    }
    if (listen(fd, 16) < 0) {
        perror("listen");
        close(fd);
        exit(1);
    }
    return fd;
}

int main(int ac, char **av) {
    if (ac != 2) {
        fprintf(stderr, "Usage: %s PORT\n", av[0]);
        return 1;
    }
    ic();
    int lfd = clsock(av[1]);
    printf("nimd on %s\n", av[1]);
    fflush(stdout);
    ml(lfd);
    return 0;
}

static void ml(int lfd) {
    while (1) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(lfd, &rfds);
        int mfd = lfd;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (cls[i].fd >= 0) {
                FD_SET(cls[i].fd, &rfds);
                if (cls[i].fd > mfd) mfd = cls[i].fd;
            }
        }
        int rc = select(mfd + 1, &rfds, NULL, NULL, NULL);
        if (rc < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        if (FD_ISSET(lfd, &rfds)) {
            hnc(lfd);
        }
        for (int i = 0; i < MAX_CLIENTS; i++) {
            Cl *c = &cls[i];
            if (c->fd >= 0 && FD_ISSET(c->fd, &rfds)) {
                hcr(c);
            }
        }
    }
    close(lfd);
}

static void hnc(int lfd) {
    struct sockaddr_in adr;
    socklen_t alen = sizeof(adr);
    int fd = accept(lfd, (struct sockaddr *)&adr, &alen);
    if (fd < 0) {
        perror("accept");
        return;
    }
    Cl *c = acl();
    if (!c) {
        fprintf(stderr, "too many clients\n");
        close(fd);
        return;
    }
    c->fd   = fd;
    c->st   = ST_INIT;
    c->blen = 0;
    c->o    = 0;
    c->g    = NULL;
    c->pnum = 0;
    c->n[0] = '\0';
    printf("new fd %d\n", fd);
    fflush(stdout);
}

static void hcr(Cl *c) {
    char t[128];
    ssize_t n = recv(c->fd, t, sizeof(t), 0);
    if (n <= 0) {
        if (n < 0) perror("recv");
        hd(c);
        return;
    }
    if (c->blen + n > BUF_SIZE) {
        sfc(c, "10 Invalid");
        return;
    }
    memcpy(c->buf + c->blen, t, n);
    c->blen += (int)n;
    while (1) {
        Msg m;
        int inv = 0;
        int got = pom(c, &m, &inv);
        if (inv) {
            sfc(c, "10 Invalid");
            return;
        }
        if (!got) break;
        hm(c, &m);
        if (c->fd < 0) break;
    }
}

static int pom(Cl *c, Msg *m, int *inv) {
    *inv = 0;
    if (c->blen < 5) return 0;
    char *b = c->buf;
    int   l = c->blen;
    char *p1 = memchr(b, '|', l);
    if (!p1) return 0;
    if (b[0] != '0') {
        *inv = 1;
        return 0;
    }
    char *p2 = memchr(p1 + 1, '|', (b + l) - (p1 + 1));
    if (!p2) return 0;
    if (p2 - (p1 + 1) != 2) {
        *inv = 1;
        return 0;
    }
    if (!isdigit((unsigned char)p1[1]) || !isdigit((unsigned char)p1[2])) {
        *inv = 1;
        return 0;
    }
    int mlen = (p1[1] - '0') * 10 + (p1[2] - '0');
    if (mlen < 5) {
        *inv = 1;
        return 0;
    }
    int hbytes = (int)((p2 + 1) - b);
    int tbytes = hbytes + mlen;
    if (l < tbytes) return 0;
    char *pl  = p2 + 1;
    char *end = pl + mlen;
    if (end[-1] != '|') {
        *inv = 1;
        return 0;
    }
    if (mlen < 5) {
        *inv = 1;
        return 0;
    }
    char tb[5];
    memcpy(tb, pl, 4);
    tb[4] = '\0';
    if (pl[4] != '|') {
        *inv = 1;
        return 0;
    }
    m->t = dt(tb);
    char *fs = pl + 5;
    char *p  = fs;
    int   cnt = 0;
    while (p < end && cnt < 4) {
        char *sep = memchr(p, '|', end - p);
        if (!sep) break;
        int  fl = (int)(sep - p);
        char *f = malloc(fl + 1);
        if (!f) { perror("malloc"); exit(1); }
        memcpy(f, p, fl);
        f[fl] = '\0';
        m->f[cnt++] = f;
        p = sep + 1;
    }
    m->nf = cnt;
    int rem = l - tbytes;
    if (rem > 0) memmove(b, b + tbytes, rem);
    c->blen = rem;
    return 1;
}

static MType dt(const char *s) {
    if (strcmp(s, "OPEN") == 0) return MT_OPEN;
    if (strcmp(s, "WAIT") == 0) return MT_WAIT;
    if (strcmp(s, "NAME") == 0) return MT_NAME;
    if (strcmp(s, "PLAY") == 0) return MT_PLAY;
    if (strcmp(s, "MOVE") == 0) return MT_MOVE;
    if (strcmp(s, "OVER") == 0) return MT_OVER;
    if (strcmp(s, "FAIL") == 0) return MT_FAIL;
    return MT_UNK;
}

static void sngp(int fd, const char *type,
                 int nf, const char *f1,
                 const char *f2, const char *f3) {
    char pl[128];
    int  p = 0;
    for (int i = 0; i < 4; i++) pl[p++] = type[i];
    pl[p++] = '|';
    const char *fs[3] = { f1, f2, f3 };
    for (int i = 0; i < nf; i++) {
        const char *f = fs[i];
        if (!f) f = "";
        int fl = (int)strlen(f);
        memcpy(pl + p, f, fl);
        p += fl;
        pl[p++] = '|';
    }
    int mlen = p;
    char hdr[16];
    snprintf(hdr, sizeof(hdr), "0|%02d|", mlen);
    send(fd, hdr, strlen(hdr), 0);
    send(fd, pl, mlen, 0);
}

static void sw(Cl *c) {
    sngp(c->fd, "WAIT", 0, NULL, NULL, NULL);
}

static void sfc(Cl *c, const char *err) {
    int in_game = (c->st == ST_PLAY && c->g != NULL);
    sngp(c->fd, "FAIL", 1, err, NULL, NULL);
    if (in_game && strcmp(err, "10 Invalid") == 0) {
        hd(c);   // hd() will close c send over forfeit to opponent and free g
    } else {
        cc(c);   // normal just close client
    }
}

static void cc(Cl *c) {
    if (c->fd >= 0) close(c->fd);
    c->fd   = -1;
    c->st   = ST_FREE;
    c->blen = 0;
    c->o    = 0;
    c->n[0] = '\0';
    c->pnum = 0;
    c->g    = NULL;
}

static int nap(const char *nm, Cl *self) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        Cl *c = &cls[i];
        if (c == self) continue;
        if (c->fd < 0) continue;
        if (c->st == ST_PLAY && strcmp(c->n, nm) == 0) return 1;
    }
    return 0;
}

static void ho(Cl *c, const Msg *m) {
    if (m->nf != 1) {
        sfc(c, "10 Invalid");
        return;
    }
    if (c->o) {
        sfc(c, "23 Already Open");
        return;
    }
    const char *nm = m->f[0];
    int nl = (int)strlen(nm);
    if (nl == 0 || nl > MAX_NAME_LEN) {
        sfc(c, "21 Long Name");
        return;
    }
    if (nap(nm, c)) {
        sfc(c, "22 Already Playing");
        return;
    }
    strcpy(c->n, nm);
    c->o  = 1;
    c->st = ST_WAIT;
    sw(c);
    tmw();
}

static void tmw(void) {
    Cl *a = NULL, *b = NULL;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        Cl *c = &cls[i];
        if (c->fd >= 0 && c->st == ST_WAIT) {
            if (!a) a = c;
            else if (!b) { b = c; break; }
        }
    }
    if (a && b) sg(a, b);
}

static void sg(Cl *a, Cl *b) {
    Gm *g = malloc(sizeof(Gm));
    if (!g) {
        perror("malloc");
        sfc(a, "10 Invalid");
        sfc(b, "10 Invalid");
        return;
    }
    g->p1 = a;
    g->p2 = b;
    g->piles[0] = 1;
    g->piles[1] = 3;
    g->piles[2] = 5;
    g->piles[3] = 7;
    g->piles[4] = 9;
    g->np  = 1;
    g->over= 0;
    a->g = g; a->pnum = 1; a->st = ST_PLAY;
    b->g = g; b->pnum = 2; b->st = ST_PLAY;
    snp(g);
}

static void bts(const Gm *g, char *buf, size_t sz) {
    snprintf(buf, sz, "%d %d %d %d %d",
             g->piles[0], g->piles[1],
             g->piles[2], g->piles[3], g->piles[4]);
}

static void snp(Gm *g) {
    char pbuf[4];
    snprintf(pbuf, sizeof(pbuf), "%d", 1);
    sngp(g->p1->fd, "NAME", 2, pbuf, g->p2->n, NULL);
    snprintf(pbuf, sizeof(pbuf), "%d", 2);
    sngp(g->p2->fd, "NAME", 2, pbuf, g->p1->n, NULL);
    spb(g);
}

static void spb(const Gm *g) {
    char pbuf[4];
    char bb[32];
    snprintf(pbuf, sizeof(pbuf), "%d", g->np);
    bts(g, bb, sizeof(bb));
    sngp(g->p1->fd, "PLAY", 2, pbuf, bb, NULL);
    sngp(g->p2->fd, "PLAY", 2, pbuf, bb, NULL);
}

static void hmv(Cl *c, const Msg *m) {
    if (m->nf != 2) {
        sfc(c, "10 Invalid");
        return;
    }
    if (!c->g || c->st != ST_PLAY) {
        sfc(c, "24 Not Playing");
        return;
    }
    Gm *g= c->g;
    if (g->np != c->pnum) {
        sngp(c->fd, "FAIL", 1, "31 Impatient", NULL, NULL);
        return;
    }
    char *ep;
    long p = strtol(m->f[0], &ep, 10);
    while (*ep == ' ' || *ep == '\t' || *ep == '\r' || *ep == '\n') ep++;
    if (*ep != '\0') {
        sfc(c, "10 Invalid");  // fixed close on invalid numeric input
        return;
    }
    // parse quantity q
    long q = strtol(m->f[1], &ep, 10);
    while (*ep == ' ' || *ep == '\t' || *ep == '\r' || *ep == '\n') ep++;
    if (*ep != '\0') {
        sfc(c, "10 Invalid");  //fixed close on invalid numeric input
        return;
    }
    if (p < 0 || p > 4) {
        sngp(c->fd, "FAIL", 1, "32 Pile Index", NULL, NULL);
        return;
    }
    int idx = (int)p;
    if (q <= 0 || q > g->piles[idx]) {
        sngp(c->fd, "FAIL", 1, "33 Quantity", NULL, NULL);
        return;
    }
    g->piles[idx] -= (int)q;
    int sum = 0;
    for (int i = 0; i < 5; i++) sum += g->piles[i];
    char bb[32];
    bts(g, bb, sizeof(bb));
    if (sum == 0) {
        char w[4];
        snprintf(w, sizeof(w), "%d", c->pnum);
        sngp(g->p1->fd, "OVER", 3, w, bb, "");
        sngp(g->p2->fd, "OVER", 3, w, bb, "");
        cc(g->p1);
        cc(g->p2);
        free(g);
    } else {
        g->np= (c->pnum == 1 ? 2 : 1);
        spb(g);
    }
}

static void hm(Cl *c, const Msg *m) {
    switch (m->t) {
        case MT_OPEN:
            if (c->st != ST_INIT && c->st != ST_WAIT) {
                sfc(c, "23 Already Open");
            } else {
                ho(c, m);
            }
            break;
        case MT_MOVE:
            if (c->st != ST_PLAY) {
                sfc(c, "24 Not Playing");
            } else {
                hmv(c, m);
            }
            break;
        case MT_WAIT:
        case MT_NAME:
        case MT_PLAY:
        case MT_OVER:
            sfc(c, "10 Invalid");
            break;
        case MT_FAIL:
            cc(c);
            break;
        case MT_UNK:
        default:
            sfc(c, "10 Invalid");
            break;
    }
    for (int i = 0; i < m->nf; i++) free(m->f[i]);
}

static void hd(Cl *c) {
    printf("fd %d disc\n", c->fd);
    fflush(stdout);
    if (c->st== ST_PLAY && c->g) {
        Gm *g = c->g;
        Cl *o = (g->p1 == c ? g->p2 : g->p1);
        if (o && o->fd >= 0) {
            char w[4];
            char bb[32];
            snprintf(w, sizeof(w), "%d", o->pnum);
            bts(g, bb, sizeof(bb));
            sngp(o->fd, "OVER", 3, w, bb, "Forfeit");
            cc(o);
        }
        free(g);
    }
    cc(c);
}
