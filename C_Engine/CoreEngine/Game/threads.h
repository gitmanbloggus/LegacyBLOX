/*
    A few worker threads that share out loops, for the physics.

    The physics hands out many small jobs in quick succession, so between jobs a
    worker spins for a moment before going to sleep: waking a sleeping thread
    would cost more than most jobs.
*/

#ifndef _THREADS_H_
#define _THREADS_H_

#include <pthread.h>
#include <sched.h>
#include <unistd.h>

#define THREADS_MOST 8
#define THREADS_SPINS 40000     // checks for the next job before sleeping

// run(arg, thread, begin, end): thread is 0 (the caller) to threadsCount() - 1
typedef void (*ThreadJob)(void *arg, int thread, int begin, int end);

static struct {
    int count = 1;                      // threads sharing the work, the caller included
    int started = 0;                    // workers running
    pthread_t workers[THREADS_MOST];
    pthread_mutex_t lock;
    pthread_cond_t wake;
    ThreadJob run = nullptr;
    void *arg = nullptr;
    int size = 0, grain = 1;
    volatile unsigned job = 0;          // bumped for each new job
    volatile int next = 0, busy = 0, asleep = 0;
} threads;

static int threadsCores() {
    long n = sysconf(_SC_NPROCESSORS_CONF);
    return n < 1 ? 1 : n > THREADS_MOST ? THREADS_MOST : (int)n;
}

static void threadsShare(int thread) {
    for (;;) {
        int begin = __sync_fetch_and_add(&threads.next, threads.grain);
        if (begin >= threads.size) return;
        int end = begin + threads.grain;
        threads.run(threads.arg, thread, begin, end > threads.size ? threads.size : end);
    }
}

static void *threadsWorker(void *which) {
    int thread = (int)(long)which;
    unsigned done = 0;
    for (;;) {
        for (int spins = 0; threads.job == done; spins++) {
            if (spins < THREADS_SPINS) {
                if ((spins & 63) == 63) sched_yield();
                continue;
            }
            pthread_mutex_lock(&threads.lock);
            __sync_add_and_fetch(&threads.asleep, 1);
            while (threads.job == done) pthread_cond_wait(&threads.wake, &threads.lock);
            __sync_sub_and_fetch(&threads.asleep, 1);
            pthread_mutex_unlock(&threads.lock);
        }
        // (a full barrier: the job's details are read after its number)
        done = __sync_add_and_fetch(&threads.job, 0);
        threadsShare(thread);
        __sync_sub_and_fetch(&threads.busy, 1);
    }
    return nullptr;
}

// Use this many threads (1: none but the caller's). Workers stay once started.
static void threadsUse(int count) {
    if (count > THREADS_MOST) count = THREADS_MOST;
    if (count < 1) count = 1;
    if (!threads.started && count > 1) {
        pthread_mutex_init(&threads.lock, nullptr);
        pthread_cond_init(&threads.wake, nullptr);
    }
    // (a worker added later must not take the jobs before it for new ones)
    while (threads.started < count - 1) {
        if (threads.job != 0) break;
        if (pthread_create(&threads.workers[threads.started], nullptr, threadsWorker,
                           (void *)(long)(threads.started + 1))) break;
        threads.started++;
    }
    threads.count = count > threads.started + 1 ? threads.started + 1 : count;
}

static int threadsCount() { return threads.count; }

// Call run over 0..size in pieces of `grain`, on all the threads, and wait.
static void threadsFor(int size, int grain, ThreadJob run, void *arg) {
    if (threads.count <= 1 || size <= grain) {
        if (size > 0) run(arg, 0, 0, size);
        return;
    }
    threads.run = run;
    threads.arg = arg;
    threads.size = size;
    threads.grain = grain;
    threads.next = 0;
    threads.busy = threads.started;         // every worker checks in, wanted or not
    __sync_add_and_fetch(&threads.job, 1);
    if (__sync_add_and_fetch(&threads.asleep, 0)) {
        pthread_mutex_lock(&threads.lock);
        pthread_cond_broadcast(&threads.wake);
        pthread_mutex_unlock(&threads.lock);
    }
    threadsShare(0);
    for (int spins = 0; __sync_add_and_fetch(&threads.busy, 0); spins++)
        if ((spins & 63) == 63) sched_yield();
}

#endif // _THREADS_H_
