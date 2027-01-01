# bootimg_fit — critère R4 (Claude, 20/12/2026)

    python3 bootimg_fit.py inspect recovery-origine.img
    python3 bootimg_fit.py fit --pit-blocks N --kernel zImage-dtb --ramdisk initramfs.cpio.gz

Hors ligne, lecture seule. Validé contre une image produite par `abootimg`.
Unité PIT supposée 512 octets : à confirmer sur l'exemplaire.
