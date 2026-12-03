/* Exercise D-Bus identity across both fork/exec and posix_spawn. */
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
static char **child_env;
__attribute__((noinline, used)) static const char *
synthetic_tray(void) __asm__("_ZN4ksni7service3run4testE");
static const char *synthetic_tray(void) {
  const char *value = getenv("DBUS_SESSION_BUS_ADDRESS");
  __asm__ volatile("" : "+r"(value));
  return value;
}
int main(void) {
  const char *path = getenv("EGL_CHILD_IDENTITY_SCRIPT");
  if (!path)
    return 2;
  const char *redirected = synthetic_tray(),
             *ordinary = getenv("DBUS_SESSION_BUS_ADDRESS"),
             *socket = getenv("EGL_INLINE_PROXY_SOCKET");
  if (getenv("EGL_EXPECT_NO_PROXY")) {
    if (!redirected || !ordinary || strcmp(redirected, ordinary)) {
      fputs("FAIL: unknown binary was redirected\n", stderr);
      return 1;
    }
    puts("unknown binary preserved original address");
  } else {
    if (!redirected || !ordinary || !socket || !strstr(redirected, socket) ||
        !strcmp(redirected, ordinary)) {
      fputs("FAIL: selective redirection was not active or affected ordinary "
            "getenv\n",
            stderr);
      return 1;
    }
    puts("selective tray address active; ordinary address unchanged");
  }
  printf("launcher process: %ld\n", (long)getpid());
  fflush(stdout);
  pid_t child;
  char *argv[] = {(char *)"python", (char *)path, NULL};
  const char *mode = getenv("EGL_SPAWN_MODE");
  if (mode && !strcmp(mode, "explicit_vfork")) {
    const char *address = getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!address)
      return 2;
    size_t count = 0;
    while (environ[count])
      count++;
    child_env = calloc(count + 1, sizeof(*child_env));
    if (!child_env)
      return 2;
    for (size_t k = 0; k < count; k++)
      child_env[k] = environ[k];
    char value[4096];
    snprintf(value, sizeof value, "DBUS_SESSION_BUS_ADDRESS=%s", address);
    for (size_t k = 0; k < count; k++)
      if (!strncmp(child_env[k], "DBUS_SESSION_BUS_ADDRESS=", 25))
        child_env[k] = value;
    child = vfork();
    if (child < 0)
      return 2;
    if (!child) {
      execve("/usr/bin/python", argv, child_env);
      _exit(127);
    }
  } else if (mode && !strcmp(mode, "posix_spawn")) {
    if (posix_spawnp(&child, "python", NULL, NULL, argv, environ))
      return 2;
  } else {
    child = (mode && !strcmp(mode, "vfork")) ? vfork() : fork();
    if (child < 0)
      return 2;
    if (!child) {
      execvp("python", argv);
      _exit(127);
    }
  }
  int status;
  if (waitpid(child, &status, 0) < 0)
    return 2;
  return WIFEXITED(status) ? WEXITSTATUS(status) : 2;
}
