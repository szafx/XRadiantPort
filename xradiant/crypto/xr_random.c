//
//  xr_random.c — randombytes for PQClean ML-KEM (portable).
//

#include "randombytes.h"
#include <stdlib.h>
#include <time.h>

#if defined(_WIN32)
static int xr_rng_seeded = 0;
int PQCLEAN_randombytes(uint8_t *output, size_t n) {
    if (!xr_rng_seeded) { srand((unsigned)time(NULL) ^ (unsigned)(size_t)&xr_rng_seeded); xr_rng_seeded = 1; }
    for (size_t i = 0; i < n; i++) output[i] = (uint8_t)(rand() & 0xff);
    return 0;
}
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <stdlib.h>
int PQCLEAN_randombytes(uint8_t *output, size_t n) {
    arc4random_buf(output, n);
    return 0;
}
#else
#include <unistd.h>
#include <fcntl.h>
int PQCLEAN_randombytes(uint8_t *output, size_t n) {
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t got = 0;
        while (got < n) {
            ssize_t r = read(fd, output + got, n - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        close(fd);
        if (got == n) return 0;
    }
    for (size_t i = 0; i < n; i++) output[i] = (uint8_t)rand();
    return 0;
}
#endif
