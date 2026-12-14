/*
 * rtprobe - a real-time behaviour probe for QNX 8.0
 *
 * Runs two measurements on the target and prints a short report:
 *   1. periodic wakeup jitter of a SCHED_FIFO thread driven by a
 *      SIGEV_PULSE timer, while a lower-priority thread keeps the
 *      CPU busy
 *   2. priority inversion, with and without PTHREAD_PRIO_INHERIT
 *
 * Build: qcc -Vgcc_ntox86_64 -O2 -o rtprobe rtprobe.c -lpthread
 */

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <sys/utsname.h>

#define NS_PER_MS 1000000LL

static int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void set_fifo(int prio)
{
    struct sched_param p;
    memset(&p, 0, sizeof p);
    p.sched_priority = prio;
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    if (rc != 0)
        fprintf(stderr, "rtprobe: cannot set SCHED_FIFO priority %d: %s\n",
                prio, strerror(rc));
}

static pthread_t spawn_fifo(void *(*fn)(void *), void *arg, int prio)
{
    pthread_attr_t a;
    struct sched_param sp;
    pthread_t t;
    int rc;

    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_FIFO);
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    pthread_attr_setschedparam(&a, &sp);
    rc = pthread_create(&t, &a, fn, arg);
    if (rc != 0)
        fprintf(stderr, "rtprobe: cannot create thread at priority %d: %s\n",
                prio, strerror(rc));
    pthread_attr_destroy(&a);
    return t;
}

static int cmp_i64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

/* ------------------------------------------------------------------ */
/* test 1: periodic wakeup jitter                                      */
/* ------------------------------------------------------------------ */

static volatile int hog_run = 1;

static void *cpu_hog(void *arg)
{
    (void)arg;
    while (hog_run) {
        volatile unsigned long x = 0;
        for (unsigned long i = 0; i < 20000; i++)
            x += i;
    }
    return NULL;
}

static void jitter_test(int samples, int period_us, int with_hog)
{
    int chid = ChannelCreate(0);
    if (chid < 0) {
        perror("rtprobe: ChannelCreate");
        return;
    }
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid < 0) {
        perror("rtprobe: ConnectAttach");
        return;
    }

    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT,
                     _PULSE_CODE_MINAVAIL + 1, 0);

    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0) {
        perror("rtprobe: timer_create");
        return;
    }

    int64_t period = (int64_t)period_us * 1000LL;
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = period;
    its.it_interval = its.it_value;

    /* create the load thread while this thread is at a low priority, so the
       new thread cannot inherit a priority that would starve us */
    set_fifo(5);
    pthread_t hog;
    if (with_hog)
        hog = spawn_fifo(cpu_hog, NULL, 5);
    set_fifo(20);

    int64_t *jitter = calloc((size_t)samples, sizeof *jitter);
    if (jitter == NULL) {
        fprintf(stderr, "rtprobe: out of memory\n");
        return;
    }

    int64_t t0 = now_ns();
    timer_settime(tid, 0, &its, NULL);

    struct _pulse pulse;
    int got = 0;
    while (got < samples) {
        if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) == -1) {
            if (errno == EINTR)
                continue;
            perror("rtprobe: MsgReceivePulse");
            break;
        }
        int64_t expected = t0 + (int64_t)(got + 1) * period;
        jitter[got] = now_ns() - expected;
        got++;
    }

    its.it_value.tv_nsec = 0;
    its.it_interval.tv_nsec = 0;
    timer_settime(tid, 0, &its, NULL);
    timer_delete(tid);

    if (with_hog) {
        hog_run = 0;
        pthread_join(hog, NULL);
    }

    if (got == 0) {
        free(jitter);
        return;
    }

    qsort(jitter, (size_t)got, sizeof *jitter, cmp_i64);
    int64_t sum = 0, worst = 0;
    for (int i = 0; i < got; i++) {
        sum += jitter[i];
        int64_t a = jitter[i] < 0 ? -jitter[i] : jitter[i];
        if (a > worst)
            worst = a;
    }
    double mean = (double)sum / (double)got;
    int64_t p99 = jitter[(int)((double)(got - 1) * 0.99)];
    int64_t p50 = jitter[got / 2];

    printf("  period            : %d us, %d samples\n", period_us, got);
    printf("  mean offset       : %+.1f us\n", mean / 1000.0);
    printf("  median            : %+.1f us\n", (double)p50 / 1000.0);
    printf("  p99               : %+.1f us\n", (double)p99 / 1000.0);
    printf("  worst absolute    : %.1f us\n", (double)worst / 1000.0);

    free(jitter);
    ChannelDestroy(chid);
}

/* ------------------------------------------------------------------ */
/* test 2: priority inversion                                          */
/* ------------------------------------------------------------------ */

struct inv {
    pthread_mutex_t lock;
    volatile int go;
    volatile int low_locked;
    volatile int high_blocked;
    int64_t high_wait;
    int prio_low, prio_medium, prio_high;
};

static void spin_for(int64_t ns)
{
    int64_t start = now_ns();
    while (now_ns() - start < ns) {
        volatile unsigned long x = 0;
        for (unsigned long i = 0; i < 20000; i++)
            x += i;
    }
}

static int my_prio(void)
{
    struct sched_param sp;
    int pol = 0;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    return sp.sched_priority;
}

/* low priority: takes the lock, then works inside the critical section */
static void *low_task(void *arg)
{
    struct inv *c = arg;
    set_fifo(10);
    c->prio_low = my_prio();
    while (!c->go)
        usleep(500);
    pthread_mutex_lock(&c->lock);
    c->low_locked = 1;
    while (!c->high_blocked)
        ;
    spin_for(200 * NS_PER_MS);
    pthread_mutex_unlock(&c->lock);
    return NULL;
}

/* medium priority: wants only the CPU, not the lock */
static void *medium_task(void *arg)
{
    struct inv *c = arg;
    set_fifo(15);
    c->prio_medium = my_prio();
    while (!c->go)
        usleep(500);
    while (!c->high_blocked)
        usleep(1000);
    spin_for(400 * NS_PER_MS);
    return NULL;
}

/* high priority: needs the lock */
static void *high_task(void *arg)
{
    struct inv *c = arg;
    set_fifo(20);
    c->prio_high = my_prio();
    while (!c->go)
        usleep(500);
    while (!c->low_locked)
        usleep(1000);
    c->high_blocked = 1;
    int64_t t0 = now_ns();
    pthread_mutex_lock(&c->lock);
    c->high_wait = now_ns() - t0;
    pthread_mutex_unlock(&c->lock);
    return NULL;
}

static int64_t run_inversion(int inherit)
{
    static struct inv ctx;
    memset(&ctx, 0, sizeof ctx);

    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_setprotocol(&attr,
        inherit ? PTHREAD_PRIO_INHERIT : PTHREAD_PRIO_NONE);
    pthread_mutex_init(&ctx.lock, &attr);
    pthread_mutexattr_destroy(&attr);

    set_fifo(5);
    pthread_t lo = spawn_fifo(low_task, &ctx, 10);
    pthread_t me = spawn_fifo(medium_task, &ctx, 15);
    pthread_t hi = spawn_fifo(high_task, &ctx, 20);

    usleep(20000);
    ctx.go = 1;

    pthread_join(lo, NULL);
    pthread_join(me, NULL);
    pthread_join(hi, NULL);

    if (!inherit)
        printf("  thread priorities low/medium/high  : %d / %d / %d\n",
               ctx.prio_low, ctx.prio_medium, ctx.prio_high);

    int64_t wait = ctx.high_wait;
    pthread_mutex_destroy(&ctx.lock);
    return wait;
}

/* ------------------------------------------------------------------ */

int main(void)
{
    struct utsname un;
    uname(&un);

    printf("\n");
    printf("QNX real-time probe\n");
    printf("===================\n");
    printf("  system            : %s %s %s\n", un.sysname, un.release, un.version);
    printf("  machine           : %s\n", un.machine);
    printf("  online cpus       : %u\n", (unsigned)_syspage_ptr->num_cpu);
    printf("  cycles per second : %llu\n",
           (unsigned long long)SYSPAGE_ENTRY(qtime)->cycles_per_sec);

    printf("\n[1] periodic wakeup jitter, SCHED_FIFO priority 20\n");
    printf("    a) no other load\n");
    jitter_test(200, 10000, 0);
    printf("    b) with one CPU-bound thread at a lower priority\n");
    jitter_test(100, 10000, 1);

    printf("\n[2] priority inversion: low=10 medium=15 high=20\n");
    int64_t without = run_inversion(0);
    int64_t with = run_inversion(1);
    printf("  high-priority wait without inheritance : %6.1f ms\n",
           (double)without / NS_PER_MS);
    printf("  high-priority wait with inheritance    : %6.1f ms\n",
           (double)with / NS_PER_MS);

    printf("\nprobe finished\n");
    return 0;
}
