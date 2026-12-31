#!/usr/bin/env python3
"""fixups.py ARBRE — adapte le noyau GPL Archos Gen8 2.6.29 (archos-sa/archos-gpl-gen8-kernel
@ 4955aac8) à GCC 9 et binutils récents, sans changer le comportement (Claude, 31/12/2026).
Chaque correction échoue bruyamment si le texte attendu n'est pas trouvé."""
import os, re, sys
T = sys.argv[1]
def rd(p): return open(os.path.join(T, p)).read()
def wr(p, s): open(os.path.join(T, p), 'w').write(s)
def rep(p, a, b, n=1):
    s = rd(p); assert s.count(a) == n, (p, a[:60], s.count(a)); wr(p, s.replace(a, b))

# 1. GCC 9 : en-tête de compilateur (repris de compiler-gcc4.h, sans gardes de version mineure)
wr('include/linux/compiler-gcc9.h', '''#ifndef __LINUX_COMPILER_H
#error "Please don't include <linux/compiler-gcc9.h> directly, include <linux/compiler.h> instead."
#endif
/* Eidolon : construction du noyau Archos 2.6.29 avec GCC 9 (reprise de compiler-gcc4.h). */
#define __used			__attribute__((__used__))
#define __must_check 		__attribute__((warn_unused_result))
#define __compiler_offsetof(a,b) __builtin_offsetof(a,b)
#define __always_inline		inline __attribute__((always_inline))
#define uninitialized_var(x) x = x
#define __cold			__attribute__((__cold__))
''')

# 2. binutils récents : « .section X, #alloc, #execinstr » → drapeaux entre guillemets
n = 0
for root, _, files in os.walk(os.path.join(T, 'arch/arm')):
    for f in files:
        if not f.endswith(('.S', '.h')): continue
        p = os.path.join(root, f); s = open(p).read()
        s2 = re.sub(r',\s*#alloc,\s*#execinstr', ', "ax"', s)
        s2 = re.sub(r',\s*#alloc,\s*#write', ', "aw"', s2)
        s2 = re.sub(r',\s*#alloc[ \t]*$', ', "a"', s2, flags=re.M)
        if s2 != s: open(p, 'w').write(s2); n += 1
assert n >= 20, n

# 3. get_user/put_user : GCC ≥ 4.5 peut ne pas honorer « register … asm("r2") = (x) » quand x
#    est une expression (le garde-fou __asmeq de l'arbre le détecte : « .err encountered »).
#    Même correction que l'amont : évaluer p et x dans des temporaires d'abord.
rep('arch/arm/include/asm/uaccess.h',
'''		register const typeof(*(p)) __r2 asm("r2") = (x);	\\
		register const typeof(*(p)) __user *__p asm("r0") = (p);\\
		register int __e asm("r0");				\\''',
'''		const typeof(*(p)) __user *__tmp_p = (p);		\\
		typeof(*(p)) __tmp_x = (x);				\\
		register typeof(*(p)) __r2 asm("r2") = __tmp_x;	\\
		register const typeof(*(p)) __user *__p asm("r0") = __tmp_p;\\
		register int __e asm("r0");				\\''')
rep('arch/arm/include/asm/uaccess.h',
'''		register const typeof(*(p)) __user *__p asm("r0") = (p);\\
		register unsigned long __r2 asm("r2");			\\''',
'''		const typeof(*(p)) __user *__tmp_p = (p);		\\
		register const typeof(*(p)) __user *__p asm("r0") = __tmp_p;\\
		register unsigned long __r2 asm("r2");			\\''')

# 4. Perl récent : defined(@tableau) interdit
rep('kernel/timeconst.pl', 'if (!defined(@val)) {', 'if (!@val) {')

# 5. Reproductibilité : heure, utilisateur et machine de compilation fournis par l'appelant
rep('scripts/mkcompile_h', 'echo \\#define LINUX_COMPILE_TIME \\"`date +%T`\\"', 'echo \\#define LINUX_COMPILE_TIME \\"${KBUILD_BUILD_TIME:-`date +%T`}\\"')
rep('scripts/mkcompile_h', 'echo \\#define LINUX_COMPILE_BY \\"`whoami`\\"', 'echo \\#define LINUX_COMPILE_BY \\"${KBUILD_BUILD_USER:-`whoami`}\\"')
rep('scripts/mkcompile_h', 'echo \\#define LINUX_COMPILE_HOST \\"`hostname | $UTS_TRUNCATE`\\"', 'echo \\#define LINUX_COMPILE_HOST \\"${KBUILD_BUILD_HOST:-`hostname | $UTS_TRUNCATE`}\\"')
# 6. Reproductibilité : en-tête gzip sans date (piggy.gz du décompresseur)
rep('scripts/Makefile.lib', 'cmd_gzip = gzip -f -9 < $< > $@', 'cmd_gzip = gzip -n -f -9 < $< > $@')
# 7. Reproductibilité : image RAM intégrée par défaut (vide) avec horodatages à 0
rep('usr/gen_init_cpio.c', 'time_t mtime = time(NULL);', 'time_t mtime = 0;', 3)
print("fixups : %d fichiers de sections corrigés, uaccess, timeconst, mkcompile_h, compiler-gcc9.h" % n)
