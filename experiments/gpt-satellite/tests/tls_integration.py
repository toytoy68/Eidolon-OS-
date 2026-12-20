"""Actual host TLS 1.3/mTLS C client <-> Pi-compatible Python relay.
Temporary lab CA and keys only; loopback sockets on ephemeral ports.
"""
import hashlib
import pathlib
import select
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"relay"))
import pi_relay as p

class TLSIntegration(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory(prefix="eidolon-edl1-")
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.d=pathlib.Path(cls.tmp.name)
        def run(*args,inp=None):
            return subprocess.run(["openssl",*args],cwd=cls.d,input=inp,stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True).stdout
        run("req","-x509","-newkey","ec","-pkeyopt","ec_paramgen_curve:prime256v1","-nodes","-days","2",
            "-subj","/CN=Eidolon isolated lab CA","-keyout","ca.key","-out","ca.crt",
            "-addext","basicConstraints=critical,CA:TRUE","-addext","keyUsage=critical,keyCertSign,cRLSign")
        def cert(name,usage,san=""):
            run("req","-new","-newkey","ec","-pkeyopt","ec_paramgen_curve:prime256v1","-nodes","-subj",f"/CN={name}",
                "-keyout",f"{name}.key","-out",f"{name}.csr")
            (cls.d/f"{name}.ext").write_text(f"basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage={usage}\n"+san)
            run("x509","-req","-in",f"{name}.csr","-CA","ca.crt","-CAkey","ca.key","-CAcreateserial","-days","2",
                "-extfile",f"{name}.ext","-out",f"{name}.crt")
        cert("eidolon-pi-lab","serverAuth","subjectAltName=DNS:eidolon-pi-lab\n")
        cert("tablet-lab","clientAuth")
        cert("unapproved","clientAuth")
        cls.allowed=hashlib.sha256(run("x509","-in","tablet-lab.crt","-outform","DER")).hexdigest()
        pub=run("x509","-in","eidolon-pi-lab.crt","-pubkey","-noout")
        cls.pin=hashlib.sha256(run("pkey","-pubin","-outform","DER",inp=pub)).hexdigest()
        cls.server=subprocess.Popen([sys.executable,str(ROOT/"relay/pi_relay.py"),"--port","0","--chat-lab","--visual-lab","--ca",str(cls.d/"ca.crt"),
             "--cert",str(cls.d/"eidolon-pi-lab.crt"),"--key",str(cls.d/"eidolon-pi-lab.key"),"--allow-client-sha256",cls.allowed],
             stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        cls.addClassCleanup(cls.stop_server)
        if not select.select([cls.server.stdout],[],[],5)[0]:
            raise RuntimeError("relay did not start")
        line=cls.server.stdout.readline().strip()
        if not line.startswith("EDL1 LAB TLS 127.0.0.1:"):
            raise RuntimeError("unexpected relay: "+line)
        cls.port=int(line.rsplit(":",1)[1])

    @classmethod
    def stop_server(cls):
        cls.server.terminate()
        try:cls.server.communicate(timeout=3)
        except subprocess.TimeoutExpired:
            cls.server.kill();cls.server.communicate()

    def native(self,*,pin=None,name="eidolon-pi-lab",client="tablet-lab",port=None,voice=False,watch=False,chat=False,visual=None,preview=None):
        args=[str(ROOT/"build/native-demo"),"127.0.0.1",str(self.port if port is None else port),name,
              str(self.d/"ca.crt"),str(self.d/f"{client}.crt"),str(self.d/f"{client}.key"),self.pin if pin is None else pin]
        if voice:args.append("voice")
        elif watch:args.append("watch")
        elif chat:args.append("chat")
        elif visual:args.append(visual)
        if preview:args.extend(map(str,preview))
        return subprocess.run(args,capture_output=True,text=True,timeout=15)

    def test_native_snapshot_and_clock(self):
        r=self.native()
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn("TLS authenticated",r.stdout)
        self.assertIn("snapshot solar=1440 house=350 battery=68 alerts=0 salon=215",r.stdout)
        self.assertIn("clock ",r.stdout)

    def test_native_local_voice_roundtrip(self):
        r=self.native(voice=True)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn("voice simulated begin acknowledged",r.stdout)
        self.assertIn("voice simulated end acknowledged",r.stdout)

    def test_periodic_snapshot_and_heartbeat(self):
        r=self.native(watch=True)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertGreaterEqual(r.stdout.count("snapshot "),2)
        self.assertIn("pong",r.stdout)

    def test_native_chat_and_visual(self):
        r=self.native(chat=True)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn("chat: Mode laboratoire",r.stdout)
        self.assertIn("visual: 1440 350",r.stdout)
        self.assertNotIn("voice simulated",r.stdout)

    def test_native_image_and_fullscreen(self):
        path=self.d/"received-image.ppm"
        r=self.native(visual="image",preview=(800,path,"full"))
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn("image: 160x100 16000 pixels CRC 5762e5eb",r.stdout)
        self.assertTrue(path.read_bytes().startswith(b"P6\n800 480\n255\n"))
        self.assertEqual(len(path.read_bytes()),len(b"P6\n800 480\n255\n")+800*480*3)

    def test_native_raw_image(self):
        import visual_codec as codec
        import zlib
        w,h,raw=codec.lab_detail()
        r=self.native(visual="detail")
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn(f"image: {w}x{h} {w*h} pixels CRC {zlib.crc32(raw):08x}",r.stdout)

    def test_native_line_and_bar_chart(self):
        for style,label in (("chart","chart: 1 1 6"),("bars","chart: 2 2 6")):
            r=self.native(visual=style)
            self.assertEqual(r.returncode,0,r.stderr)
            self.assertIn(label,r.stdout)

    def test_wrong_spki_pin(self):
        r=self.native(pin="00"*32)
        self.assertNotEqual(r.returncode,0)
        self.assertNotIn("TLS authenticated",r.stdout)
        self.assertNotIn("snapshot",r.stdout)

    def test_wrong_hostname(self):
        r=self.native(name="other.invalid")
        self.assertNotEqual(r.returncode,0)
        self.assertNotIn("TLS authenticated",r.stdout)

    def test_valid_ca_unapproved_device(self):
        r=self.native(client="unapproved")
        self.assertNotEqual(r.returncode,0)
        self.assertNotIn("snapshot",r.stdout)

    def test_missing_client_certificate_rejected(self):
        ctx=ssl.create_default_context(cafile=str(self.d/"ca.crt"))
        ctx.minimum_version=ctx.maximum_version=ssl.TLSVersion.TLSv1_3
        with self.assertRaises((ssl.SSLError,EOFError,ConnectionError)):
            with socket.create_connection(("127.0.0.1",self.port),timeout=2) as raw:
                with ctx.wrap_socket(raw,server_hostname="eidolon-pi-lab") as conn:
                    conn.sendall(p.frame(p.HELLO,1,b"\1"))
                    p.receive(conn,time.monotonic()+2)

    def test_tls12_refused(self):
        ctx=ssl.create_default_context(cafile=str(self.d/"ca.crt"))
        ctx.minimum_version=ctx.maximum_version=ssl.TLSVersion.TLSv1_2
        ctx.load_cert_chain(str(self.d/"tablet-lab.crt"),str(self.d/"tablet-lab.key"))
        with self.assertRaises(ssl.SSLError):
            with socket.create_connection(("127.0.0.1",self.port),timeout=2) as raw:
                with ctx.wrap_socket(raw,server_hostname="eidolon-pi-lab"):pass

    def fake(self,response):
        ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.minimum_version=ctx.maximum_version=ssl.TLSVersion.TLSv1_3
        ctx.verify_mode=ssl.CERT_REQUIRED;ctx.num_tickets=0
        ctx.load_cert_chain(str(self.d/"eidolon-pi-lab.crt"),str(self.d/"eidolon-pi-lab.key"))
        ctx.load_verify_locations(cafile=str(self.d/"ca.crt"))
        with socket.socket() as listener:
            listener.bind(("127.0.0.1",0));listener.listen(1);listener.settimeout(4)
            port=listener.getsockname()[1]
            errors=[]
            def run():
                try:
                    raw,_=listener.accept()
                    with raw:
                        raw.settimeout(2)
                        with ctx.wrap_socket(raw,server_side=True) as conn:
                            kind,seq,body=p.receive(conn,time.monotonic()+2)
                            if kind!=p.HELLO or seq!=1:raise AssertionError("hello")
                            # Deliberately malformed/unsolicited reply from trusted fixture.
                            conn.sendall(response)
                except Exception as exc:errors.append(exc)
            worker=threading.Thread(target=run,daemon=True);worker.start()
            result=self.native(port=port);worker.join(5)
            self.assertFalse(worker.is_alive())
            self.assertFalse(errors,errors)
            self.assertNotEqual(result.returncode,0)
            self.assertNotIn("snapshot",result.stdout)

    def test_authenticated_malformed_frame(self):
        self.fake(p.HEADER.pack(b"EDL1",p.WELCOME,0,49,1))

    def test_authenticated_wrong_sequence(self):
        self.fake(p.frame(p.WELCOME,2,b"\1\1"))

if __name__=="__main__":unittest.main()
