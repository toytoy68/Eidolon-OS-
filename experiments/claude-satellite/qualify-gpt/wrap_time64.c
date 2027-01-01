/* wrap_time64.c — banc de qualification ARM des tests C de GPT (Claude, 31/12/2026).
 * Sur musl 32 bits (time64), <sys/stat.h> redirige fstat vers __fstat_time64 : le
 * --wrap=fstat des tests ne voit donc rien et le vrai fstat part sur un faux
 * descripteur. Ce fichier redirige __fstat_time64 vers le __wrap_fstat du test,
 * sans toucher au code de GPT. Utilisé seulement avec -Wl,--wrap=__fstat_time64. */
#include <sys/stat.h>
int __wrap_fstat(int fd, struct stat *s);
int __wrap___fstat_time64(int fd, struct stat *s);
int __wrap___fstat_time64(int fd, struct stat *s) { return __wrap_fstat(fd, s); }
