/*
 * remount.c —— 把 system-as-root 的 "/" 重挂成 rw / ro
 *
 * 为什么不用 toybox：
 *   $ mount -o remount,rw /
 *   mount: / not user mountable in fstab
 * "/" 是 /dev/root（system-as-root），toybox 走 fstab 检查会直接拒绝；
 * 直接调 mount(2) 就绕开了。
 *
 * 编译（同一份源码编两次）：
 *   clang --target=armv7a-linux-androideabi -nostdlib -static -fuse-ld=lld \
 *         -O2 -fno-builtin -o rwmount remount.c
 *   clang --target=armv7a-linux-androideabi -nostdlib -static -fuse-ld=lld \
 *         -O2 -fno-builtin -DRO -o romount remount.c
 *
 * 前提：uid 0 且带 CAP_SYS_ADMIN（cmdexecutor / init 服务里跑，adb shell 的 su 不行）。
 * 本机没有 dm-verity / AVB，所以改完 sync 就是持久的。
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
static long sys_mount(const char *src, const char *tgt, const char *fst, u32 flags, const void *data) {
  return sc(21, (long)src, (long)tgt, (long)fst, flags, (long)data, 0);
}
static long sys_getuid(void) { return sc(199, 0, 0, 0, 0, 0, 0); }
static long sys_write(int fd, const void *p, unsigned n) { return sc(4, fd, (long)p, n, 0, 0, 0); }
static long sys_exit(int c) { return sc(1, c, 0, 0, 0, 0, 0); }

static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static void pnum(long v) {
  char b[24]; int i = 0; char o[24]; int j = 0;
  if (v == 0) b[i++] = '0';
  while (v > 0) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
  while (i > 0) o[j++] = b[--i];
  sys_write(1, o, j);
}

#define MS_RDONLY 1
#define MS_REMOUNT 32

#ifdef RO
#define FLAGS (MS_REMOUNT | MS_RDONLY)
#define MSG "ro done\n"
#else
#define FLAGS (MS_REMOUNT)
#define MSG "rw done\n"
#endif

void run(void) {
  if (sys_getuid() != 0) { const char *e = "not root\n"; sys_write(1, e, slen(e)); sys_exit(9); }
  long r = sys_mount("/dev/root", "/", "ext4", FLAGS, 0);
  if (r < 0) {
    const char *e = "mount errno=";
    sys_write(1, e, slen(e));
    pnum(-r);
    sys_write(1, "\n", 1);
    sys_exit(1);
  }
  sys_write(1, MSG, slen(MSG));
  sys_exit(0);
}

/* 静态链接无 libc，_start 自己写；run 必须非 static，供下面的跳转可见 */
__attribute__((naked)) void _start(void) { asm volatile("b run"); }
