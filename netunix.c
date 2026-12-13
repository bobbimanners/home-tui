#define _POSIX_C_SOURCE 200112L
#include "home.h"
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static int fd = -1;
static int waitfd(int writing, int ms)
{
    fd_set set;
    struct timeval tv;
    int r;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    r = select(fd + 1, writing ? NULL : &set, writing ? &set : NULL, NULL, &tv);
    if (r < 0 && errno == EINTR)
        return 0;
    return r;
}

int net_open(const char *host, unsigned port)
{
    struct addrinfo hints, *a, *p;
    char service[8];
    int r, err;
    socklen_t len;
    net_close();
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    sprintf(service, "%u", port);
    if (getaddrinfo(host, service, &hints, &a))
        return -1;
    for (p = a; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0)
            continue;
        if (fd >= FD_SETSIZE || fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
            net_close();
            continue;
        }
        r = connect(fd, p->ai_addr, p->ai_addrlen);
        if (!r)
            break;
        if (errno == EINPROGRESS && waitfd(1, 3000) > 0) {
            len = sizeof(err);
            if (!getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) && !err)
                break;
        }
        net_close();
    }
    freeaddrinfo(a);
    return fd < 0 ? -1 : 0;
}

int net_read(unsigned char *buf, unsigned n, int ms)
{
    int r = waitfd(0, ms);
    ssize_t got;
    if (r <= 0)
        return r;
    got = recv(fd, buf, n, 0);
    if (got == 0)
        return -1;
    if (got < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
        return 0;
    return (int)got;
}

int net_write(const unsigned char *buf, unsigned n)
{
    unsigned off = 0;
    ssize_t r;
    while (off < n) {
        if (waitfd(1, 2000) <= 0)
            return -1;
        r = send(fd, buf + off, n - off, MSG_NOSIGNAL);
        if (r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
            continue;
        if (r <= 0)
            return -1;
        off += (unsigned)r;
    }
    return 0;
}

void net_close(void)
{
    if (fd >= 0)
        close(fd);
    fd = -1;
}

unsigned long net_seconds(void)
{
#if defined(CLOCK_MONOTONIC) && !defined(HOME_NO_MONOTONIC)
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return (unsigned long)ts.tv_sec;
#endif
    return (unsigned long)time(NULL);
}
