/*
 * su.c —— 1.5 KB 的静态 setuid su
 *
 * 行为：
 *   su -c "命令"  →  setresgid(0)/setresuid(0) 后 exec /system/bin/sh -c
 *   不带参数      →  exec /system/bin/sh
 *
 * 编译：
 *   clang --target=armv7a-linux-androideabi -nostdlib -static -fuse-ld=lld \
 *         -O2 -fno-builtin -o su su.c
 *
 * 安装（需要先 rwmount）：
 *   cat su > /system/bin/su && chown 0:0 /system/bin/su && chmod 4755 /system/bin/su
 *
 * !! 重要：这不是「真 root」
 *   从 adb shell(uid 2000) 起来时，adbd 已经把 bounding set 砍到只剩
 *   CAP_SETUID|CAP_SETGID，于是 setuid-root 之后 CapEff=0：
 *     $ su -c 'grep Cap /proc/self/status'
 *     CapEff: 0000000000000000
 *     CapBnd: 00000000000000c0
 *   读 /data/misc/keystore、写 /data 下的 system 目录都会被 DAC 拦。
 *   只有从 App 进程（bounding set 完整）调起才是全权。
 *   要「真 root」请看同目录 rshd.rc（init 服务，bounding set 完整）。
 *
 *   另外 setresgid(0,0,0) 在 adb shell 里会返回 EPERM（缺 CAP_SETGID 生效位），
 *   所以 gid 仍是 2000；这不影响 uid 0，但会影响写 group 目录。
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
static long sys_setgid(int g) { return sc(214, g, 0, 0, 0, 0, 0); }
static long sys_setuid(int u) { return sc(213, u, 0, 0, 0, 0, 0); }
static long sys_setresgid(int r, int e, int s) { return sc(170, r, e, s, 0, 0, 0); }
static long sys_setresuid(int r, int e, int s) { return sc(164, r, e, s, 0, 0, 0); }
static long sys_execve(const char *p, char **argv, char **envp) { return sc(11, (long)p, (long)argv, (long)envp, 0, 0, 0); }
static long sys_write(int fd, const void *p, unsigned n) { return sc(4, fd, (long)p, n, 0, 0, 0); }
static long sys_exit(int c) { return sc(1, c, 0, 0, 0, 0, 0); }
static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }

static char *g_env[] = {
  "PATH=/sbin:/system/sbin:/system/bin:/system/xbin",
  "HOME=/",
  "USER=root",
  "SHELL=/system/bin/sh",
  0
};

static void run(int argc, char **argv) {
  /* 顺序：先 gid 再 uid */
  sys_setresgid(0, 0, 0);
  sys_setresuid(0, 0, 0);
  sys_setgid(0);
  sys_setuid(0);
  char *sh = (char *)"/system/bin/sh";
  if (argc >= 3 && argv[1][0] == '-' && argv[1][1] == 'c') {
    char *a[4];
    a[0] = sh;
    a[1] = (char *)"-c";
    a[2] = argv[2];
    a[3] = 0;
    sys_execve(sh, a, g_env);
  } else {
    char *a[2];
    a[0] = sh;
    a[1] = 0;
    sys_execve(sh, a, g_env);
  }
  const char *e = "su: exec failed\n";
  sys_write(2, e, slen(e));
  sys_exit(1);
}

__attribute__((naked)) void _start(void) { asm volatile("mov r0, sp\n\tb run_c"); }
void run_c(long *sp) {
  int argc = (int)sp[0];
  char **argv = (char **)&sp[1];
  run(argc, argv);
}
