/* Shared workload for the two CS:APP servers. One process per connection. */
#ifndef LOAD_CLIENT_H
#define LOAD_CLIENT_H
#include <stdint.h>
#include <time.h>
#include <sys/mman.h>

enum { MAX_CLIENTS = 100, STOCKS = 10 };

struct sample {
    double end;
    int delta[STOCKS];
    int ok, rejected;
};

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static int number(char *s, int low, int high)
{
    char *end;
    long n = strtol(s, &end, 10);
    if (!*s || *end || n < low || n > high) {
        fprintf(stderr, "Invalid argument: %s (range %d..%d)\n", s, low, high);
        exit(2);
    }
    return n;
}

static int compare_time(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* The parent connects every socket before releasing the children. */
static int workload(int fd, int orders, int delay, int reads, unsigned seed,
                    struct sample *s, double *latency, int verbose)
{
    rio_t rio;
    Rio_readinitb(&rio, fd);
    for (int i = 0; i < orders; i++) {
        char request[64], response[MAXLINE + 1];
        int show = (int)(rand_r(&seed) % 100) < reads;
        int buy = rand_r(&seed) % 2;
        int id = rand_r(&seed) % STOCKS;
        if (show) strcpy(request, "show\n");
        else snprintf(request, sizeof request, "%s %d 1\n", buy ? "buy" : "sell", id+1);
        double start = seconds();
        size_t len = strlen(request);
        if (rio_writen(fd, request, len) != (ssize_t)len ||
            rio_readnb(&rio, response, MAXLINE) != MAXLINE) return 1;
        s->end = seconds();
        latency[i] = (s->end - start) * 1e6;
        response[MAXLINE] = '\0';
        if (verbose) fputs(response, stdout);
        if (show) {
            if (!strchr(response, '\n')) return 1;
            s->ok++;
        } else if (buy && !strcmp(response, "Not enough left stocks\n")) {
            s->rejected++;
        } else if (!strcmp(response, buy ? "[buy] success\n" : "[sell] success\n")) {
            s->delta[id] += buy ? -1 : 1;
            s->ok++;
        } else return 1;
        if (delay && i + 1 < orders) {
            struct timespec pause = {delay/1000000, (delay%1000000)*1000L};
            while (nanosleep(&pause, &pause) < 0 && errno == EINTR) {}
        }
    }
    return 0;
}

static int run_clients(int argc, char **argv)
{
    if (argc < 4 || argc > 8) {
        fprintf(stderr, "usage: %s host port clients [orders [delay_us [show_pct [seed]]]]\n", argv[0]);
        return 2;
    }
    int n = number(argv[3], 1, MAX_CLIENTS);
    int orders = argc > 4 ? number(argv[4], 1, 10000) : 10;
    int delay = argc > 5 ? number(argv[5], 0, 1000000) : 0;
    int reads = argc > 6 ? number(argv[6], 0, 100) : 33;
    unsigned seed = argc > 7 ? number(argv[7], 0, 1000000000) : 42;
    int count = n * orders, gate[2], ready[2];
    size_t bytes = n * sizeof(struct sample) + count * sizeof(double);
    struct sample *stats = mmap(NULL, bytes, PROT_READ | PROT_WRITE,
                                MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (stats == MAP_FAILED || pipe(gate) || pipe(ready)) return 1;
    double *lat = (double *)(stats + n);
    for (int i = 0; i < n; i++) {
        int fd = open_clientfd(argv[1], argv[2]);
        if (fd < 0) return 1;
        pid_t pid = fork();
        if (pid < 0) return 1;
        if (!pid) {
            char token;
            close(gate[1]);
            close(ready[0]);
            if (write(ready[1], "r", 1) != 1) _exit(1);
            close(ready[1]);
            if (read(gate[0], &token, 1) != 1) _exit(1);
            close(gate[0]);
            int rc = workload(fd, orders, delay, reads, seed + i,
                              stats + i, lat + i*orders, argc == 4);
            close(fd);
            fflush(stdout);
            _exit(rc);
        }
        close(fd);
    }
    close(gate[0]);
    close(ready[1]);
    char tokens[MAX_CLIENTS];
    if (rio_readn(ready[0], tokens, n) != n) return 1;
    close(ready[0]);
    double start = seconds();
    if (write(gate[1], tokens, n) != n) return 1;
    close(gate[1]);
    int failed = 0, ok = 0, rejected = 0, delta[STOCKS] = {0};
    double end = start, sum = 0;
    for (int i = 0; i < n; i++) {
        int status;
        if (wait(&status) < 0 || !WIFEXITED(status) || WEXITSTATUS(status)) failed++;
    }
    for (int i = 0; i < n; i++) {
        if (stats[i].end > end) end = stats[i].end;
        ok += stats[i].ok;
        rejected += stats[i].rejected;
        for (int k = 0; k < STOCKS; ++k) delta[k] += stats[i].delta[k];
    }
    if (failed || ok + rejected != count || end <= start) return 1;
    for (int i = 0; i < count; ++i) sum += lat[i];
    qsort(lat, count, sizeof(double), compare_time);
    printf("{\"elapsed_s\":%.9f,\"tps\":%.2f,\"mean_us\":%.2f,\"p95_us\":%.2f,"
           "\"p99_us\":%.2f,\"ok\":%d,\"rejected\":%d,\"delta\":[",
           end-start, count/(end-start), sum/count, lat[(95*count-1)/100],
           lat[(99*count-1)/100], ok, rejected);
    for (int i = 0; i < STOCKS; ++i) printf("%s%d", i ? "," : "", delta[i]);
    puts("]}");
    munmap(stats, bytes);
    return 0;
}
#endif
