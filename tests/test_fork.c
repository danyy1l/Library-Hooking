// EXPECT: leaked_blocks=0 leaked_bytes=0 double_free=0 invalid_free=0
#include "test_common.h"
#include "types.h"
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/wait.h>

/*
 * A worker thread allocates and frees non-stop, so the detector's table lock
 * is held most of the time. Meanwhile the main thread forks N_FORKS times.
 * Each child allocates and frees once and exits.
 *
 * Without pthread_atfork handlers, a fork can happen while the worker holds
 * the lock: the child inherits it locked, with no thread to release it, and
 * its first malloc blocks forever. alarm() kills such a child, and the parent
 * reports it.
 */

#define N_FORKS 200
#define CHILD_TIMEOUT_S 5
#define WORKER_BLOCK 64

static atomic_bool stop;

static void *worker(void *arg) {
  (void)arg;
  while (!atomic_load(&stop)) {
    void *p = malloc(WORKER_BLOCK);
    if (p == NULL) {
      return "worker: malloc returned NULL";
    }
    free(p);
  }
  return NULL;
}

static void child(void) {
  alarm(CHILD_TIMEOUT_S); /* a deadlocked child dies with SIGALRM */

  void *p = malloc(32);
  if (p == NULL) {
    _exit(2);
  }
  free(p);

  /* _exit not exitm the child must not run the detectors destructor,
   * or its LEAK SUMMARY would mix with the parent's */
  _exit(0);
}

int main(void) {
  WRITE_LIT(STDOUT_FILENO, "\n---- Test 8: fork with threads ----\n\n");

  pthread_t t;
  if (pthread_create(&t, NULL, worker, NULL) != 0) {
    FAIL("pthread_create failed\n");
  }

  int hung = 0;
  int failed = 0;

  for (int i = 0; i < N_FORKS; i++) {
    pid_t pid = fork();
    if (pid < 0) {
      atomic_store(&stop, true);
      pthread_join(t, NULL);
      FAIL("fork failed\n");
    }
    if (pid == 0) {
      child();
    }

    int status;
    if (waitpid(pid, &status, 0) < 0) {
      atomic_store(&stop, true);
      pthread_join(t, NULL);
      FAIL("waitpid failed\n");
    }
    if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM) {
      hung++;
      break; /* one deadlock is enough don't wait CHILD_TIMEOUT_S per fork */
    } else if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
      failed++;
    }
  }

  atomic_store(&stop, true);
  void *ret;
  pthread_join(t, &ret);

  if (ret != NULL) {
    FAIL("worker thread failed\n");
  }
  if (hung > 0) {
    FAIL("a child deadlocked in malloc (lock inherited across fork)\n");
  }
  if (failed > 0) {
    FAIL("a child exited abnormally\n");
  }

  WRITE_LIT(STDOUT_FILENO, "All children finished correctly\n");
  return EXIT_SUCCESS;
}
