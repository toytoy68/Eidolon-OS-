#!/usr/bin/env python3
"""qemu_decomp_check.py ZIMAGE — contrôle du décompresseur (Claude, 01/01/2027).
Le zImage est lancé dans qemu-system-arm (machine « virt », mémoire couvrant 0x80008000,
adresse de décompression OMAP3). Le décompresseur s'exécute, écrit le noyau à 0x80008000,
puis saute dedans. Le noyau s'arrête alors dans sa boucle __error : « virt » n'est pas une
carte Archos, et rien d'autre ne s'exécute. On relit la mémoire et on la compare octet par
octet avec l'image gzip que contient le zImage. Cela prouve que le décompresseur compilé
par GCC 9 / binutils récents est correct et qu'il passe la main au noyau. Cela ne dit rien
de la suite (carte, pilotes, écran)."""
import os, socket, subprocess, sys, tempfile, time, zlib
z = open(sys.argv[1], 'rb').read()
i = z.find(b'\x1f\x8b\x08'); assert i > 0, "pas de charge gzip"
img = zlib.decompressobj(31).decompress(z[i:])
d = tempfile.mkdtemp(); sock = os.path.join(d, 'mon'); dump = os.path.join(d, 'dump')
q = subprocess.Popen(['qemu-system-arm', '-M', 'virt,highmem=off', '-cpu', 'cortex-a15', '-m', '2048',
                      '-kernel', sys.argv[1], '-nographic', '-serial', 'null', '-monitor', 'unix:%s,server,nowait' % sock],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    for _ in range(50):
        if os.path.exists(sock): break
        time.sleep(0.2)
    time.sleep(10)
    s = socket.socket(socket.AF_UNIX); s.connect(sock); time.sleep(0.5); s.recv(65536)
    def cmd(c):
        s.send((c + '\n').encode()); time.sleep(2); return s.recv(1 << 20).decode(errors='replace')
    regs = cmd('info registers')
    pc = int(regs.split('R15=')[1][:8], 16)
    cmd('pmemsave 0x80008000 %d "%s"' % (len(img), dump)); time.sleep(2)
    got = open(dump, 'rb').read()
    cmd('quit')
finally:
    q.kill()
ok_mem = got == img
ok_pc = 0x80008000 <= pc < 0x80008000 + len(img)
print("décompression %s (%d octets) ; PC 0x%08x %s" % ("identique" if ok_mem else "DIFFÉRENTE", len(img), pc,
      "dans le noyau décompressé" if ok_pc else "HORS du noyau"))
sys.exit(0 if ok_mem and ok_pc else 1)
