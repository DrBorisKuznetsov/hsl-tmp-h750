/*
 * Заглушки системных вызовов newlib для работы без ОС.
 * Файлов и консоли нет: printf в программе не используется, вывод идёт через out().
 * Без этих заглушек компоновщик GCC выдаёт предупреждения «_write is not implemented».
 */
#include <errno.h>
#include <sys/stat.h>

int _close(int fd)                      { (void)fd; errno = EBADF; return -1; }
int _fstat(int fd, struct stat *st)     { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _getpid(void)                       { return 1; }
int _isatty(int fd)                     { (void)fd; return 1; }
int _kill(int pid, int sig)             { (void)pid; (void)sig; errno = EINVAL; return -1; }
int _lseek(int fd, int ptr, int dir)    { (void)fd; (void)ptr; (void)dir; return 0; }
int _read(int fd, char *buf, int len)   { (void)fd; (void)buf; (void)len; return 0; }
int _write(int fd, char *buf, int len)  { (void)fd; (void)buf; return len; }
