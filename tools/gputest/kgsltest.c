/*
 * kgsltest: exercise the kernel side of the Adreno 430 (KGSL) without
 * Android userspace.  Built static, it runs as the initramfs's init
 * (rdinit=/kgsltest): it mounts proc/sys, makes the device nodes, opens
 * /dev/kgsl-3d0 (KGSL loads the CP microcode from /lib/firmware and starts
 * the GPU), queries the device, creates a context, submits indirect
 * buffers from a per-process GPU address space and waits for their
 * timestamps.  Then it runs /gltest if there is one, else powers off.
 *
 * Build: aarch64-linux-gnu-gcc -static -O2 -o kgsltest kgsltest.c
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#define __user
#include "msm_kgsl.h"

#define CP_TYPE3(op, cnt) (0xc0000000u | (((cnt) - 1) << 16) | ((op) << 8))
#define CP_TYPE0(reg, cnt) ((((cnt) - 1) << 16) | ((reg) & 0x7fff))
#define CP_NOP              0x10
#define CP_MEM_WRITE        0x3d
#define CP_REG_TO_MEM       0x3e
#define CP_EVENT_WRITE      0x46
#define CP_INDIRECT_BUFFER  0x3f
#define CP_SCRATCH_REG4     0x057c

static int fails;

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void check(int ok, const char *what)
{
    printf("kgsltest: %s: %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) {
        fails++;
    }
}

static void system_cat(const char *path, const char *match)
{
    char line[512];
    FILE *f = fopen(path, "r");

    while (f && fgets(line, sizeof(line), f)) {
        if (!match || strstr(line, match)) {
            fputs(line, stdout);
        }
    }
    if (f) {
        fclose(f);
    }
}

static void mknod_from_sys(const char *sys, const char *dev)
{
    char buf[32];
    int fd = open(sys, O_RDONLY), maj, min;
    ssize_t n;

    if (fd < 0) {
        printf("kgsltest: no %s\n", sys);
        return;
    }
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0 || sscanf(buf, "%d:%d", &maj, &min) != 2) {
        return;
    }
    mknod(dev, S_IFCHR | 0666, makedev(maj, min));
}

static void setup(void)
{
    mkdir("/proc", 0755);
    mkdir("/sys", 0755);
    mkdir("/dev", 0755);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("tmpfs", "/dev", "tmpfs", 0, "mode=0755");
    mknod("/dev/console", S_IFCHR | 0600, makedev(5, 1));
    mknod("/dev/null", S_IFCHR | 0666, makedev(1, 3));
    mknod("/dev/zero", S_IFCHR | 0666, makedev(1, 5));
    mknod("/dev/urandom", S_IFCHR | 0666, makedev(1, 9));
    mknod_from_sys("/sys/class/kgsl/kgsl-3d0/dev", "/dev/kgsl-3d0");
    mknod_from_sys("/sys/class/kgsl/kgsl/dev", "/dev/kgsl");
    mknod_from_sys("/sys/class/misc/ion/dev", "/dev/ion");
    mknod_from_sys("/sys/class/graphics/fb0/dev", "/dev/graphics/fb0");
}

typedef struct {
    unsigned id;
    uint32_t gpuaddr;
    uint32_t *cpu;
    size_t size;
} Buf;

static int gpu_alloc(int fd, Buf *b, size_t size, unsigned flags)
{
    struct kgsl_gpumem_alloc_id a = {
        .size = size, .flags = flags | KGSL_MEMFLAGS_USE_CPU_MAP,
    };
    struct kgsl_gpumem_get_info gi = { 0 };

    if (ioctl(fd, IOCTL_KGSL_GPUMEM_ALLOC_ID, &a)) {
        printf("kgsltest: GPUMEM_ALLOC_ID: %s\n", strerror(errno));
        return -1;
    }
    b->id = a.id;
    b->gpuaddr = a.gpuaddr;
    b->size = a.mmapsize;
    b->cpu = mmap(NULL, a.mmapsize, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                  (off_t)a.id << 12);
    if (b->cpu == MAP_FAILED) {
        printf("kgsltest: mmap: %s\n", strerror(errno));
        return -1;
    }
    gi.id = a.id;
    if (ioctl(fd, IOCTL_KGSL_GPUMEM_GET_INFO, &gi) == 0 && gi.gpuaddr) {
        b->gpuaddr = gi.gpuaddr;
    }
    return 0;
}

static int submit(int fd, unsigned ctx, uint32_t ib, unsigned dwords,
                  unsigned *ts)
{
    struct kgsl_ibdesc d = { .gpuaddr = ib, .sizedwords = dwords };
    struct kgsl_ringbuffer_issueibcmds c = {
        .drawctxt_id = ctx, .ibdesc_addr = (unsigned long)&d, .numibs = 1,
    };

    if (ioctl(fd, IOCTL_KGSL_RINGBUFFER_ISSUEIBCMDS, &c)) {
        printf("kgsltest: ISSUEIBCMDS: %s\n", strerror(errno));
        return -1;
    }
    *ts = c.timestamp;
    return 0;
}

static int wait_ts(int fd, unsigned ctx, unsigned ts, unsigned ms)
{
    struct kgsl_device_waittimestamp_ctxtid w = {
        .context_id = ctx, .timestamp = ts, .timeout = ms,
    };

    if (ioctl(fd, IOCTL_KGSL_DEVICE_WAITTIMESTAMP_CTXTID, &w)) {
        printf("kgsltest: WAITTIMESTAMP ts %u: %s\n", ts, strerror(errno));
        return -1;
    }
    return 0;
}

static void kgsl_tests(void)
{
    struct kgsl_devinfo info = { 0 };
    struct kgsl_device_getproperty prop = {
        .type = KGSL_PROP_DEVICE_INFO, .value = &info,
        .sizebytes = sizeof(info),
    };
    struct kgsl_drawctxt_create cc = {
        .flags = KGSL_CONTEXT_PREAMBLE | KGSL_CONTEXT_NO_GMEM_ALLOC |
                 KGSL_CONTEXT_PER_CONTEXT_TS,
    };
    Buf cmd, data, ib2;
    unsigned ts, n;
    uint32_t *c;
    double t0;
    int fd;

    t0 = now();
    fd = open("/dev/kgsl-3d0", O_RDWR);
    if (fd < 0) {
        printf("kgsltest: open /dev/kgsl-3d0: %s\n", strerror(errno));
        system_cat("/proc/interrupts", "kgsl");
        fails++;
        return;
    }
    printf("kgsltest: opened kgsl-3d0 in %.3f s (GPU started)\n",
           now() - t0);
    check(ioctl(fd, IOCTL_KGSL_DEVICE_GETPROPERTY, &prop) == 0,
          "DEVICE_INFO");
    printf("kgsltest: device %u chip id 0x%08x gpu id %u mmu %u gmem "
           "0x%lx+0x%zx\n", info.device_id, info.chip_id, info.gpu_id,
           info.mmu_enabled, info.gmem_gpubaseaddr, info.gmem_sizebytes);
    check(info.chip_id == 0x04030002, "chip id 0x04030002");
    check(ioctl(fd, IOCTL_KGSL_DRAWCTXT_CREATE, &cc) == 0, "DRAWCTXT_CREATE");
    printf("kgsltest: context %u\n", cc.drawctxt_id);
    {
        static const unsigned fl[] = {
            0, KGSL_CACHEMODE_WRITEBACK << KGSL_CACHEMODE_SHIFT,
            KGSL_MEMFLAGS_USE_CPU_MAP, KGSL_MEMFLAGS_GPUREADONLY,
        };
        for (unsigned i = 0; i < 4; i++) {
            struct kgsl_gpumem_alloc_id a = { .size = 4096, .flags = fl[i] };
            int r = ioctl(fd, IOCTL_KGSL_GPUMEM_ALLOC_ID, &a);
            printf("kgsltest: alloc flags %08x: %d %s gpuaddr %lx\n", fl[i],
                   r, r ? strerror(errno) : "", a.gpuaddr);
        }
    }
    if (gpu_alloc(fd, &cmd, 4096, 0) || gpu_alloc(fd, &data, 4096, 0) ||
        gpu_alloc(fd, &ib2, 4096, 0)) {
        fails++;
        return;
    }
    printf("kgsltest: buffers at gpu 0x%08x 0x%08x 0x%08x\n", cmd.gpuaddr,
           data.gpuaddr, ib2.gpuaddr);
    memset(data.cpu, 0, 4096);

    /* 1: CP_MEM_WRITE from an IB in this process's address space */
    c = cmd.cpu;
    *c++ = CP_TYPE3(CP_MEM_WRITE, 3);
    *c++ = data.gpuaddr;
    *c++ = 0xc0ffee01;
    *c++ = 0xc0ffee02;
    /* 2: a register through the CP: scratch reg -> memory */
    *c++ = CP_TYPE0(CP_SCRATCH_REG4, 1);
    *c++ = 0x5ca7c400;
    *c++ = CP_TYPE3(CP_REG_TO_MEM, 2);
    *c++ = CP_SCRATCH_REG4;
    *c++ = data.gpuaddr + 8;
    /* 3: an IB2 */
    *c++ = CP_TYPE3(CP_INDIRECT_BUFFER, 2);
    *c++ = ib2.gpuaddr;
    *c++ = 4;
    *c++ = CP_TYPE3(CP_NOP, 1);
    *c++ = 0;
    ib2.cpu[0] = CP_TYPE3(CP_MEM_WRITE, 2);
    ib2.cpu[1] = data.gpuaddr + 12;
    ib2.cpu[2] = 0x1b2b2b2b;
    ib2.cpu[3] = 0x80000000;    /* type 2 */
    __sync_synchronize();
    if (!submit(fd, cc.drawctxt_id, cmd.gpuaddr, c - cmd.cpu, &ts)) {
        printf("kgsltest: submitted, timestamp %u\n", ts);
        check(wait_ts(fd, cc.drawctxt_id, ts, 2000) == 0, "wait timestamp");
        printf("kgsltest: data %08x %08x %08x %08x\n", data.cpu[0],
               data.cpu[1], data.cpu[2], data.cpu[3]);
        check(data.cpu[0] == 0xc0ffee01 && data.cpu[1] == 0xc0ffee02,
              "CP_MEM_WRITE through the SMMU");
        check(data.cpu[2] == 0x5ca7c400, "type 0 + CP_REG_TO_MEM");
        check(data.cpu[3] == 0x1b2b2b2b, "IB2");
    } else {
        fails++;
    }

    /* throughput: many small submissions */
    t0 = now();
    for (n = 0; n < 2000; n++) {
        cmd.cpu[2] = n;
        if (submit(fd, cc.drawctxt_id, cmd.gpuaddr, 4, &ts)) {
            fails++;
            break;
        }
        if ((n & 63) == 63 && wait_ts(fd, cc.drawctxt_id, ts, 2000)) {
            fails++;
            break;
        }
    }
    wait_ts(fd, cc.drawctxt_id, ts, 2000);
    printf("kgsltest: %u submissions in %.3f s\n", n, now() - t0);
    check(data.cpu[0] == n - 1, "last submission ran");
    close(fd);
}

int main(int argc, char **argv)
{
    setup();
    printf("kgsltest: start\n");
    kgsl_tests();
    printf("kgsltest: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    if (access("/debug", F_OK) == 0) {
        int k = open("/proc/sys/kernel/kptr_restrict", O_WRONLY);
        if (k >= 0) {
            write(k, "0\n", 2);
            close(k);
        }
        system_cat("/proc/kallsyms", "msm_iommu_tex_class");
        system_cat("/proc/kallsyms", " msm_iommu_map_range");
        sleep(600);
    }
    if (access("/gltest", X_OK) == 0) {
        pid_t pid = fork();
        if (pid == 0) {
            execl("/gltest", "/gltest", NULL);
            _exit(127);
        }
        waitpid(pid, NULL, 0);
    }
    sync();
    sleep(1);
    reboot(RB_POWER_OFF);
    for (;;) {
        pause();
    }
}
