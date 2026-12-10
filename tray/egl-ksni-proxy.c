/* Process-local D-Bus adapter for Epic’s ksni tray connection. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <gelf.h>
#include <gio/gio.h>
#include <libelf.h>
#include <link.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#define MAX_MSG (32u * 1024u * 1024u)
#define MAX_FDS 256
static char upstream[sizeof(((struct sockaddr_un *)0)->sun_path)];
static char helper_socket[sizeof(((struct sockaddr_un *)0)->sun_path)];
static int helper_ready(void) {
  if (!helper_socket[0])
    return 0;
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0)
    return 0;
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  memcpy(a.sun_path, helper_socket, strlen(helper_socket) + 1);
  int ok = connect(fd, (struct sockaddr *)&a, sizeof a) == 0;
  close(fd);
  return ok;
}
static int (*helper_check)(void) = helper_ready;
static _Atomic(int) fallback_started;
/* Recover upstream items registered with a bus name. */
static void *fallback_monitor(void *arg) {
  char *name = arg;
  while (helper_ready())
    usleep(100000);
  GError *error = NULL;
  GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
  if (bus) {
    GVariant *owned = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "NameHasOwner", g_variant_new("(s)", name),
        G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
    gboolean active = FALSE;
    if (owned) {
      g_variant_get(owned, "(b)", &active);
      g_variant_unref(owned);
    }
    if (active) {
      GVariant *reply = g_dbus_connection_call_sync(
          bus, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
          "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem",
          g_variant_new("(s)", name), NULL, G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
          &error);
      if (reply) {
        g_variant_unref(reply);
        fprintf(stderr, "egl-ksni-proxy: original tray restored\n");
      }
    }
    g_object_unref(bus);
  }
  if (error) {
    fprintf(stderr, "egl-ksni-proxy: tray recovery failed: %s\n",
            error->message);
    g_error_free(error);
  }
  free(name);
  return NULL;
}
static int start_fallback(const unsigned char *body, size_t length,
                          int little) {
  if (length < 5 || atomic_load(&fallback_started))
    return 0;
  uint32_t size = little ? ((uint32_t)body[0] | (uint32_t)body[1] << 8 |
                            (uint32_t)body[2] << 16 | (uint32_t)body[3] << 24)
                         : ((uint32_t)body[3] | (uint32_t)body[2] << 8 |
                            (uint32_t)body[1] << 16 | (uint32_t)body[0] << 24);
  if (!size || (size_t)size + 5 > length || body[4 + size] != 0)
    return 0;
  const char *service = (const char *)body + 4;
  if (service[0] == '/' || !g_dbus_is_name(service))
    return 0;
  char *copy = strdup(service);
  if (!copy)
    return 0;
  int expected = 0;
  if (!atomic_compare_exchange_strong(&fallback_started, &expected, 1)) {
    free(copy);
    return 0;
  }
  pthread_t t;
  if (pthread_create(&t, NULL, fallback_monitor, copy)) {
    atomic_store(&fallback_started, 0);
    free(copy);
    return 0;
  }
  pthread_detach(t);
  return 1;
}
static int (*fallback_start)(const unsigned char *, size_t,
                             int) = start_fallback;
static int listener;
static char bound_socket[sizeof(((struct sockaddr_un *)0)->sun_path)];
static char cleanup_dir[sizeof(((struct sockaddr_un *)0)->sun_path)];
static char watcher_alias[30] = "org.kde.StatusNotifierWatchex";
static char proxy_address[sizeof(((struct sockaddr_un *)0)->sun_path) + 11];
static _Atomic(pid_t) launcher_pid;
static int force_test_proxy;
static char original_address[sizeof(((struct sockaddr_un *)0)->sun_path) + 128];
static char *(*real_getenv)(const char *);
struct symbol_range {
  uintptr_t start, end;
};
static struct symbol_range ranges[256];
static size_t ranges_count;
static __thread int checking_stack;
static int belongs_to_tray(void) {
  if (checking_stack)
    return 0;
  checking_stack = 1;
  void *frames[64];
  int count = backtrace(frames, 64), matched = 0;
  for (int i = 0; i < count && !matched; i++) {
    uintptr_t a = (uintptr_t)frames[i];
    for (size_t j = 0; j < ranges_count; j++)
      if (a >= ranges[j].start && a < ranges[j].end) {
        matched = 1;
        break;
      }
  }
  checking_stack = 0;
  return matched;
}
static int find_base(struct dl_phdr_info *info, size_t size, void *data) {
  (void)size;
  if (!info->dlpi_name || !info->dlpi_name[0]) {
    *(uintptr_t *)data = info->dlpi_addr;
    return 1;
  }
  return 0;
}
static int is_tray_run_symbol(const char *name) {
  static const char legacy[] = "_ZN4ksni7service3run";
  if (!name)
    return 0;
  if (!strncmp(name, legacy, sizeof legacy - 1))
    return 1;
  if (strncmp(name, "_R", 2))
    return 0;

  /* Rust v0: nested closures (NC), optional generic instantiation (I),
   * then the value, module and crate path (NvNtC). Match the defining
   * path, not incidental ksni types inside an unrelated symbol. */
  name += 2;
  int closure = 0;
  while (!strncmp(name, "NC", 2)) {
    closure = 1;
    name += 2;
  }
  int generic = *name == 'I';
  name += generic;
  if (strncmp(name, "NvNtC", 5))
    return 0;
  name += 5;
  if (*name == 's') {
    size_t n = strspn(++name,
                       "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ");
    if (name[n] != '_')
      return 0;
    name += n + 1;
  }
  static const char path[] = "4ksni7service3run";
  if (strncmp(name, path, sizeof path - 1))
    return 0;
  name += sizeof path - 1;
  if (generic)
    return *name != '\0'; /* Generic argument encoding follows the path. */
  if (closure)
    return *name == 's' || (*name >= '0' && *name <= '9');
  return !*name || *name == '.' || *name == 'C';
}

static int load_tray_symbols(void) {
  if (elf_version(EV_CURRENT) == EV_NONE)
    return -1;
  int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return -1;
  Elf *elf = elf_begin(fd, ELF_C_READ, NULL);
  if (!elf) {
    close(fd);
    return -1;
  }
  uintptr_t base = 0;
  dl_iterate_phdr(find_base, &base);
  Elf_Scn *scn = NULL;
  while ((scn = elf_nextscn(elf, scn))) {
    GElf_Shdr sh;
    if (!gelf_getshdr(scn, &sh) || sh.sh_type != SHT_SYMTAB || !sh.sh_entsize)
      continue;
    Elf_Data *d = elf_getdata(scn, NULL);
    if (!d)
      continue;
    size_t count = sh.sh_size / sh.sh_entsize;
    for (size_t i = 0; i < count && ranges_count < 256; i++) {
      GElf_Sym sym;
      if (!gelf_getsym(d, (int)i, &sym) ||
          GELF_ST_TYPE(sym.st_info) != STT_FUNC || !sym.st_size)
        continue;
      const char *name = elf_strptr(elf, sh.sh_link, sym.st_name);
      if (is_tray_run_symbol(name)) {
        uintptr_t begin = base + sym.st_value, end = begin + sym.st_size;
        if (end > begin)
          ranges[ranges_count++] = (struct symbol_range){begin, end};
      }
    }
  }
  elf_end(elf);
  close(fd);
  return ranges_count ? 0 : -1;
}
extern char **environ;
char *getenv(const char *name) {
  if (real_getenv) {
    char *value = real_getenv(name);
    pid_t owner = atomic_load_explicit(&launcher_pid, memory_order_acquire);
    if (owner && getpid() == owner &&
        !strcmp(name, "DBUS_SESSION_BUS_ADDRESS") && value &&
        !strcmp(value, original_address) &&
        (force_test_proxy || belongs_to_tray()))
      return proxy_address;
    return value;
  }
  /* During loader initialization dlsym may not be ready yet. */
  size_t n = strlen(name);
  if (environ)
    for (char **p = environ; *p; p++)
      if (!strncmp(*p, name, n) && (*p)[n] == '=')
        return *p + n + 1;
  return NULL;
}
struct pair {
  int client, server;
  atomic_int refs;
};
struct args {
  struct pair *pair;
  int src, dst, framed;
};
struct fds {
  int data[MAX_FDS];
  size_t len;
};
static void free_fds(struct fds *f) {
  for (size_t i = 0; i < f->len; i++)
    close(f->data[i]);
  f->len = 0;
}
static int receive_exact(int fd, void *out, size_t len, struct fds *fds) {
  char *p = out;
  while (len) {
    char ctrl[CMSG_SPACE(MAX_FDS * sizeof(int))];
    struct iovec iov = {p, len};
    struct msghdr m = {0};
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = ctrl;
    m.msg_controllen = sizeof ctrl;
    ssize_t n = recvmsg(fd, &m, 0);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return -1;
    int bad = m.msg_flags & (MSG_CTRUNC | MSG_TRUNC);
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
      if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) {
        bad = 1;
        continue;
      }
      size_t count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
      int *vals = (int *)CMSG_DATA(c);
      for (size_t i = 0; i < count; i++)
        if (fds->len < MAX_FDS)
          fds->data[fds->len++] = vals[i];
        else {
          close(vals[i]);
          bad = 1;
        }
    }
    if (bad)
      return -1;
    p += n;
    len -= n;
  }
  return 0;
}
static int send_all(int fd, const void *data, size_t size, struct fds *fds) {
  char ctrl[CMSG_SPACE(MAX_FDS * sizeof(int))];
  struct iovec iov = {(void *)data, size};
  struct msghdr m = {0};
  m.msg_iov = &iov;
  m.msg_iovlen = 1;
  if (fds->len) {
    m.msg_control = ctrl;
    m.msg_controllen = CMSG_SPACE(fds->len * sizeof(int));
    memset(ctrl, 0, m.msg_controllen);
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(fds->len * sizeof(int));
    memcpy(CMSG_DATA(c), fds->data, fds->len * sizeof(int));
  }
  ssize_t n;
  do
    n = sendmsg(fd, &m, MSG_NOSIGNAL);
  while (n < 0 && errno == EINTR);
  free_fds(fds);
  if (n <= 0)
    return -1;
  while ((size_t)n < size) {
    ssize_t k =
        send(fd, (const char *)data + n, size - (size_t)n, MSG_NOSIGNAL);
    if (k < 0 && errno == EINTR)
      continue;
    if (k <= 0)
      return -1;
    n += k;
  }
  return 0;
}
static uint32_t u32(const unsigned char *p, int little) {
  return little ? ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
                   (uint32_t)p[3] << 24)
                : ((uint32_t)p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 |
                   (uint32_t)p[0] << 24);
}
/* Recognize header fields by ID, not serialized order or a body substring. */
static unsigned char *registration_destination(unsigned char *buf,
                                               size_t fields_len, int little) {
  const char iface[] = "org.kde.StatusNotifierWatcher",
             member[] = "RegisterStatusNotifierItem";
  size_t pos = 16, end = 16 + fields_len;
  int matched_iface = 0, matched_member = 0;
  unsigned char *dest = NULL;
  while (pos < end) {
    pos = (pos + 7) & ~(size_t)7;
    if (pos >= end)
      break;
    if (end - pos < 4)
      return NULL;
    unsigned int id = buf[pos++], siglen = buf[pos++];
    if (siglen != 1 || pos + 2 > end)
      return NULL;
    unsigned char sig = buf[pos++];
    if (buf[pos++] != 0)
      return NULL;
    if (sig == 's' || sig == 'o') {
      pos = (pos + 3) & ~(size_t)3;
      if (pos > end || end - pos < 4)
        return NULL;
      uint32_t len = u32(buf + pos, little);
      pos += 4;
      if ((size_t)len + 1 > end - pos || buf[pos + len] != 0)
        return NULL;
      if (id == 2 && len == sizeof iface - 1 && !memcmp(buf + pos, iface, len))
        matched_iface = 1;
      if (id == 3 && len == sizeof member - 1 &&
          !memcmp(buf + pos, member, len))
        matched_member = 1;
      if (id == 6 && len == sizeof iface - 1 && !memcmp(buf + pos, iface, len))
        dest = buf + pos;
      pos += (size_t)len + 1;
    } else if (sig == 'u') {
      pos = (pos + 3) & ~(size_t)3;
      if (pos > end || end - pos < 4)
        return NULL;
      pos += 4;
    } else if (sig == 'g') {
      if (pos >= end)
        return NULL;
      size_t len = buf[pos++];
      if (len + 1 > end - pos || buf[pos + len] != 0)
        return NULL;
      pos += len + 1;
    } else if (sig == 'y') {
      if (pos >= end)
        return NULL;
      pos++;
    } else
      return NULL;
  }
  if (matched_iface && matched_member)
    return dest;
  return NULL;
}
static int framed_relay(int src, int dst) {
  struct fds f = {0};
  char line[8192];
  size_t pos = 0;
  /* Authentication is line-oriented, followed by binary D-Bus frames. */
  for (;;) {
    if (pos == sizeof line || receive_exact(src, line + pos, 1, &f) < 0)
      goto fail;
    pos++;
    if (line[pos - 1] == '\n') {
      int begin = pos >= 7 && !memcmp(line + pos - 7, "BEGIN\r\n", 7);
      if (send_all(dst, line, pos, &f) < 0)
        goto fail;
      pos = 0;
      if (begin)
        break;
    }
  }
  for (;;) {
    unsigned char header[16];
    if (receive_exact(src, header, sizeof header, &f) < 0)
      goto fail;
    if (header[0] != 'l' && header[0] != 'B')
      goto fail;
    int little = header[0] == 'l';
    uint32_t body = u32(header + 4, little), fields = u32(header + 12, little);
    size_t aligned = ((size_t)fields + 7u) & ~(size_t)7u;
    size_t total = 16u + aligned + (size_t)body;
    if (total > MAX_MSG || total < 16u)
      goto fail;
    unsigned char *buf = malloc(total);
    if (!buf)
      goto fail;
    memcpy(buf, header, 16);
    if (receive_exact(src, buf + 16, total - 16, &f) < 0) {
      free(buf);
      goto fail;
    }
    if (header[1] == 1 && helper_check()) {
      /* Redirect only if recovery monitoring is ready and the item uses a bus
       * name. */
      unsigned char *dest = registration_destination(buf, fields, little);
      if (dest && fallback_start(buf + 16u + aligned, body, little))
        memcpy(dest, watcher_alias, sizeof watcher_alias - 1);
    }
    int result = send_all(dst, buf, total, &f);
    free(buf);
    if (result < 0)
      goto fail;
  }
fail:
  free_fds(&f);
  return -1;
}
static int raw_relay(int src, int dst) {
  for (;;) {
    char buf[65536], ctrl[CMSG_SPACE(MAX_FDS * sizeof(int))];
    struct iovec iov = {buf, sizeof buf};
    struct msghdr m = {0};
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = ctrl;
    m.msg_controllen = sizeof ctrl;
    ssize_t n = recvmsg(src, &m, 0);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return -1;
    struct fds f = {0};
    int bad = m.msg_flags & (MSG_TRUNC | MSG_CTRUNC);
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
      if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) {
        bad = 1;
        continue;
      }
      size_t count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
      int *v = (int *)CMSG_DATA(c);
      for (size_t k = 0; k < count; k++)
        if (f.len < MAX_FDS)
          f.data[f.len++] = v[k];
        else {
          close(v[k]);
          bad = 1;
        }
    }
    if (bad) {
      free_fds(&f);
      return -1;
    }
    if (send_all(dst, buf, n, &f) < 0)
      return -1;
  }
}
static void *relay(void *ptr) {
  struct args a = *(struct args *)ptr;
  free(ptr);
  if (a.framed)
    framed_relay(a.src, a.dst);
  else
    raw_relay(a.src, a.dst);
  shutdown(a.dst, SHUT_WR);
  if (atomic_fetch_sub(&a.pair->refs, 1) == 1) {
    close(a.pair->client);
    close(a.pair->server);
    free(a.pair);
  }
  return NULL;
}
static int spawn(struct pair *p, int src, int dst, int framed) {
  pthread_t t;
  struct args *a = malloc(sizeof *a);
  if (!a)
    return -1;
  *a = (struct args){p, src, dst, framed};
  if (pthread_create(&t, NULL, relay, a)) {
    free(a);
    return -1;
  }
  pthread_detach(t);
  return 0;
}
static void *server(void *unused) {
  (void)unused;
  for (;;) {
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0)
      break;
    if (getenv("EGL_EXPERIMENT_TRACE_PEERS")) {
      struct ucred cred;
      socklen_t sz = sizeof cred;
      if (!getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &sz))
        fprintf(stderr, "D-BUS PROXY PEER pid=%ld host=%ld\n", (long)cred.pid,
                (long)getpid());
    }
    int real = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    memcpy(addr.sun_path, upstream, strlen(upstream) + 1);
    if (real < 0 || connect(real, (struct sockaddr *)&addr, sizeof addr) < 0) {
      if (real >= 0)
        close(real);
      close(fd);
      continue;
    }
    struct pair *p = malloc(sizeof *p);
    if (!p) {
      close(real);
      close(fd);
      continue;
    }
    *p = (struct pair){.client = fd, .server = real, .refs = 2};
    if (spawn(p, fd, real, 1)) {
      close(fd);
      close(real);
      free(p);
      continue;
    }
    if (spawn(p, real, fd, 0)) {
      shutdown(fd, SHUT_RDWR);
      shutdown(real, SHUT_RDWR);
      if (atomic_fetch_sub(&p->refs, 1) == 1) {
        close(fd);
        close(real);
        free(p);
      }
    }
  }
  return NULL;
}
__attribute__((constructor)) static void init(void) {
  real_getenv = dlsym(RTLD_NEXT, "getenv");
  if (!real_getenv)
    return;
  const char *previous = real_getenv("EGL_PREVIOUS_LD_PRELOAD");
  if (previous)
    setenv("LD_PRELOAD", previous, 1);
  else
    unsetenv("LD_PRELOAD");
  unsetenv("EGL_PREVIOUS_LD_PRELOAD");
  const char *alias = real_getenv("EGL_INLINE_WATCHER_ALIAS");
  if (alias) {
    if (strlen(alias) != 29 ||
        strncmp(alias, "org.kde.StatusNotifierWatch", 27) ||
        !strcmp(alias, "org.kde.StatusNotifierWatcher") ||
        !g_dbus_is_name(alias))
      return;
    memcpy(watcher_alias, alias, 30);
  }
  const char *address = real_getenv("DBUS_SESSION_BUS_ADDRESS"),
             *path = real_getenv("EGL_INLINE_PROXY_SOCKET"),
             *helper = real_getenv("EGL_INLINE_HELPER_SOCKET");
  if (!address || strncmp(address, "unix:path=", 10) || !path || !helper ||
      strlen(helper) >= sizeof helper_socket)
    return;
  memcpy(helper_socket, helper, strlen(helper) + 1);
  const char *start = address + 10, *end = strchr(start, ',');
  size_t n = end ? (size_t)(end - start) : strlen(start);
  if (n >= sizeof upstream || strlen(path) >= sizeof upstream)
    return;
#ifdef EGL_TRAY_TESTING
  force_test_proxy = real_getenv("EGL_EXPERIMENT_FORCE_PROXY") != NULL;
#endif
  if (load_tray_symbols() < 0 && !force_test_proxy)
    return;
  if (strlen(address) >= sizeof original_address)
    return;
  memcpy(original_address, address, strlen(address) + 1);
  memcpy(upstream, start, n);
  upstream[n] = 0;
  listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (listener < 0)
    return;
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  memcpy(a.sun_path, path, strlen(path) + 1);
  if (bind(listener, (struct sockaddr *)&a, sizeof a) < 0 ||
      chmod(path, 0600) < 0 || listen(listener, 16) < 0) {
    close(listener);
    return;
  }
  memcpy(bound_socket, path, strlen(path) + 1);
  const char *directory = real_getenv("EGL_PROXY_RUNTIME_DIR");
  if (directory && strlen(directory) < sizeof cleanup_dir)
    memcpy(cleanup_dir, directory, strlen(directory) + 1);
  pthread_t t;
  if (pthread_create(&t, NULL, server, NULL)) {
    close(listener);
    return;
  }
  pthread_detach(t);
  snprintf(proxy_address, sizeof proxy_address, "unix:path=%s", path);
  atomic_store_explicit(&launcher_pid, getpid(), memory_order_release);
}

__attribute__((destructor)) static void fini(void) {
  pid_t owner = atomic_load_explicit(&launcher_pid, memory_order_acquire);
  if (owner && owner == getpid()) {
    if (bound_socket[0])
      unlink(bound_socket);
    if (cleanup_dir[0])
      rmdir(cleanup_dir);
  }
}
