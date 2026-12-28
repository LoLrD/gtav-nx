#include <execinfo.h>
#include <stdio.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

static void Stop(const char* call, int number) {
  void* frames[24];
  dprintf(STDERR_FILENO, "socket_check: %s got socket number %d, the console has no such socket\n", call, number);
  backtrace_symbols_fd(frames, backtrace(frames, 24), STDERR_FILENO);
  _exit(97);
}

#define REPLACE(name, with)                                                     \
  __attribute__((used, section("__DATA,__interpose"))) static struct {          \
    const void* with;                                                           \
    const void* system;                                                         \
  } interpose_##name = {(const void*)&with, (const void*)&name};

#define CHECK_SOCKET(type, name, declared, passed) \
  static type Checked_##name declared {            \
    if (number < 0) Stop(#name, number);           \
    return name passed;                            \
  }                                                \
  REPLACE(name, Checked_##name)

static int CheckedSet(int number, const void* set, int unlimited) {
  (void)set;
  (void)unlimited;
  if (number < 0 || number >= FD_SETSIZE) Stop("FD_SET", number);
  return 1;
}
REPLACE(__darwin_check_fd_set_overflow, CheckedSet)

CHECK_SOCKET(int, accept, (int number, struct sockaddr* from, socklen_t* size), (number, from, size))
CHECK_SOCKET(int, bind, (int number, const struct sockaddr* name, socklen_t size), (number, name, size))
CHECK_SOCKET(int, connect, (int number, const struct sockaddr* name, socklen_t size), (number, name, size))
CHECK_SOCKET(int, getpeername, (int number, struct sockaddr* name, socklen_t* size), (number, name, size))
CHECK_SOCKET(int, getsockname, (int number, struct sockaddr* name, socklen_t* size), (number, name, size))
CHECK_SOCKET(int, listen, (int number, int backlog), (number, backlog))
CHECK_SOCKET(int, setsockopt, (int number, int level, int option, const void* value, socklen_t size),
             (number, level, option, value, size))
CHECK_SOCKET(int, shutdown, (int number, int how), (number, how))
CHECK_SOCKET(ssize_t, recv, (int number, void* data, size_t size, int flags), (number, data, size, flags))
CHECK_SOCKET(ssize_t, recvfrom,
             (int number, void* data, size_t size, int flags, struct sockaddr* from, socklen_t* from_size),
             (number, data, size, flags, from, from_size))
CHECK_SOCKET(ssize_t, send, (int number, const void* data, size_t size, int flags), (number, data, size, flags))
CHECK_SOCKET(ssize_t, sendto,
             (int number, const void* data, size_t size, int flags, const struct sockaddr* to, socklen_t to_size),
             (number, data, size, flags, to, to_size))
