/* Exercise D-Bus auth and a registration frame split across many writes. */
#include "../../tray/egl-ksni-proxy.c"
#include <assert.h>
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
static int ready(void) { return 1; }
static int fallback_ready(const unsigned char *body, size_t len, int little) {
  (void)little;
  return len >= 5 && body[4] != '/';
}
struct test_pair {
  int in, out;
};
static void *run_test(void *p) {
  struct test_pair *t = p;
  framed_relay(t->in, t->out);
  return NULL;
}
int main(void) {
  /* These paths mirror the legacy and v0 symbols in Epic's builds. */
  assert(is_tray_run_symbol("_ZN4ksni7service3run28_$u7b$$u7b$closure$u7d$$u7d$17h85380aa94f67dc40E"));
  assert(is_tray_run_symbol("_RNvNtC4ksni7service3run"));
  assert(is_tray_run_symbol("_RNCINvNtCslCG2IaVyREO_4ksni7service3runNtNtNtCs6QPAqQHM9OX_9tray_icon13platform_impl8platform18StatusNotifierTrayE0BH_"));
  assert(is_tray_run_symbol("_RNCNCNCNCINvNtCslCG2IaVyREO_4ksni7service3runNtNtNtCs6QPAqQHM9OX_9tray_icon13platform_impl8platform18StatusNotifierTrayE0s5_000BN_"));
  assert(!is_tray_run_symbol(NULL));
  assert(!is_tray_run_symbol("_RNvNtCsabc4ksni7service3run"));
  assert(!is_tray_run_symbol("_RNvNtCsabc_5ksni27service3run"));
  assert(!is_tray_run_symbol("_RNvNtCsabc_4ksni7service7runaway"));
  assert(!is_tray_run_symbol("_RNvINvNtC4core3ptr13drop_in_placeINvNtC4ksni7service3runEE"));
  puts("Legacy and v0 ksni run symbols recognized; unrelated paths rejected");
  helper_check = ready;
  fallback_start = fallback_ready;
  int in[2], out[2];
  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, in));
  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, out));
  struct test_pair t = {in[1], out[1]};
  pthread_t thread;
  assert(!pthread_create(&thread, NULL, run_test, &t));
  assert(write(in[0], "BEGIN\r\n", 7) == 7);
  char auth[7];
  assert(read(out[0], auth, 7) == 7);
  GDBusMessage *msg = g_dbus_message_new_method_call(
      "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
      "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem");
  g_dbus_message_set_serial(msg, 1);
  g_dbus_message_set_body(
      msg, g_variant_new("(s)", "org.kde.StatusNotifierItem-123-1"));
  gsize n = 0;
  GError *error = NULL;
  guchar *blob =
      g_dbus_message_to_blob(msg, &n, G_DBUS_CAPABILITY_FLAGS_NONE, &error);
  assert(blob && n > 40);
  /* The receiver must reassemble the frame even when its fields are split. */
  for (size_t p = 0; p < n;) {
    size_t chunk = (p % 7) + 1;
    if (chunk > n - p)
      chunk = n - p;
    assert(write(in[0], blob + p, chunk) == (ssize_t)chunk);
    p += chunk;
  }
  guchar *result = malloc(n);
  assert(result);
  size_t got = 0;
  while (got < n) {
    ssize_t k = read(out[0], result + got, n - got);
    assert(k > 0);
    got += k;
  }
  GDBusMessage *outmsg = g_dbus_message_new_from_blob(
      result, n, G_DBUS_CAPABILITY_FLAGS_NONE, &error);
  assert(outmsg);
  assert(!strcmp(g_dbus_message_get_destination(outmsg),
                 "org.kde.StatusNotifierWatchex"));
  assert(!strcmp(g_dbus_message_get_interface(outmsg),
                 "org.kde.StatusNotifierWatcher"));
  puts("Split registration was reassembled and redirected");
  g_object_unref(msg);
  g_object_unref(outmsg);
  g_free(blob);
  free(result);
  msg = g_dbus_message_new_method_call(
      "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
      "org.kde.StatusNotifierWatcher", "UnrelatedMethod");
  g_dbus_message_set_serial(msg, 2);
  blob = g_dbus_message_to_blob(msg, &n, G_DBUS_CAPABILITY_FLAGS_NONE, &error);
  assert(blob);
  assert(write(in[0], blob, n) == (ssize_t)n);
  result = malloc(n);
  assert(result);
  got = 0;
  while (got < n) {
    ssize_t k = read(out[0], result + got, n - got);
    assert(k > 0);
    got += k;
  }
  assert(!memcmp(blob, result, n));
  puts("Unrelated D-Bus message was unchanged");
  g_object_unref(msg);
  g_free(blob);
  free(result);
  msg = g_dbus_message_new_method_call(
      "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
      "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem");
  g_dbus_message_set_serial(msg, 4);
  g_dbus_message_set_body(msg, g_variant_new("(s)", "/StatusNotifierItem"));
  blob = g_dbus_message_to_blob(msg, &n, G_DBUS_CAPABILITY_FLAGS_NONE, &error);
  assert(blob);
  assert(write(in[0], blob, n) == (ssize_t)n);
  result = malloc(n);
  assert(result);
  got = 0;
  while (got < n) {
    ssize_t k = read(out[0], result + got, n - got);
    assert(k > 0);
    got += k;
  }
  assert(!memcmp(blob, result, n));
  puts("Path-only registration stayed on the original watcher");
  g_object_unref(msg);
  g_free(blob);
  free(result);
  msg = g_dbus_message_new_method_call("org.example.Target",
                                       "/org/example/Target",
                                       "org.example.Target", "Transfer");
  g_dbus_message_set_serial(msg, 3);
  g_dbus_message_set_body(msg, g_variant_new("(h)", 0));
  int transfer[2];
  assert(!pipe(transfer));
  assert(write(transfer[1], "Q", 1) == 1);
  GUnixFDList *list = g_unix_fd_list_new();
  assert(g_unix_fd_list_append(list, transfer[0], &error) == 0);
  g_dbus_message_set_unix_fd_list(msg, list);
  g_dbus_message_set_num_unix_fds(msg, 1);
  blob = g_dbus_message_to_blob(
      msg, &n, G_DBUS_CAPABILITY_FLAGS_UNIX_FD_PASSING, &error);
  assert(blob);
  char control[CMSG_SPACE(sizeof(int))] = {0};
  struct iovec iov = {blob, n};
  struct msghdr sm = {0};
  sm.msg_iov = &iov;
  sm.msg_iovlen = 1;
  sm.msg_control = control;
  sm.msg_controllen = sizeof control;
  struct cmsghdr *ch = CMSG_FIRSTHDR(&sm);
  ch->cmsg_level = SOL_SOCKET;
  ch->cmsg_type = SCM_RIGHTS;
  ch->cmsg_len = CMSG_LEN(sizeof(int));
  memcpy(CMSG_DATA(ch), &transfer[0], sizeof(int));
  assert(sendmsg(in[0], &sm, 0) == (ssize_t)n);
  result = malloc(n);
  assert(result);
  char received[CMSG_SPACE(sizeof(int))] = {0};
  struct iovec riov = {result, n};
  struct msghdr rm = {0};
  rm.msg_iov = &riov;
  rm.msg_iovlen = 1;
  rm.msg_control = received;
  rm.msg_controllen = sizeof received;
  ssize_t first = recvmsg(out[0], &rm, 0);
  assert(first > 0);
  ch = CMSG_FIRSTHDR(&rm);
  assert(ch && ch->cmsg_level == SOL_SOCKET && ch->cmsg_type == SCM_RIGHTS);
  int received_fd;
  memcpy(&received_fd, CMSG_DATA(ch), sizeof received_fd);
  char byte = 0;
  assert(read(received_fd, &byte, 1) == 1 && byte == 'Q');
  got = (size_t)first;
  while (got < n) {
    ssize_t k = read(out[0], result + got, n - got);
    assert(k > 0);
    got += k;
  }
  assert(!memcmp(blob, result, n));
  close(received_fd);
  close(transfer[0]);
  close(transfer[1]);
  g_object_unref(list);
  puts("Unix file descriptor was forwarded");
  shutdown(in[0], SHUT_WR);
  pthread_join(thread, NULL);
  g_object_unref(msg);
  g_free(blob);
  free(result);
  close(in[0]);
  close(in[1]);
  close(out[0]);
  close(out[1]);
  return 0;
}
