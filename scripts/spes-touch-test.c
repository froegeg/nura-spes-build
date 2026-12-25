/*
 * spes-touch-test.c - freestanding evdev diagnostic for the spes U4 boot.
 *
 * Build (static aarch64, no libc):
 *   clang --target=aarch64-linux-gnu -std=c11 -O2 -ffreestanding -fno-builtin \
 *     -fno-stack-protector -fno-pic -no-pie -nostdlib -static -fuse-ld=lld \
 *     -Wl,-e,_start -Wl,--build-id=none -Wl,-z,noexecstack \
 *     -o out/spes-touch-test scripts/spes-touch-test.c
 *
 * Usage:
 *   spes-touch-test <event-dev> <duration-sec> <log-file> [console]
 *
 * Detailed capability information and every decoded evdev event are written
 * to <log-file>. Concise progress and the final summary are written to both
 * <log-file> and <console> (default /dev/console). The program never links
 * against libc and uses only raw Linux syscalls, so it can run in the minimal
 * Alpine initramfs without extra shared libraries.
 */

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long u64;
typedef long s64;
typedef unsigned long usize;
typedef long isize;

struct input_event {
    s64 tv_sec;
    s64 tv_usec;
    u16 type;
    u16 code;
    s32 value;
};

struct input_id {
    u16 bustype;
    u16 vendor;
    u16 product;
    u16 version;
};

struct input_absinfo {
    s32 value;
    s32 minimum;
    s32 maximum;
    s32 fuzz;
    s32 flat;
    s32 resolution;
};

struct ktimespec {
    s64 tv_sec;
    s64 tv_nsec;
};

_Static_assert(sizeof(struct input_event) == 24, "input_event must be 24 bytes");
_Static_assert(sizeof(struct input_id) == 8, "input_id must be 8 bytes");
_Static_assert(sizeof(struct input_absinfo) == 24, "input_absinfo must be 24 bytes");

#if defined(__aarch64__)
#define SYS_ioctl 29
#define SYS_openat 56
#define SYS_close 57
#define SYS_read 63
#define SYS_write 64
#define SYS_nanosleep 101
#define SYS_clock_gettime 113

static inline long sys_call(long n, long a0, long a1, long a2, long a3, long a4, long a5)
{
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory");
    return x0;
}

__asm__(
    ".text\n"
    ".global _start\n"
    ".type _start, %function\n"
    "_start:\n"
    "    mov x0, sp\n"
    "    bl c_main\n"
    "    mov x8, #93\n"
    "    svc #0\n"
    ".size _start, .-_start\n");

#elif defined(__x86_64__)
#define SYS_read 0
#define SYS_write 1
#define SYS_close 3
#define SYS_ioctl 16
#define SYS_nanosleep 35
#define SYS_clock_gettime 228
#define SYS_openat 257

static inline long sys_call(long n, long a0, long a1, long a2, long a3, long a4, long a5)
{
    register long rax __asm__("rax") = n;
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    register long r10 __asm__("r10") = a3;
    register long r8 __asm__("r8") = a4;
    register long r9 __asm__("r9") = a5;
    __asm__ volatile("syscall"
                     : "+r"(rax)
                     : "r"(rdi), "r"(rsi), "r"(rdx), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return rax;
}

__asm__(
    ".text\n"
    ".global _start\n"
    ".type _start, @function\n"
    "_start:\n"
    "    mov %rsp, %rdi\n"
    "    and $-16, %rsp\n"
    "    call c_main\n"
    "    mov %eax, %edi\n"
    "    mov $60, %eax\n"
    "    syscall\n"
    ".size _start, .-_start\n");
#else
#error "unsupported architecture"
#endif

static long sys_read(int fd, void *buf, usize count)
{
    return sys_call(SYS_read, fd, (long)buf, (long)count, 0, 0, 0);
}

static long sys_write(int fd, const void *buf, usize count)
{
    return sys_call(SYS_write, fd, (long)buf, (long)count, 0, 0, 0);
}

static int sys_openat(int dirfd, const char *path, int flags, int mode)
{
    return (int)sys_call(SYS_openat, dirfd, (long)path, flags, mode, 0, 0);
}

static int sys_close(int fd)
{
    return (int)sys_call(SYS_close, fd, 0, 0, 0, 0, 0);
}

static long sys_ioctl(int fd, unsigned long request, void *arg)
{
    return sys_call(SYS_ioctl, fd, (long)request, (long)arg, 0, 0, 0);
}

static long sys_clock_gettime(int clk, struct ktimespec *ts)
{
    return sys_call(SYS_clock_gettime, clk, (long)ts, 0, 0, 0, 0);
}

static long sys_nanosleep(const struct ktimespec *req, struct ktimespec *rem)
{
    return sys_call(SYS_nanosleep, (long)req, (long)rem, 0, 0, 0, 0);
}

void *memset(void *dst, int c, usize n)
{
    u8 *d = (u8 *)dst;
    while (n--)
        *d++ = (u8)c;
    return dst;
}

void *memcpy(void *dst, const void *src, usize n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, usize n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d < s) {
        while (n--)
            *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

static usize str_len(const char *s)
{
    usize n = 0;
    if (!s)
        return 0;
    while (s[n])
        n++;
    return n;
}

static int parse_u64(const char *s, u64 *out)
{
    u64 v = 0;
    if (!s || !*s)
        return 0;
    while (*s) {
        if (*s < '0' || *s > '9')
            return 0;
        v = v * 10ULL + (u64)(*s - '0');
        if (v > 1000000000ULL)
            return 0;
        s++;
    }
    *out = v;
    return 1;
}

static void raw_write(int fd, const char *buf, usize len)
{
    if (fd < 0)
        return;
    while (len) {
        long r = sys_write(fd, buf, len);
        if (r < 0) {
            if (r == -4) /* EINTR */
                continue;
            break;
        }
        if (r == 0)
            break;
        buf += (usize)r;
        len -= (usize)r;
    }
}

static void out_str(int fd, const char *s)
{
    if (fd >= 0)
        raw_write(fd, s, str_len(s));
}

struct sb {
    char b[1024];
    usize n;
};

static void sb_init(struct sb *s)
{
    s->n = 0;
}

static void sb_ch(struct sb *s, char c)
{
    if (s->n < sizeof(s->b))
        s->b[s->n++] = c;
}

static void sb_str(struct sb *s, const char *t)
{
    if (!t)
        t = "(null)";
    while (*t)
        sb_ch(s, *t++);
}

static void sb_u64(struct sb *s, u64 v)
{
    char tmp[24];
    int n = 0;
    if (v == 0) {
        sb_ch(s, '0');
        return;
    }
    while (v) {
        tmp[n++] = (char)('0' + (int)(v % 10ULL));
        v /= 10ULL;
    }
    while (n)
        sb_ch(s, tmp[--n]);
}

static void sb_pad_u64(struct sb *s, u64 v, int width)
{
    char tmp[24];
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v) {
            tmp[n++] = (char)('0' + (int)(v % 10ULL));
            v /= 10ULL;
        }
    }
    while (n < width) {
        sb_ch(s, '0');
        width--;
    }
    while (n)
        sb_ch(s, tmp[--n]);
}

static void sb_s64(struct sb *s, s64 v)
{
    if (v < 0) {
        sb_ch(s, '-');
        sb_u64(s, (u64)(-(v + 1)) + 1ULL);
    } else {
        sb_u64(s, (u64)v);
    }
}

static void sb_hex_byte(struct sb *s, u8 b)
{
    static const char h[] = "0123456789abcdef";
    sb_ch(s, h[(b >> 4) & 0xf]);
    sb_ch(s, h[b & 0xf]);
}

static void sb_hex_bits(struct sb *s, const u8 *bits, usize nbytes)
{
    usize i;
    for (i = 0; i < nbytes; i++)
        sb_hex_byte(s, bits[i]);
}

static void sb_timestamp(struct sb *s, u64 us)
{
    sb_ch(s, '+');
    sb_pad_u64(s, us / 1000000ULL, 3);
    sb_ch(s, '.');
    sb_pad_u64(s, us % 1000000ULL, 6);
}

static void sb_line(struct sb *s, int fd)
{
    sb_ch(s, '\n');
    raw_write(fd, s->b, s->n);
}

static void sb_line_both(struct sb *s, int fd1, int fd2)
{
    sb_ch(s, '\n');
    raw_write(fd1, s->b, s->n);
    raw_write(fd2, s->b, s->n);
}

static void emit_kv_str_both(int logfd, int consfd, const char *key, const char *val)
{
    struct sb l;
    sb_init(&l);
    sb_str(&l, key);
    sb_ch(&l, '=');
    sb_str(&l, val);
    sb_line_both(&l, logfd, consfd);
}

static void emit_kv_u64_both(int logfd, int consfd, const char *key, u64 val)
{
    struct sb l;
    sb_init(&l);
    sb_str(&l, key);
    sb_ch(&l, '=');
    sb_u64(&l, val);
    sb_line_both(&l, logfd, consfd);
}

static void emit_kv_s64_both(int logfd, int consfd, const char *key, s64 val)
{
    struct sb l;
    sb_init(&l);
    sb_str(&l, key);
    sb_ch(&l, '=');
    sb_s64(&l, val);
    sb_line_both(&l, logfd, consfd);
}

#define AT_FDCWD (-100)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_NONBLOCK 04000
#define O_NOCTTY 0400
#define EINTR 4
#define EAGAIN 11

#define IOC_READ 2UL
#define IOC(dir, type, nr, size) \
    (((u64)(dir) << 30) | ((u64)(type) << 8) | ((u64)(nr) << 0) | ((u64)(size) << 16))

#define EVIOCGVERSION IOC(IOC_READ, 'E', 0x01, 4)
#define EVIOCGID IOC(IOC_READ, 'E', 0x02, 8)
#define EVIOCGNAME(len) IOC(IOC_READ, 'E', 0x06, (len))
#define EVIOCGPHYS(len) IOC(IOC_READ, 'E', 0x07, (len))
#define EVIOCGUNIQ(len) IOC(IOC_READ, 'E', 0x08, (len))
#define EVIOCGPROP(len) IOC(IOC_READ, 'E', 0x09, (len))
#define EVIOCGBIT(ev, len) IOC(IOC_READ, 'E', 0x20 + (ev), (len))
#define EVIOCGABS(abs) IOC(IOC_READ, 'E', 0x40 + (abs), 24)

#define EV_SYN 0x00
#define EV_KEY 0x01
#define EV_REL 0x02
#define EV_ABS 0x03
#define EV_MSC 0x04
#define EV_SW 0x05
#define EV_LED 0x11
#define EV_SND 0x12
#define EV_REP 0x14
#define EV_FF 0x15
#define EV_PWR 0x16
#define EV_FF_STATUS 0x17

#define SYN_REPORT 0
#define SYN_CONFIG 1
#define SYN_MT_REPORT 2
#define SYN_DROPPED 3

#define BTN_TOUCH 0x14a
#define ABS_X 0x00
#define ABS_Y 0x01
#define ABS_PRESSURE 0x18

static const char *ev_type_name(u16 t)
{
    switch (t) {
    case EV_SYN: return "EV_SYN";
    case EV_KEY: return "EV_KEY";
    case EV_REL: return "EV_REL";
    case EV_ABS: return "EV_ABS";
    case EV_MSC: return "EV_MSC";
    case EV_SW: return "EV_SW";
    case EV_LED: return "EV_LED";
    case EV_SND: return "EV_SND";
    case EV_REP: return "EV_REP";
    case EV_FF: return "EV_FF";
    case EV_PWR: return "EV_PWR";
    case EV_FF_STATUS: return "EV_FF_STATUS";
    default: return 0;
    }
}

static const char *syn_name(u16 c)
{
    switch (c) {
    case SYN_REPORT: return "SYN_REPORT";
    case SYN_CONFIG: return "SYN_CONFIG";
    case SYN_MT_REPORT: return "SYN_MT_REPORT";
    case SYN_DROPPED: return "SYN_DROPPED";
    default: return 0;
    }
}

static const char *key_name(u16 c)
{
    switch (c) {
    case 0x140: return "BTN_TOOL_PEN";
    case 0x141: return "BTN_TOOL_RUBBER";
    case 0x142: return "BTN_TOOL_BRUSH";
    case 0x143: return "BTN_TOOL_PENCIL";
    case 0x144: return "BTN_TOOL_AIRBRUSH";
    case 0x145: return "BTN_TOOL_FINGER";
    case 0x146: return "BTN_TOOL_MOUSE";
    case 0x147: return "BTN_TOOL_LENS";
    case 0x148: return "BTN_TOOL_QUINTTAP";
    case BTN_TOUCH: return "BTN_TOUCH";
    case 0x14d: return "BTN_TOOL_DOUBLETAP";
    case 0x14e: return "BTN_TOOL_TRIPLETAP";
    case 0x14f: return "BTN_TOOL_QUADTAP";
    default: return 0;
    }
}

static const char *abs_name(u16 c)
{
    switch (c) {
    case 0x00: return "ABS_X";
    case 0x01: return "ABS_Y";
    case 0x02: return "ABS_Z";
    case 0x03: return "ABS_RX";
    case 0x04: return "ABS_RY";
    case 0x05: return "ABS_RZ";
    case 0x06: return "ABS_THROTTLE";
    case 0x07: return "ABS_RUDDER";
    case 0x08: return "ABS_WHEEL";
    case 0x09: return "ABS_GAS";
    case 0x0a: return "ABS_BRAKE";
    case 0x10: return "ABS_HAT0X";
    case 0x11: return "ABS_HAT0Y";
    case 0x18: return "ABS_PRESSURE";
    case 0x19: return "ABS_DISTANCE";
    case 0x1a: return "ABS_TILT_X";
    case 0x1b: return "ABS_TILT_Y";
    case 0x1c: return "ABS_TOOL_WIDTH";
    case 0x20: return "ABS_VOLUME";
    case 0x21: return "ABS_PROFILE";
    case 0x22: return "ABS_SND_PROFILE";
    case 0x28: return "ABS_MISC";
    case 0x2f: return "ABS_MT_SLOT";
    case 0x30: return "ABS_MT_TOUCH_MAJOR";
    case 0x31: return "ABS_MT_TOUCH_MINOR";
    case 0x32: return "ABS_MT_WIDTH_MAJOR";
    case 0x33: return "ABS_MT_WIDTH_MINOR";
    case 0x34: return "ABS_MT_ORIENTATION";
    case 0x35: return "ABS_MT_POSITION_X";
    case 0x36: return "ABS_MT_POSITION_Y";
    case 0x37: return "ABS_MT_TOOL_TYPE";
    case 0x38: return "ABS_MT_BLOB_ID";
    case 0x39: return "ABS_MT_TRACKING_ID";
    case 0x3a: return "ABS_MT_PRESSURE";
    case 0x3b: return "ABS_MT_DISTANCE";
    case 0x3c: return "ABS_MT_TOOL_X";
    case 0x3d: return "ABS_MT_TOOL_Y";
    default: return 0;
    }
}

static const char *msc_name(u16 c)
{
    switch (c) {
    case 0x00: return "MSC_SERIAL";
    case 0x01: return "MSC_PULSELED";
    case 0x02: return "MSC_GESTURE";
    case 0x03: return "MSC_RAW";
    case 0x04: return "MSC_SCAN";
    case 0x05: return "MSC_TIMESTAMP";
    default: return 0;
    }
}

static const char *prop_name(u16 c)
{
    switch (c) {
    case 0: return "INPUT_PROP_POINTER";
    case 1: return "INPUT_PROP_DIRECT";
    case 2: return "INPUT_PROP_BUTTONPAD";
    case 3: return "INPUT_PROP_SEMI_MT";
    case 4: return "INPUT_PROP_TOPBUTTONPAD";
    case 5: return "INPUT_PROP_POINTING_STICK";
    case 6: return "INPUT_PROP_ACCELEROMETER";
    case 7: return "INPUT_PROP_PRESSUREPAD";
    default: return 0;
    }
}

static int bit_test(const u8 *bits, unsigned int bit)
{
    return (bits[bit >> 3] >> (bit & 7U)) & 1;
}

static void sb_ev_type(struct sb *s, u16 t)
{
    const char *n = ev_type_name(t);
    if (n)
        sb_str(s, n);
    else {
        sb_str(s, "EV_");
        sb_u64(s, t);
    }
}

static void sb_abs_code(struct sb *s, u16 c)
{
    const char *n = abs_name(c);
    if (n)
        sb_str(s, n);
    else {
        sb_str(s, "ABS_");
        sb_u64(s, c);
    }
}

static void sb_key_code(struct sb *s, u16 c)
{
    const char *n = key_name(c);
    if (n)
        sb_str(s, n);
    else {
        sb_str(s, "KEY_");
        sb_u64(s, c);
    }
}

static u64 mono_us(void)
{
    struct ktimespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    if (sys_clock_gettime(1 /* CLOCK_MONOTONIC */, &ts) < 0)
        return 0;
    return (u64)ts.tv_sec * 1000000ULL + (u64)ts.tv_nsec / 1000ULL;
}

static void sleep_10ms(void)
{
    struct ktimespec req;
    req.tv_sec = 0;
    req.tv_nsec = 10 * 1000 * 1000;
    while (sys_nanosleep(&req, &req) == -EINTR) {
    }
}

static void log_errno_line(int fd, const char *key, long rc)
{
    struct sb l;
    sb_init(&l);
    sb_str(&l, key);
    sb_ch(&l, '=');
    sb_s64(&l, (s64)rc);
    sb_line(&l, fd);
}

static void dump_capabilities(int logfd, int consfd, int fd)
{
    int version = -1;
    struct input_id id;
    char name[256];
    char phys[256];
    char uniq[256];
    u8 evbits[32];
    u8 keybits[128];
    u8 absbits[16];
    u8 propbits[8];
    long rc;
    struct sb l;
    int i;
    int first;

    memset(&id, 0, sizeof(id));
    memset(name, 0, sizeof(name));
    memset(phys, 0, sizeof(phys));
    memset(uniq, 0, sizeof(uniq));
    memset(evbits, 0, sizeof(evbits));
    memset(keybits, 0, sizeof(keybits));
    memset(absbits, 0, sizeof(absbits));
    memset(propbits, 0, sizeof(propbits));

    sb_init(&l);
    sb_str(&l, "--- evdev capabilities ---");
    sb_line(&l, logfd);

    rc = sys_ioctl(fd, EVIOCGVERSION, &version);
    if (rc < 0) {
        log_errno_line(logfd, "ioctl_version_errno", rc);
    } else {
        sb_init(&l);
        sb_str(&l, "ioctl_version=");
        sb_u64(&l, (u64)(u32)version);
        sb_line(&l, logfd);
    }

    rc = sys_ioctl(fd, EVIOCGID, &id);
    if (rc < 0) {
        log_errno_line(logfd, "ioctl_id_errno", rc);
    } else {
        sb_init(&l);
        sb_str(&l, "input_id bustype=");
        sb_u64(&l, id.bustype);
        sb_str(&l, " vendor=");
        sb_u64(&l, id.vendor);
        sb_str(&l, " product=");
        sb_u64(&l, id.product);
        sb_str(&l, " version=");
        sb_u64(&l, id.version);
        sb_line(&l, logfd);
    }

    rc = sys_ioctl(fd, EVIOCGNAME(sizeof(name)), name);
    if (rc < 0) {
        log_errno_line(logfd, "ioctl_name_errno", rc);
        name[0] = 0;
    }
    name[sizeof(name) - 1] = 0;
    rc = sys_ioctl(fd, EVIOCGPHYS(sizeof(phys)), phys);
    if (rc < 0) {
        log_errno_line(logfd, "ioctl_phys_errno", rc);
        phys[0] = 0;
    }
    phys[sizeof(phys) - 1] = 0;
    rc = sys_ioctl(fd, EVIOCGUNIQ(sizeof(uniq)), uniq);
    if (rc < 0) {
        log_errno_line(logfd, "ioctl_uniq_errno", rc);
        uniq[0] = 0;
    }
    uniq[sizeof(uniq) - 1] = 0;

    emit_kv_str_both(logfd, consfd, "name", name[0] ? name : "unknown");
    {
        struct sb p;
        sb_init(&p);
        sb_str(&p, "phys=");
        if (phys[0])
            sb_str(&p, phys);
        else
            sb_str(&p, "none");
        sb_line(&p, logfd);
    }
    {
        struct sb p;
        sb_init(&p);
        sb_str(&p, "uniq=");
        if (uniq[0])
            sb_str(&p, uniq);
        else
            sb_str(&p, "none");
        sb_line(&p, logfd);
    }

    rc = sys_ioctl(fd, EVIOCGPROP(sizeof(propbits)), propbits);
    if (rc < 0)
        log_errno_line(logfd, "ioctl_prop_errno", rc);

    rc = sys_ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits);
    if (rc < 0)
        log_errno_line(logfd, "ioctl_evbit_errno", rc);

    rc = sys_ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits);
    if (rc < 0)
        log_errno_line(logfd, "ioctl_keybit_errno", rc);

    rc = sys_ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits);
    if (rc < 0)
        log_errno_line(logfd, "ioctl_absbit_errno", rc);

    sb_init(&l);
    sb_str(&l, "ev_bits_hex=");
    sb_hex_bits(&l, evbits, sizeof(evbits));
    sb_line(&l, logfd);

    sb_init(&l);
    sb_str(&l, "key_bits_hex=");
    sb_hex_bits(&l, keybits, sizeof(keybits));
    sb_line(&l, logfd);

    sb_init(&l);
    sb_str(&l, "abs_bits_hex=");
    sb_hex_bits(&l, absbits, sizeof(absbits));
    sb_line(&l, logfd);

    sb_init(&l);
    sb_str(&l, "prop_bits_hex=");
    sb_hex_bits(&l, propbits, sizeof(propbits));
    sb_line(&l, logfd);

    sb_init(&l);
    sb_str(&l, "ev_types=");
    first = 1;
    for (i = 0; i < 32; i++) {
        if (!bit_test(evbits, (unsigned int)i))
            continue;
        if (!first)
            sb_ch(&l, ',');
        first = 0;
        sb_ev_type(&l, (u16)i);
    }
    sb_line(&l, logfd);
    sb_init(&l);
    sb_str(&l, "ev_types=");
    first = 1;
    for (i = 0; i < 32; i++) {
        if (!bit_test(evbits, (unsigned int)i))
            continue;
        if (!first)
            sb_ch(&l, ',');
        first = 0;
        sb_ev_type(&l, (u16)i);
    }
    sb_line(&l, consfd);

    sb_init(&l);
    sb_str(&l, "properties=");
    first = 1;
    for (i = 0; i < (int)(sizeof(propbits) * 8); i++) {
        const char *pn;
        if (!bit_test(propbits, (unsigned int)i))
            continue;
        if (!first)
            sb_ch(&l, ',');
        first = 0;
        pn = prop_name((u16)i);
        if (pn)
            sb_str(&l, pn);
        else {
            sb_str(&l, "PROP_");
            sb_u64(&l, (u64)i);
        }
    }
    sb_line(&l, logfd);

    sb_init(&l);
    sb_str(&l, "key_bits=");
    first = 1;
    for (i = 0; i < (int)(sizeof(keybits) * 8); i++) {
        if (!bit_test(keybits, (unsigned int)i))
            continue;
        if (!first)
            sb_ch(&l, ',');
        first = 0;
        sb_key_code(&l, (u16)i);
    }
    sb_line(&l, logfd);

    emit_kv_str_both(logfd, consfd, "btn_touch_capable",
                     bit_test(keybits, BTN_TOUCH) ? "yes" : "no");

    sb_init(&l);
    sb_str(&l, "abs_supported=");
    first = 1;
    for (i = 0; i < (int)(sizeof(absbits) * 8); i++) {
        if (!bit_test(absbits, (unsigned int)i))
            continue;
        if (!first)
            sb_ch(&l, ',');
        first = 0;
        sb_abs_code(&l, (u16)i);
    }
    sb_line(&l, logfd);
    {
        struct sb c;
        sb_init(&c);
        sb_str(&c, "abs_supported=");
        first = 1;
        for (i = 0; i < (int)(sizeof(absbits) * 8); i++) {
            if (!bit_test(absbits, (unsigned int)i))
                continue;
            if (!first)
                sb_ch(&c, ',');
            first = 0;
            sb_abs_code(&c, (u16)i);
        }
        sb_line(&c, consfd);
    }

    for (i = 0; i < (int)(sizeof(absbits) * 8); i++) {
        struct input_absinfo ai;
        if (!bit_test(absbits, (unsigned int)i))
            continue;
        if (i > 0x3f)
            continue;
        memset(&ai, 0, sizeof(ai));
        sb_init(&l);
        sb_str(&l, "abs[");
        sb_abs_code(&l, (u16)i);
        sb_str(&l, "] ");
        rc = sys_ioctl(fd, EVIOCGABS(i), &ai);
        if (rc < 0) {
            sb_str(&l, "errno=");
            sb_s64(&l, (s64)rc);
        } else {
            sb_str(&l, "value=");
            sb_s64(&l, ai.value);
            sb_str(&l, " min=");
            sb_s64(&l, ai.minimum);
            sb_str(&l, " max=");
            sb_s64(&l, ai.maximum);
            sb_str(&l, " fuzz=");
            sb_s64(&l, ai.fuzz);
            sb_str(&l, " flat=");
            sb_s64(&l, ai.flat);
            sb_str(&l, " res=");
            sb_s64(&l, ai.resolution);
        }
        sb_line(&l, logfd);
    }
}

struct stats {
    u64 total;
    u64 ev_syn;
    u64 syn_report;
    u64 ev_key;
    u64 ev_abs;
    u64 ev_rel;
    u64 ev_msc;
    u64 other;
    u64 btn_touch_down;
    u64 btn_touch_up;
    u64 mt_x_count;
    u64 mt_y_count;
    u64 abs_x_count;
    u64 abs_y_count;
    u64 mt_slot_count;
    u64 mt_tracking_count;
    u64 mt_pressure_count;
    u64 mt_major_count;
    u64 pressure_count;
    int have_btn_touch;
    s32 last_btn_touch;
    int have_mt_x;
    s32 last_mt_x;
    int have_mt_y;
    s32 last_mt_y;
    int have_abs_x;
    s32 last_abs_x;
    int have_abs_y;
    s32 last_abs_y;
};

static void stats_init(struct stats *st)
{
    memset(st, 0, sizeof(*st));
    st->last_btn_touch = -1;
}

static void format_event_line(struct sb *l, const struct input_event *ev, u64 elapsed_us)
{
    sb_timestamp(l, elapsed_us);
    sb_ch(l, ' ');
    sb_ev_type(l, ev->type);
    sb_ch(l, ' ');

    if (ev->type == EV_SYN) {
        const char *n = syn_name(ev->code);
        if (n)
            sb_str(l, n);
        else {
            sb_str(l, "SYN_");
            sb_u64(l, ev->code);
        }
    } else if (ev->type == EV_KEY) {
        sb_key_code(l, ev->code);
    } else if (ev->type == EV_ABS) {
        sb_abs_code(l, ev->code);
    } else if (ev->type == EV_MSC) {
        const char *n = msc_name(ev->code);
        if (n)
            sb_str(l, n);
        else {
            sb_str(l, "MSC_");
            sb_u64(l, ev->code);
        }
    } else {
        sb_str(l, "code=");
        sb_u64(l, ev->code);
    }

    sb_str(l, " value=");
    sb_s64(l, (s64)ev->value);
}

static void handle_event(int logfd, const struct input_event *ev, u64 elapsed_us, struct stats *st)
{
    struct sb l;
    st->total++;

    switch (ev->type) {
    case EV_SYN:
        st->ev_syn++;
        if (ev->code == SYN_REPORT)
            st->syn_report++;
        break;
    case EV_KEY:
        st->ev_key++;
        if (ev->code == BTN_TOUCH) {
            st->have_btn_touch = 1;
            st->last_btn_touch = ev->value;
            if (ev->value)
                st->btn_touch_down++;
            else
                st->btn_touch_up++;
        }
        break;
    case EV_ABS:
        st->ev_abs++;
        if (ev->code == 0x35) { /* ABS_MT_POSITION_X */
            st->mt_x_count++;
            st->have_mt_x = 1;
            st->last_mt_x = ev->value;
        } else if (ev->code == 0x36) { /* ABS_MT_POSITION_Y */
            st->mt_y_count++;
            st->have_mt_y = 1;
            st->last_mt_y = ev->value;
        } else if (ev->code == ABS_X) {
            st->abs_x_count++;
            st->have_abs_x = 1;
            st->last_abs_x = ev->value;
        } else if (ev->code == ABS_Y) {
            st->abs_y_count++;
            st->have_abs_y = 1;
            st->last_abs_y = ev->value;
        } else if (ev->code == 0x2f) { /* ABS_MT_SLOT */
            st->mt_slot_count++;
        } else if (ev->code == 0x39) { /* ABS_MT_TRACKING_ID */
            st->mt_tracking_count++;
        } else if (ev->code == 0x3a) { /* ABS_MT_PRESSURE */
            st->mt_pressure_count++;
        } else if (ev->code == 0x30) { /* ABS_MT_TOUCH_MAJOR */
            st->mt_major_count++;
        } else if (ev->code == ABS_PRESSURE) {
            st->pressure_count++;
        }
        break;
    case EV_REL:
        st->ev_rel++;
        break;
    case EV_MSC:
        st->ev_msc++;
        break;
    default:
        st->other++;
        break;
    }

    if (st->total <= 50000) {
        sb_init(&l);
        format_event_line(&l, ev, elapsed_us);
        sb_line(&l, logfd);
    } else if (st->total == 50001) {
        sb_init(&l);
        sb_str(&l, "event_log_truncated_at=50000");
        sb_line(&l, logfd);
    }
}

static void emit_summary(int logfd, int consfd, const char *dev, u64 duration_s,
                         struct stats *st, int read_err, u64 actual_us)
{
    int touch_activity;
    const char *result;
    struct sb l;

    touch_activity = (st->btn_touch_down > 0 || st->mt_x_count > 0 ||
                      st->mt_y_count > 0 || st->abs_x_count > 0 ||
                      st->abs_y_count > 0);
    if (touch_activity)
        result = "touch-events-detected";
    else if (st->total > 0)
        result = "non-touch-events-only";
    else
        result = "no-events";

    sb_init(&l);
    sb_str(&l, "=== SPES TOUCH TEST SUMMARY ===");
    sb_line_both(&l, logfd, consfd);

    emit_kv_str_both(logfd, consfd, "summary_event_device", dev);
    emit_kv_u64_both(logfd, consfd, "summary_duration_s", duration_s);
    emit_kv_u64_both(logfd, consfd, "summary_actual_ms", actual_us / 1000ULL);
    emit_kv_u64_both(logfd, consfd, "total_events", st->total);
    emit_kv_u64_both(logfd, consfd, "ev_syn", st->ev_syn);
    emit_kv_u64_both(logfd, consfd, "syn_report", st->syn_report);
    emit_kv_u64_both(logfd, consfd, "ev_key", st->ev_key);
    emit_kv_u64_both(logfd, consfd, "ev_abs", st->ev_abs);
    emit_kv_u64_both(logfd, consfd, "ev_rel", st->ev_rel);
    emit_kv_u64_both(logfd, consfd, "ev_msc", st->ev_msc);
    emit_kv_u64_both(logfd, consfd, "other_events", st->other);
    emit_kv_u64_both(logfd, consfd, "btn_touch_down", st->btn_touch_down);
    emit_kv_u64_both(logfd, consfd, "btn_touch_up", st->btn_touch_up);
    emit_kv_u64_both(logfd, consfd, "abs_mt_position_x", st->mt_x_count);
    emit_kv_u64_both(logfd, consfd, "abs_mt_position_y", st->mt_y_count);
    emit_kv_u64_both(logfd, consfd, "abs_x", st->abs_x_count);
    emit_kv_u64_both(logfd, consfd, "abs_y", st->abs_y_count);
    emit_kv_u64_both(logfd, consfd, "abs_mt_slot", st->mt_slot_count);
    emit_kv_u64_both(logfd, consfd, "abs_mt_tracking_id", st->mt_tracking_count);
    emit_kv_u64_both(logfd, consfd, "abs_mt_pressure", st->mt_pressure_count);
    emit_kv_u64_both(logfd, consfd, "abs_mt_touch_major", st->mt_major_count);
    emit_kv_u64_both(logfd, consfd, "abs_pressure", st->pressure_count);

    sb_init(&l);
    sb_str(&l, "last_btn_touch=");
    if (st->have_btn_touch)
        sb_s64(&l, (s64)st->last_btn_touch);
    else
        sb_str(&l, "none");
    sb_line_both(&l, logfd, consfd);

    sb_init(&l);
    sb_str(&l, "last_abs_mt_x=");
    if (st->have_mt_x)
        sb_s64(&l, (s64)st->last_mt_x);
    else
        sb_str(&l, "none");
    sb_line_both(&l, logfd, consfd);

    sb_init(&l);
    sb_str(&l, "last_abs_mt_y=");
    if (st->have_mt_y)
        sb_s64(&l, (s64)st->last_mt_y);
    else
        sb_str(&l, "none");
    sb_line_both(&l, logfd, consfd);

    sb_init(&l);
    sb_str(&l, "last_abs_x=");
    if (st->have_abs_x)
        sb_s64(&l, (s64)st->last_abs_x);
    else
        sb_str(&l, "none");
    sb_line_both(&l, logfd, consfd);

    sb_init(&l);
    sb_str(&l, "last_abs_y=");
    if (st->have_abs_y)
        sb_s64(&l, (s64)st->last_abs_y);
    else
        sb_str(&l, "none");
    sb_line_both(&l, logfd, consfd);

    if (read_err)
        emit_kv_s64_both(logfd, consfd, "read_error_errno", (s64)read_err);
    else
        emit_kv_str_both(logfd, consfd, "read_result", "ok");

    emit_kv_str_both(logfd, consfd, "touch_activity", touch_activity ? "YES" : "NO");
    emit_kv_str_both(logfd, consfd, "result", result);
}

static int capture_events(int logfd, int consfd, int fd, u64 duration_s, const char *dev)
{
    struct stats st;
    u8 buf[4096];
    usize have = 0;
    u64 start = mono_us();
    u64 last_beat = 0;
    u64 duration_us = duration_s * 1000000ULL;
    int read_err = 0;

    stats_init(&st);

    for (;;) {
        u64 now = mono_us();
        u64 elapsed = (now >= start) ? (now - start) : 0;

        for (;;) {
            long r;
            if (sizeof(buf) - have < sizeof(struct input_event)) {
                if (have >= sizeof(struct input_event)) {
                    usize keep = have % sizeof(struct input_event);
                    memmove(buf, buf + (have - keep), keep);
                    have = keep;
                } else {
                    have = 0;
                }
            }
            r = sys_read(fd, buf + have, sizeof(buf) - have);
            if (r > 0) {
                usize off = 0;
                have += (usize)r;
                while (have - off >= sizeof(struct input_event)) {
                    struct input_event ev;
                    memcpy(&ev, buf + off, sizeof(ev));
                    off += sizeof(ev);
                    handle_event(logfd, &ev, elapsed, &st);
                }
                if (off) {
                    memmove(buf, buf + off, have - off);
                    have -= off;
                }
            } else if (r == -EINTR) {
                continue;
            } else if (r == -EAGAIN) {
                break;
            } else if (r == 0) {
                break;
            } else {
                read_err = (int)(-r);
                break;
            }
        }

        if (read_err)
            break;
        if (elapsed >= duration_us)
            break;

        if (elapsed >= last_beat + 5000000ULL) {
            struct sb l;
            last_beat = elapsed;
            sb_init(&l);
            sb_str(&l, "heartbeat t_s=");
            sb_u64(&l, elapsed / 1000000ULL);
            sb_str(&l, "/");
            sb_u64(&l, duration_s);
            sb_str(&l, " events=");
            sb_u64(&l, st.total);
            sb_str(&l, " abs=");
            sb_u64(&l, st.ev_abs);
            sb_str(&l, " key=");
            sb_u64(&l, st.ev_key);
            sb_str(&l, " btn_down=");
            sb_u64(&l, st.btn_touch_down);
            sb_line_both(&l, logfd, consfd);
        }

        sleep_10ms();
    }

    {
        struct sb m;
        sb_init(&m);
        sb_str(&m, "SPES U4 TOUCH CAPTURE END");
        sb_line_both(&m, logfd, consfd);
    }
    {
        u64 end = mono_us();
        u64 actual_us = (end >= start) ? (end - start) : 0;
        emit_summary(logfd, consfd, dev, duration_s, &st, read_err, actual_us);
    }
    return read_err ? 4 : 0;
}

int c_main(unsigned long *sp)
{
    u64 argc = sp[0];
    char **argv = (char **)(sp + 1);
    u64 duration_s = 0;
    const char *dev;
    const char *logpath;
    const char *conspath;
    int consfd;
    int logfd;
    int evfd;
    int rc;
    int consflags;

    if (argc < 4) {
        out_str(1, "usage: spes-touch-test <event-dev> <seconds> <log-file> [console]\n");
        return 1;
    }

    dev = argv[1];
    if (!parse_u64(argv[2], &duration_s) || duration_s == 0 || duration_s > 3600) {
        out_str(1, "spes-touch-test: invalid duration\n");
        return 1;
    }
    logpath = argv[3];
    conspath = (argc >= 5) ? argv[4] : "/dev/console";

    logfd = sys_openat(AT_FDCWD, logpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (logfd < 0) {
        out_str(1, "spes-touch-test: cannot open log file\n");
        return 3;
    }

    consflags = O_WRONLY | O_NOCTTY | O_NONBLOCK;
    consfd = sys_openat(AT_FDCWD, conspath, consflags, 0);
    if (consfd < 0)
        consfd = -1;

    emit_kv_str_both(logfd, consfd, "touch_test", "spes-touch-test U4");
    emit_kv_str_both(logfd, consfd, "event_device", dev);
    emit_kv_u64_both(logfd, consfd, "requested_duration_s", duration_s);

    evfd = sys_openat(AT_FDCWD, dev, O_RDONLY | O_NONBLOCK | O_NOCTTY, 0);
    if (evfd < 0) {
        emit_kv_s64_both(logfd, consfd, "open_error_errno", (s64)evfd);
        emit_kv_str_both(logfd, consfd, "result", "open-failed");
        if (consfd >= 0)
            sys_close(consfd);
        sys_close(logfd);
        return 2;
    }

    dump_capabilities(logfd, consfd, evfd);

    {
        struct sb m;
        sb_init(&m);
        sb_str(&m, "SPES U4 TOUCH CAPTURE START - touch/swipe the screen now");
        sb_line_both(&m, logfd, consfd);
    }

    rc = capture_events(logfd, consfd, evfd, duration_s, dev);

    sys_close(evfd);
    if (consfd >= 0)
        sys_close(consfd);
    sys_close(logfd);
    return rc;
}
