/*
 * cexec.c —— cmdexecutor 的最小客户端（用来验证 V9 的协议与 uid 校验）
 *
 * 用法：cexec "要执行的命令"
 *
 * 预期行为：
 *   - 以 uid 1000 的身份运行  → 命令被 root 执行，输出打回来
 *   - 以 shell(2000) 运行     → 服务端回 "permission check fail"
 *
 * 编译：
 *   clang --target=armv7a-linux-androideabi -nostdlib -static \
 *         -fuse-ld=lld -O2 -fno-builtin -o cexec cexec.c
 */

typedef unsigned int u32;

static inline long sc(long n, long a, long b, long c, long d, long e, long f) {
  register long r0 asm("r0") = a;
  register long r1 asm("r1") = b;
  register long r2 asm("r2") = c;
  register long r3 asm("r3") = d;
  register long r4 asm("r4") = e;
  register long r5 asm("r5") = f;
  register long r7 asm("r7") = n;
  asm volatile("svc 0" : "+r"(r0)
               : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7)
               : "memory");
  return r0;
}
static long sys_write(int fd, const void *p, unsigned n) { return sc(4, fd, (long)p, n, 0, 0, 0); }
static long sys_exit(int c) { return sc(1, c, 0, 0, 0, 0, 0); }
static long sys_socket(int d, int t, int p) { return sc(281, d, t, p, 0, 0, 0); }
static long sys_connect(int fd, void *a, int l) { return sc(283, fd, (long)a, l, 0, 0, 0); }
static long sys_sendto(int fd, void *b, unsigned l, int fl) { return sc(290, fd, (long)b, l, fl, 0, 0); }
static long sys_recvfrom(int fd, void *b, unsigned l, int fl) { return sc(292, fd, (long)b, l, fl, 0, 0); }
static long sys_getpid(void) { return sc(20, 0, 0, 0, 0, 0, 0); }

static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }

struct sockaddr_un {
  unsigned short sa_family;
  char path[108];
};

static void run(int argc, char **argv) {
  if (argc < 2) {
    const char *u = "usage: cexec \"command\"\n";
    sys_write(1, u, slen(u));
    sys_exit(2);
  }
  struct sockaddr_un a;
  char *p = (char *)&a;
  for (unsigned i = 0; i < sizeof(a); i++) p[i] = 0;
  a.sa_family = 1;
  const char *path = "/dev/socket/cmdexecutor";
  unsigned pl = slen(path);
  for (unsigned i = 0; i < pl && i < 106; i++) a.path[i] = path[i];
  int fd = (int)sys_socket(1, 1, 0);
  if (fd < 0) { sys_write(1, "socket fail\n", 12); sys_exit(3); }
  long r = sys_connect(fd, &a, 2 + (int)pl + 1);
  if (r < 0) { sys_write(1, "connect fail\n", 13); sys_exit(4); }

  /* 组装 "<pid>|<cmd>"，前面加 2 字节小端长度 */
  char msg[512];
  int n = 0;
  long pid = sys_getpid();
  char dig[16]; int dn = 0;
  if (pid == 0) dig[dn++] = '0';
  while (pid > 0) { dig[dn++] = (char)('0' + (pid % 10)); pid /= 10; }
  while (dn > 0) msg[n++] = dig[--dn];
  msg[n++] = '|';
  const char *cmd = argv[1];
  for (unsigned i = 0; cmd[i] && n < 500; i++) msg[n++] = cmd[i];

  char out[512];
  out[0] = (char)(n & 0xff);
  out[1] = (char)((n >> 8) & 0xff);
  for (int i = 0; i < n; i++) out[2 + i] = msg[i];
  sys_sendto(fd, out, (unsigned)(n + 2), 0);

  char buf[2048];
  for (;;) {
    long rd = sys_recvfrom(fd, buf, sizeof(buf), 0);
    if (rd <= 0) break;
    sys_write(1, buf, (unsigned)rd);
  }
  sys_write(1, "\n", 1);
  sys_exit(0);
}

__attribute__((naked)) void _start(void) { asm volatile("mov r0, sp\n\tb run_c"); }
void run_c(long *sp) {
  int argc = (int)sp[0];
  char **argv = (char **)&sp[1];
  run(argc, argv);
}
