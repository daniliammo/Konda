/* ─────────────────────────────────────────────────────────────────────────────
   конда_ос.h — L1: доверенный C-шим stdlib Konda для системных вызовов ОС
   (каталоги, сигналы без SA_RESTART, модули ядра, перечисление PCI, события
   hotplug ядра). Поддерживает Linux и FreeBSD.

   Пользовательский код на Konda сюда не смотрит и .h-файлов не имеет —
   работает только с безопасными обёртками из stdlib/ос.конда.
   ────────────────────────────────────────────────────────────────────────── */
#pragma once

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __FreeBSD__
#include <sys/ioctl.h>
#include <sys/linker.h>
#include <sys/param.h>
#include <sys/pciio.h>
#include <sys/socket.h>
#include <sys/un.h>
#else
#include <linux/netlink.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#endif

#ifndef KONDA_SREZ_DEFINED
#define KONDA_SREZ_DEFINED
typedef struct { void *данные; size_t длина; } Срез;
#endif

/* Проверка доступности файла на чтение и существования пути (вкл. симлинки). */
static inline int32_t конда_ос_файл_доступен(const char *путь) {
    return (путь && access(путь, R_OK) == 0) ? 1 : 0;
}

static inline int32_t конда_ос_путь_существует(const char *путь) {
    struct stat st;
    return (путь && lstat(путь, &st) == 0) ? 1 : 0;
}

/* ─── Обход каталогов (opendir / readdir / closedir) ─────────────────────── */
static inline int64_t конда_ос_открыть_каталог(const char *путь) {
    if (!путь) return 0;
    DIR *d = opendir(путь);
    return (int64_t)(uintptr_t)d;
}

static inline int32_t конда_ос_следующая_запись(int64_t хендл, Срез буфер) {
    if (хендл == 0 || !буфер.данные || буфер.длина == 0)
        return 0;
    DIR *d = (DIR *)(uintptr_t)хендл;
    struct dirent *ent = readdir(d);
    if (!ent)
        return 0;
    size_t len = strlen(ent->d_name);
    if (len >= буфер.длина)
        len = буфер.длина - 1;
    memcpy(буфер.данные, ent->d_name, len);
    ((char *)буфер.данные)[len] = '\0';
    return (int32_t)len;
}

static inline void конда_ос_закрыть_каталог(int64_t хендл) {
    if (хендл != 0)
        closedir((DIR *)(uintptr_t)хендл);
}

/* ─── Сигналы завершения без SA_RESTART ──────────────────────────────────── */
static volatile sig_atomic_t _конда_ос_флаг_выхода = 0;

static void _конда_ос_обработчик_выхода(int sig) {
    (void)sig;
    _конда_ос_флаг_выхода = 1;
}

static inline int32_t конда_ос_включить_сигнал_выхода(int32_t sig) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = _конда_ос_обработчик_выхода;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* Без SA_RESTART: прерывает read/recv с EINTR. */
    return sigaction(sig, &sa, NULL) == 0 ? 0 : -1;
}

static inline int32_t конда_ос_запрошен_выход(void) {
    return _конда_ос_флаг_выхода ? 1 : 0;
}

/* ─── Загрузка модуля ядра (.ko) ───────────────────────────────────────────
   Возврат: 1 — загружен, 0 — уже загружен, <0 — -errno. */
static inline int32_t конда_ос_загрузить_модуль(const char *путь) {
    if (!путь || !путь[0])
        return -EINVAL;
#ifdef __FreeBSD__
    const char *base = strrchr(путь, '/');
    const char *fname = base ? base + 1 : путь;
    if (kldfind(fname) >= 0)
        return 0;
    if (kldload(путь) < 0) {
        if (errno == EEXIST)
            return 0;
        return errno > 0 ? -errno : -EINVAL;
    }
    return 1;
#else
    int fd = open(путь, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return errno > 0 ? -errno : -ENOENT;
#ifdef SYS_finit_module
    long r = syscall(SYS_finit_module, fd, "", 0);
#else
    long r = -1;
    errno = ENOSYS;
#endif
    int err = errno;
    close(fd);
    if (r == 0)
        return 1;
    if (err == EEXIST)
        return 0;
    return err > 0 ? -err : -EINVAL;
#endif
}

/* ─── Перечисление PCI-устройств ───────────────────────────────────────────
   Упаковывает в плоский буфер int32_t по 4 слова на устройство:
   [вендор, устройство, класс, подкласс]. Возвращает число устройств или <0. */
static inline int32_t конда_ос_перечислить_pci(Срез буфер_слов) {
    if (!буфер_слов.данные || буфер_слов.длина < 4)
        return 0;
    int32_t *out = (int32_t *)буфер_слов.данные;
    size_t max_devs = буфер_слов.длина / 4;
    size_t count = 0;

#ifdef __FreeBSD__
    int fd = open("/dev/pci", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;

    struct pci_conf confs[64];
    struct pci_conf_io pcio;
    memset(&pcio, 0, sizeof(pcio));
    pcio.match_buf_len = (u_int32_t)sizeof(confs);
    pcio.matches = confs;

    do {
        if (ioctl(fd, PCIOCGETCONF, &pcio) < 0) {
            close(fd);
            return -1;
        }
        if (pcio.status == PCI_GETCONF_LIST_CHANGED) {
            pcio.offset = 0;
            count = 0;
            continue;
        }
        if (pcio.status == PCI_GETCONF_ERROR)
            break;
        for (u_int32_t i = 0; i < pcio.num_matches && count < max_devs; i++) {
            out[count * 4 + 0] = (int32_t)confs[i].pc_vendor;
            out[count * 4 + 1] = (int32_t)confs[i].pc_device;
            out[count * 4 + 2] = (int32_t)confs[i].pc_class;
            out[count * 4 + 3] = (int32_t)confs[i].pc_subclass;
            count++;
        }
    } while (pcio.status == PCI_GETCONF_MORE_DEVS && count < max_devs);

    close(fd);
    return (int32_t)count;
#else
    DIR *d = opendir("/sys/bus/pci/devices");
    if (!d)
        return -1;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && count < max_devs) {
        if (ent->d_name[0] == '.')
            continue;
        char pv[320], pd[320], pc[320];
        int n1 = snprintf(pv, sizeof(pv), "/sys/bus/pci/devices/%s/vendor", ent->d_name);
        int n2 = snprintf(pd, sizeof(pd), "/sys/bus/pci/devices/%s/device", ent->d_name);
        int n3 = snprintf(pc, sizeof(pc), "/sys/bus/pci/devices/%s/class", ent->d_name);
        if (n1 < 0 || (size_t)n1 >= sizeof(pv) ||
            n2 < 0 || (size_t)n2 >= sizeof(pd) ||
            n3 < 0 || (size_t)n3 >= sizeof(pc))
            continue;
        FILE *fv = fopen(pv, "r");
        FILE *fd_f = fopen(pd, "r");
        FILE *fc = fopen(pc, "r");
        unsigned long ven = 0, dev = 0, cls = 0;
        int ok = (fv && fd_f && fc &&
                  fscanf(fv, "%lx", &ven) == 1 &&
                  fscanf(fd_f, "%lx", &dev) == 1 &&
                  fscanf(fc, "%lx", &cls) == 1);
        if (fv) fclose(fv);
        if (fd_f) fclose(fd_f);
        if (fc) fclose(fc);
        if (ok) {
            out[count * 4 + 0] = (int32_t)(ven & 0xffff);
            out[count * 4 + 1] = (int32_t)(dev & 0xffff);
            out[count * 4 + 2] = (int32_t)((cls >> 16) & 0xff);
            out[count * 4 + 3] = (int32_t)((cls >> 8) & 0xff);
            count++;
        }
    }
    closedir(d);
    return (int32_t)count;
#endif
}

/* ─── Канал hotplug-событий ядра ───────────────────────────────────────────
   FreeBSD: /dev/devctl (или /var/run/devd.pipe при EBUSY).
   Linux:   AF_NETLINK (NETLINK_KOBJECT_UEVENT, nl_groups = 1). */
static inline int32_t конда_ос_открыть_события_ядра(void) {
#ifdef __FreeBSD__
    int fd = open("/dev/devctl", O_RDONLY | O_CLOEXEC);
    if (fd >= 0)
        return fd;
    if (errno == EBUSY || errno == EACCES) {
        int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (s < 0)
            return -1;
        struct sockaddr_un sa;
        memset(&sa, 0, sizeof(sa));
        sa.sun_family = AF_UNIX;
        snprintf(sa.sun_path, sizeof(sa.sun_path), "/var/run/devd.pipe");
        if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) == 0)
            return s;
        close(s);
    }
    return -1;
#else
    int s = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
    if (s < 0)
        return -1;
    struct sockaddr_nl sa;
    memset(&sa, 0, sizeof(sa));
    sa.nl_family = AF_NETLINK;
    sa.nl_pid = 0;
    sa.nl_groups = 1;
    if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(s);
        return -1;
    }
    return s;
#endif
}

/* Блокирующее чтение события ядра. Возврат: >0 байт, 0 — EINTR, -1 — EOF/ошибка. */
static inline int32_t конда_ос_читать_событие_ядра(int32_t fd, Срез буфер) {
    if (fd < 0 || !буфер.данные || буфер.длина == 0)
        return -1;
#ifdef __FreeBSD__
    ssize_t n = read(fd, буфер.данные, буфер.длина);
#else
    ssize_t n = recv(fd, буфер.данные, буфер.длина, 0);
#endif
    if (n < 0) {
        if (errno == EINTR)
            return 0;
        return -1;
    }
    if (n == 0)
        return -1;
    return (int32_t)n;
}

static inline void конда_ос_закрыть_события_ядра(int32_t fd) {
    if (fd >= 0)
        close(fd);
}
