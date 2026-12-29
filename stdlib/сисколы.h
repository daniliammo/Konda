/* ─────────────────────────────────────────────────────────────────────────────
   сисколы.h — L1: единственный минимальный C-мост стандартной библиотеки Konda
   к системным вызовам ОС, которые в C выражены через variadic/макросы/непрозрачные
   структуры ABI (errno, open, fstat, lstat, readdir, sigaction, ioctl/PCI,
   finit_module, sockaddr).

   Правило: НИКАКОЙ бизнес-логики (никаких циклов обхода ФС, парсинга, склейки
   строк, fallback-цепочек). Вся логика — в чистом .конда (файл.конда, ос.конда).
   Единственное место во всей экосистеме Konda, которое читает глобал errno:
   сразу после сисколла errno преобразуется в тег перечисления ОшибкаОС.
   ────────────────────────────────────────────────────────────────────────── */
#pragma once

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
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

/* Теги ОшибкаОС (порядок обязан совпадать с перечислением ОшибкаОС в файл.конда). */
enum {
    КОНДА_ОШИБКА_НЕ_НАЙДЕНО = 0,
    КОНДА_ОШИБКА_НЕТ_ДОСТУПА,
    КОНДА_ОШИБКА_УЖЕ_СУЩЕСТВУЕТ,
    КОНДА_ОШИБКА_ЗАНЯТО,
    КОНДА_ОШИБКА_ПРЕРВАНО,
    КОНДА_ОШИБКА_ПОВТОРИТЬ_ПОЗЖЕ,
    КОНДА_ОШИБКА_НЕВЕРНЫЙ_АРГУМЕНТ,
    КОНДА_ОШИБКА_НЕТ_ПАМЯТИ,
    КОНДА_ОШИБКА_НЕТ_МЕСТА,
    КОНДА_ОШИБКА_ТОЛЬКО_ЧТЕНИЕ,
    КОНДА_ОШИБКА_ЭТО_КАТАЛОГ,
    КОНДА_ОШИБКА_НЕ_КАТАЛОГ,
    КОНДА_ОШИБКА_НЕ_ПОДДЕРЖИВАЕТСЯ,
    КОНДА_ОШИБКА_ВВОД_ВЫВОД,
    КОНДА_ОШИБКА_КАНАЛ_ЗАКРЫТ,
    КОНДА_ОШИБКА_ПРОЧАЯ
};

/* Единственная точка чтения errno: переводит платформенный код (Linux/FreeBSD)
   в единый кросс-платформенный тег ОшибкаОС. */
static inline int32_t конда_сискол_тег_ошибки(int32_t сырой_код) {
    switch (сырой_код) {
        case ENOENT: return КОНДА_ОШИБКА_НЕ_НАЙДЕНО;
        case EACCES:
        case EPERM:  return КОНДА_ОШИБКА_НЕТ_ДОСТУПА;
        case EEXIST: return КОНДА_ОШИБКА_УЖЕ_СУЩЕСТВУЕТ;
        case EBUSY:  return КОНДА_ОШИБКА_ЗАНЯТО;
        case EINTR:  return КОНДА_ОШИБКА_ПРЕРВАНО;
        case EAGAIN:
#if defined(EWOULDBLOCK) && EWOULDBLOCK != EAGAIN
        case EWOULDBLOCK:
#endif
            return КОНДА_ОШИБКА_ПОВТОРИТЬ_ПОЗЖЕ;
        case EINVAL: return КОНДА_ОШИБКА_НЕВЕРНЫЙ_АРГУМЕНТ;
        case ENOMEM: return КОНДА_ОШИБКА_НЕТ_ПАМЯТИ;
        case ENOSPC: return КОНДА_ОШИБКА_НЕТ_МЕСТА;
        case EROFS:  return КОНДА_ОШИБКА_ТОЛЬКО_ЧТЕНИЕ;
        case EISDIR: return КОНДА_ОШИБКА_ЭТО_КАТАЛОГ;
        case ENOTDIR: return КОНДА_ОШИБКА_НЕ_КАТАЛОГ;
        case ENOSYS:
#ifdef EOPNOTSUPP
        case EOPNOTSUPP:
#endif
#if defined(ENOTSUP) && (!defined(EOPNOTSUPP) || ENOTSUP != EOPNOTSUPP)
        case ENOTSUP:
#endif
            return КОНДА_ОШИБКА_НЕ_ПОДДЕРЖИВАЕТСЯ;
        case EIO:    return КОНДА_ОШИБКА_ВВОД_ВЫВОД;
        case EPIPE:
        case ECONNRESET:
            return КОНДА_ОШИБКА_КАНАЛ_ЗАКРЫТ;
        default:     return КОНДА_ОШИБКА_ПРОЧАЯ;
    }
}

static inline int32_t конда_сискол_сырой_код_ошибки(void) {
    return errno;
}

/* variadic open(2) */
static inline int32_t конда_сискол_открыть(const char *путь, int32_t флаги, int32_t режим) {
    return (int32_t)open(путь, флаги, (mode_t)режим);
}

/* struct stat: fstat(2) / lstat(2) */
static inline int64_t конда_сискол_размер_файла(int32_t фд) {
    struct stat ст;
    if (fstat(фд, &ст) < 0) return -1;
    return (int64_t)ст.st_size;
}

static inline int32_t конда_сискол_путь_существует(const char *путь) {
    struct stat ст;
    return (путь && lstat(путь, &ст) == 0) ? 1 : 0;
}

/* непрозрачный DIR* / struct dirent */
static inline int64_t конда_сискол_открыть_каталог(const char *путь) {
    if (!путь) return 0;
    return (int64_t)(uintptr_t)opendir(путь);
}

static inline int32_t конда_сискол_следующая_запись(int64_t хендл, char *буфер, int32_t макс) {
    if (хендл == 0 || !буфер || макс <= 0) return 0;
    struct dirent *запись = readdir((DIR *)(uintptr_t)хендл);
    if (!запись) return 0;
    size_t длина = strlen(запись->d_name);
    if ((int32_t)длина >= макс) длина = (size_t)(макс - 1);
    memcpy(буфер, запись->d_name, длина);
    буфер[длина] = '\0';
    return (int32_t)длина;
}

static inline void конда_сискол_закрыть_каталог(int64_t хендл) {
    if (хендл != 0) closedir((DIR *)(uintptr_t)хендл);
}

/* POSIX sigaction без SA_RESTART (прерывает блокирующие read/recv с EINTR) */
static volatile sig_atomic_t _конда_сискол_флаг_выхода = 0;

static void _конда_сискол_обработчик_выхода(int сигнал) {
    (void)сигнал;
    _конда_сискол_флаг_выхода = 1;
}

static inline int32_t конда_сискол_включить_сигнал_выхода(int32_t сигнал) {
    struct sigaction действие;
    memset(&действие, 0, sizeof(действие));
    действие.sa_handler = _конда_сискол_обработчик_выхода;
    sigemptyset(&действие.sa_mask);
    действие.sa_flags = 0;
    return sigaction(сигнал, &действие, NULL);
}

static inline int32_t конда_сискол_запрошен_выход(void) {
    return _конда_сискол_флаг_выхода ? 1 : 0;
}

#ifdef __FreeBSD__
/* FreeBSD: ioctl(PCIOCGETCONF) + Unix-сокет /var/run/devd.pipe */
static inline int32_t конда_сискол_перечислить_pci_freebsd(int32_t *буфер, int32_t макс_устройств) {
    int фд = open("/dev/pci", O_RDONLY | O_CLOEXEC);
    if (фд < 0) return -1;
    struct pci_conf массив[64];
    struct pci_conf_io запрос;
    memset(&запрос, 0, sizeof(запрос));
    запрос.match_buf_len = (u_int32_t)sizeof(массив);
    запрос.matches = массив;
    int32_t количество = 0;
    do {
        if (ioctl(фд, PCIOCGETCONF, &запрос) < 0) {
            close(фд);
            return -1;
        }
        if (запрос.status == PCI_GETCONF_LIST_CHANGED) {
            запрос.offset = 0;
            количество = 0;
            continue;
        }
        if (запрос.status == PCI_GETCONF_ERROR) break;
        for (u_int32_t i = 0; i < запрос.num_matches && количество < макс_устройств; ++i) {
            буфер[количество * 4 + 0] = (int32_t)массив[i].pc_vendor;
            буфер[количество * 4 + 1] = (int32_t)массив[i].pc_device;
            буфер[количество * 4 + 2] = (int32_t)массив[i].pc_class;
            буфер[количество * 4 + 3] = (int32_t)массив[i].pc_subclass;
            количество++;
        }
    } while (запрос.status == PCI_GETCONF_MORE_DEVS && количество < макс_устройств);
    close(фд);
    return количество;
}

static inline int32_t конда_сискол_подключить_unix_сокет(const char *путь) {
    int сокет = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (сокет < 0) return -1;
    struct sockaddr_un адрес;
    memset(&адрес, 0, sizeof(адрес));
    адрес.sun_family = AF_UNIX;
    size_t длина = strlen(путь);
    if (длина >= sizeof(адрес.sun_path)) длина = sizeof(адрес.sun_path) - 1;
    memcpy(адрес.sun_path, путь, длина);
    if (connect(сокет, (struct sockaddr *)&адрес, sizeof(адрес)) < 0) {
        close(сокет);
        return -1;
    }
    return сокет;
}
#else
/* Linux: variadic syscall(SYS_finit_module) + AF_NETLINK (NETLINK_KOBJECT_UEVENT) */
static inline int32_t конда_сискол_finit_module(int32_t фд) {
#ifdef SYS_finit_module
    return (int32_t)syscall(SYS_finit_module, фд, "", 0);
#else
    (void)фд;
    errno = ENOSYS;
    return -1;
#endif
}

static inline int32_t конда_сискол_открыть_netlink_uevent(void) {
    int сокет = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
    if (сокет < 0) return -1;
    struct sockaddr_nl адрес;
    memset(&адрес, 0, sizeof(адрес));
    адрес.nl_family = AF_NETLINK;
    адрес.nl_pid = 0;
    адрес.nl_groups = 1;
    if (bind(сокет, (struct sockaddr *)&адрес, sizeof(адрес)) < 0) {
        close(сокет);
        return -1;
    }
    return сокет;
}
#endif
