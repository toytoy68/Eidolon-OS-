#!/usr/bin/env python3
"""Lance une commande avec getrandom(2) → ENOSYS (filtre seccomp), pour simuler
un noyau < 3.17 (tablettes) — banc Claude. x86-64 hôte uniquement (qemu-user
transmet le getrandom invité à l'hôte). Usage : enosys_getrandom.py CMD ARGS…"""
import ctypes, os, platform, struct, sys
assert platform.machine() == "x86_64"
NR_GETRANDOM, AUDIT_X86_64 = 318, 0xC000003E
ENOSYS = 38
LD_W_ABS, JEQ_K, RET_K = 0x20, 0x15, 0x06
ALLOW, ERRNO, KILL = 0x7FFF0000, 0x00050000, 0x00000000
f = lambda c, jt, jf, k: struct.pack("HBBI", c, jt, jf, k)
prog = b"".join([
    f(LD_W_ABS, 0, 0, 4), f(JEQ_K, 1, 0, AUDIT_X86_64), f(RET_K, 0, 0, KILL),
    f(LD_W_ABS, 0, 0, 0), f(JEQ_K, 0, 1, NR_GETRANDOM), f(RET_K, 0, 0, ERRNO | ENOSYS),
    f(RET_K, 0, 0, ALLOW)])
buf = ctypes.create_string_buffer(prog)
class Fprog(ctypes.Structure):
    _fields_ = [("len", ctypes.c_ushort), ("filter", ctypes.c_void_p)]
fp = Fprog(len(prog) // 8, ctypes.addressof(buf))
libc = ctypes.CDLL(None, use_errno=True)
PR_SET_NO_NEW_PRIVS, PR_SET_SECCOMP, SECCOMP_MODE_FILTER = 38, 22, 2
if libc.prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) or libc.prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, ctypes.byref(fp), 0, 0):
    sys.exit("seccomp indisponible : " + os.strerror(ctypes.get_errno()))
os.execvp(sys.argv[1], sys.argv[1:])
