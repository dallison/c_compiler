#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <threads.h>

int main(void) {
  cpu_set_t process, thread;
  if (sched_getaffinity(0, sizeof(process), &process) != 0) return 1;
  if (pthread_getaffinity_np(pthread_self(), sizeof(thread), &thread) != 0)
    return 2;

  // The interpreter exposes a CPU count, with CPU 0 as the fallback.
  unsigned int count = __davecc_hardware_concurrency();
  if (count == 0) count = 1;
  for (unsigned int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
    if (CPU_ISSET(cpu, &process) != (cpu < count)) return 3;
    if (CPU_ISSET(cpu, &thread) != CPU_ISSET(cpu, &process)) return 4;
  }

  unsigned char* bytes = (unsigned char*)&thread;
  bytes[1] = 0xa5;
  if (sched_getaffinity(0, 1, &thread) != 0 || bytes[1] != 0xa5 ||
      bytes[0] != *(unsigned char*)&process) return 5;
  errno = 0;
  if (sched_getaffinity(0, 0, &process) != -1 || errno != EINVAL) return 6;
  if (pthread_getaffinity_np(pthread_self(), sizeof(thread), NULL) != EINVAL)
    return 7;
  return 0;
}
