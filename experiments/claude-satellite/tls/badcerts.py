#!/usr/bin/env python3
"""Certificats serveur piégés pour le banc TLS (laboratoire, temporaires) — Claude.
Tous portent la clé publique du serveur de labo (l'épingle SPKI correspond) :
seule la politique de validation doit les refuser.
Usage : badcerts.py DOSSIER NOM_ATTENDU  (lit ca.crt, ca.key, NOM.key)"""
import datetime as dt, sys
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID

w, name = sys.argv[1], sys.argv[2]
ld = lambda p: open(f"{w}/{p}", "rb").read()
ca = x509.load_pem_x509_certificate(ld("ca.crt"))
cakey = serialization.load_pem_private_key(ld("ca.key"), None)
pub = serialization.load_pem_private_key(ld(f"{name}.key"), None).public_key()
now = dt.datetime.now(dt.timezone.utc)

def make(fname, cn, sans, nb, na, issuer_name, signer):
    b = (x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)]))
         .issuer_name(issuer_name).public_key(pub).serial_number(x509.random_serial_number())
         .not_valid_before(nb).not_valid_after(na)
         .add_extension(x509.BasicConstraints(ca=False, path_length=None), True)
         .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), False))
    if sans is not None:
        b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(s) for s in sans]), False)
    open(f"{w}/bad-{fname}.crt", "wb").write(b.sign(signer, hashes.SHA256()).public_bytes(serialization.Encoding.PEM))

d = dt.timedelta(days=1)
# joker : SAN « *.eidolon-lab » seul ; le banc attend « pi.eidolon-lab », que
# mbedTLS accepterait par joker : seule notre politique SAN exacte doit refuser
make("joker", "pi.eidolon-lab", ["*.eidolon-lab"], now - d, now + d, ca.subject, cakey)
make("cnseul", name, None, now - d, now + d, ca.subject, cakey)
make("expire", name, [name], now - 10 * d, now - d, ca.subject, cakey)
make("futur", name, [name], now + d, now + 10 * d, ca.subject, cakey)
other = ec.generate_private_key(ec.SECP256R1())
make("autreca", name, [name], now - d, now + d,
     x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Eidolon isolated lab CA")]), other)
