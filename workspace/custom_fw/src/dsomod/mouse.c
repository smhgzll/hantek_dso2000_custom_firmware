/* mouse.c - dsomod's own screens as clients of the pointer (mouse.h) */
#include "dsomod.h"
#include "mouse.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>

#define TWICE_MS 450

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

ptr_shm_t *mouse_shm(void)
{
    static ptr_shm_t *p;
    static long long at;
    if (p) return p;
    long long n = now_ms();
    if (at && n - at < 1000) return NULL;
    at = n;
    int fd = open(PTR_SHM, O_RDWR | O_CLOEXEC);
    if (fd < 0) return NULL;
    void *m = lseek(fd, 0, SEEK_END) >= (off_t)sizeof(ptr_shm_t)
            ? mmap(NULL, sizeof(ptr_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    close(fd);
    if (m == MAP_FAILED) return NULL;
    ptr_shm_t *q = m;
    if (q->magic != PTR_MAGIC || q->size != sizeof *q) { munmap(m, sizeof *q); return NULL; }
    return p = q;
}

int mouse_there(void) { ptr_shm_t *p = mouse_shm(); return p && p->mice > 0; }

void mouse_lock(ptr_shm_t *p)
{
    int me = getpid();
    for (int i = 0; !__sync_bool_compare_and_swap(&p->lock, 0, me); i++) {
        if (i > 300) { p->lock = me; return; }
        usleep(1000);
    }
}
void mouse_unlock(ptr_shm_t *p) { __sync_synchronize(); p->lock = 0; }

int mouse_open(mouse_t *m, int x, int y, int w, int h, int flags)
{
    memset(m, 0, sizeof *m);
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", PTR_SOCK);
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    m->part = (ptr_part_t){ (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, (uint16_t)flags, 0 };
    if (connect(fd, (struct sockaddr *)&a, sizeof a) || send(fd, &m->part, sizeof m->part, MSG_NOSIGNAL) < 0) { close(fd); return -1; }
    fcntl(fd, F_SETFL, O_NONBLOCK);
    m->fd = fd;
    return 0;
}

void mouse_close(mouse_t *m)
{
    if (m->fd > 0) close(m->fd);
    memset(m, 0, sizeof *m);
}

void mouse_clear(mouse_t *m) { m->n = 0; }

void mouse_spot(mouse_t *m, int x, int y, int w, int h, int id)
{
    if (m->n >= (int)(sizeof m->s / sizeof *m->s) || w <= 0 || h <= 0) return;
    m->s[m->n++] = (mspot_t){ (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, id };
}

int mouse_at(const mouse_t *m, int x, int y)
{
    for (int i = m->n - 1; i >= 0; i--) {
        const mspot_t *s = &m->s[i];
        if (x >= s->x && y >= s->y && x < s->x + s->w && y < s->y + s->h) return s->id;
    }
    return 0;
}

int mouse_read(mouse_t *m, ptr_ev_t *e, int *id, int *twice)
{
    *id = *twice = 0;
    if (m->fd <= 0) return 0;
    ssize_t r = recv(m->fd, e, sizeof *e, MSG_DONTWAIT);
    if (r != (ssize_t)sizeof *e) {
        if (!r || (r < 0 && errno != EAGAIN && errno != EINTR)) { close(m->fd); m->fd = 0; }     /* usbkeys has ended */
        return 0;
    }
    if (e->type == PTR_DOWN) {
        long long n = now_ms();
        *id = mouse_at(m, e->x, e->y);
        *twice = *id == m->last_id && n - m->down_ms < TWICE_MS && abs(e->x - m->last_x) < 6 && abs(e->y - m->last_y) < 6;
        m->down_ms = *twice ? 0 : n;
        m->last_id = *id; m->last_x = e->x; m->last_y = e->y;
        if (e->btn == PTR_LEFT) m->drag = *id;
    } else if (e->type == PTR_WHEEL) *id = mouse_at(m, e->x, e->y);
    else if (e->type == PTR_MOVE) {                      /* where it is now; the way there is not drawn */
        ptr_ev_t n;
        while (recv(m->fd, &n, sizeof n, MSG_DONTWAIT | MSG_PEEK) == (ssize_t)sizeof n && n.type == PTR_MOVE)
            if (recv(m->fd, e, sizeof *e, MSG_DONTWAIT) < 0) break;
        *id = m->drag;
    }
    else {
        *id = m->drag;
        if (e->type == PTR_UP && e->btn == PTR_LEFT) m->drag = 0;
    }
    return 1;
}
