"""Opt-in real Core 860a33e API, isolated state, simulated model, no real tools.
Requires Core src checkout on PYTHONPATH, not installed or started on a host.
"""
import contextlib
import hashlib
import pathlib
import select
import socket
import socketserver
import ssl
import subprocess
import sys
import threading
import time
import unittest

from eidolon_core import conversation_api as api
from eidolon_core.client_credentials import ClientCredentials
from eidolon_core.conversation_store import ConversationStore
from eidolon_core.dialogue import SimulatedDialogueModel
from eidolon_core.diagnostics import synthetic_runtime
from eidolon_core.store import Store

import tls_integration as tls_test
from tls_integration import p, ROOT
import core_bridge as b

class RealCore(unittest.TestCase):
    stop_server=classmethod(tls_test.TLSIntegration.stop_server.__func__)
    native=tls_test.TLSIntegration.native

    @classmethod
    def setUpClass(cls):
        tls_test.TLSIntegration.setUpClass.__func__(cls)
        cls.runtime=synthetic_runtime(Store(cls.d/"core-state"))
        cls.store=ConversationStore(cls.runtime.store,create=True)
        cls.credentials=ClientCredentials(cls.runtime.store,create=True)
        cls.routes=[]
        cls.drop_turn_reply=threading.Event()
        class SlowModel(SimulatedDialogueModel):
            def reply(self,text,*args,**kwargs):
                if text=="Lent":time.sleep(0.7)
                if text=="Coupure contrôlée":cls.drop_turn_reply.set()
                return super().reply(text,*args,**kwargs)
        class MeasuredAPI(api.ConversationAPI):
            def _route(self,method,path,headers,body):
                cls.routes.append(path)
                return super()._route(method,path,headers,body)
        cls.api=MeasuredAPI(cls.runtime,dialogue_model=SlowModel(cls.runtime.catalog))
        cls.core=api.ConversationServer(cls.api)
        cls.core_thread=threading.Thread(target=cls.core.serve_forever,daemon=True)
        cls.core_thread.start()
        cls.addClassCleanup(cls.core.server_close)
        cls.addClassCleanup(cls.core.shutdown)
        cls.addClassCleanup(cls.api.close)
        # Different local/remote ports, raw loopback forwarding fixture.
        # The real Core enforces its own Host header; SSH itself is not used.
        class Forward(socketserver.BaseRequestHandler):
            def handle(self):
                with socket.create_connection(("127.0.0.1",cls.core.server_port),timeout=3) as upstream:
                    upstream.settimeout(3);self.request.settimeout(3)
                    peers={self.request:upstream,upstream:self.request}
                    while True:
                        readable,_,_=select.select(list(peers),[],[],3)
                        if not readable:return
                        for src in readable:
                            chunk=src.recv(32768)
                            if not chunk:return
                            if src is upstream and cls.drop_turn_reply.is_set():
                                cls.drop_turn_reply.clear()
                                return
                            peers[src].sendall(chunk)
        cls.forward=socketserver.ThreadingTCPServer(("127.0.0.1",0),Forward)
        cls.forward.daemon_threads=True
        threading.Thread(target=cls.forward.serve_forever,daemon=True).start()
        cls.addClassCleanup(cls.forward.server_close)
        cls.addClassCleanup(cls.forward.shutdown)
        devices=[]
        for i,name in enumerate(("tablet-lab","unapproved")):
            fp=hashlib.sha256(ssl.PEM_cert_to_DER_cert((cls.d/f"{name}.crt").read_text())).hexdigest()
            identity=cls.credentials.pair(client_id=f"panel-lab-{i}",actor=f"actor-lab-{i}")
            token=cls.d/f"token-{i}"
            token.write_text(identity["token"]+"\n"); token.chmod(0o600)
            devices.append({"cert_sha256":fp,"client_id":identity["client_id"],"actor":identity["actor"],
                            "profile_id":None,"token_file":str(token)})
        config=cls.d/"core-bridge.json"
        config.write_bytes(b.json_bytes({"port":cls.forward.server_address[1],"core_port":cls.core.server_port,"store_id":cls.store.store_id,"devices":devices}))
        config.chmod(0o600)
        cls.devices=b.load_config(str(config))
        argv=[sys.executable,str(ROOT/"relay/pi_relay.py"),"--port","0","--core-chat-lab",str(config),
              "--ca",str(cls.d/"ca.crt"),"--cert",str(cls.d/"eidolon-pi-lab.crt"),"--key",str(cls.d/"eidolon-pi-lab.key")]
        for dev in devices:argv.extend(("--allow-client-sha256",dev["cert_sha256"]))
        cls.bridge=subprocess.Popen(argv,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        cls.addClassCleanup(cls.stop_bridge)
        if not select.select([cls.bridge.stdout],[],[],5)[0]:
            raise RuntimeError("Core relay not ready")
        line=cls.bridge.stdout.readline().strip()
        if not line.startswith("EDL1 LAB TLS 127.0.0.1:"):
            raise RuntimeError("Core relay refused")
        cls.bridge_port=int(line.rsplit(":",1)[1])

    @classmethod
    def stop_bridge(cls):
        cls.bridge.terminate()
        try:cls.bridge.communicate(timeout=3)
        except subprocess.TimeoutExpired:cls.bridge.kill();cls.bridge.communicate()

    @contextlib.contextmanager
    def tablet(self,client="tablet-lab",caps=p.DISPLAY|p.CHAT):
        ctx=ssl.create_default_context(cafile=str(self.d/"ca.crt"))
        ctx.minimum_version=ctx.maximum_version=ssl.TLSVersion.TLSv1_3
        ctx.load_cert_chain(str(self.d/f"{client}.crt"),str(self.d/f"{client}.key"))
        with socket.create_connection(("127.0.0.1",self.bridge_port),timeout=2) as raw:
            with ctx.wrap_socket(raw,server_hostname="eidolon-pi-lab") as conn:
                seq=0
                def request(kind,body=b""):
                    nonlocal seq
                    seq+=1
                    conn.sendall(p.frame(kind,seq,body))
                    k,s,v=p.receive(conn,time.monotonic()+2)
                    self.assertEqual(s,seq)
                    return k,v
                self.assertEqual(request(p.HELLO,bytes([caps])),(p.WELCOME,bytes([caps,1])))
                yield request

    def turn(self,req,text,probe_wait=False):
        self.assertEqual(req(p.CHAT_BEGIN),(p.CHAT_ACK,b""))
        raw=text.encode()
        while raw:
            part,raw=p.chunk_text(raw,48)
            self.assertEqual(req(p.CHAT_WRITE,part),(p.CHAT_ACK,b""))
        self.assertEqual(req(p.CHAT_SEND),(p.CHAT_ACK,b""))
        data=b"";waits=0
        until=time.monotonic()+8
        while time.monotonic()<until:
            k,v=req(p.CHAT_POLL)
            self.assertEqual(k,p.CHAT_CHUNK)
            if v==b"\0":
                waits+=1
                if probe_wait:
                    self.assertEqual(req(p.PING),(p.PONG,b""))
                    self.assertEqual(req(p.CLOCK_GET)[0],p.CLOCK)
                    self.assertEqual(req(p.SNAP_GET)[0],p.SNAPSHOT)
                time.sleep(.025)
            elif v==b"\2":
                return data.decode(),waits
            else:
                self.assertEqual(v[0],1) # no fabricated graph/action/media
                data+=v[1:]
        self.fail("no final response")

    def test_native_c_to_real_core(self):
        r=self.native(visual="core",port=self.bridge_port)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn("chat: Core (labo) : Je peux diagnostiquer",r.stdout)
        self.assertNotIn("visual:",r.stdout)

    def test_wait_heartbeat_two_turns_and_proposal_no_mission(self):
        with self.tablet() as req:
            text,waits=self.turn(req,"Lent",True)
            self.assertGreater(waits,0)
            self.assertIn("Je peux diagnostiquer",text)
            text,_=self.turn(req,"Diagnostique le nas.")
            self.assertIn("Aucune action exécutée",text)
        recent=self.store.recent("panel-lab-0")
        cid=recent[0]["conversation_id"]
        page=self.store.page(cid)
        self.assertEqual([x["turn"]["text"] for x in page["items"]],["Lent","Diagnostique le nas."])
        self.assertEqual([x["reply"]["kind"] for x in page["items"]],["ANSWER","PROPOSAL"])
        with self.runtime.store.connection() as conn:
            self.assertEqual(conn.execute("SELECT COUNT(*) FROM missions").fetchone()[0],0)
        self.assertTrue(set(self.routes)<=set(api.PREFIX+r for r in b.ROUTES))

    def test_device_isolation_and_visual_capability_text_only(self):
        with self.tablet(client="unapproved",caps=p.DISPLAY|p.CHAT|p.VISUAL) as req:
            reply,_=self.turn(req,"Bonjour")
            self.assertIn("Core (labo)",reply)
        first={x["conversation_id"] for x in self.store.recent("panel-lab-0")}
        second={x["conversation_id"] for x in self.store.recent("panel-lab-1")}
        self.assertTrue(second);self.assertFalse(first&second)

    def test_retire_after_sixteen_turns(self):
        prompts=["Tour de limite "+str(i) for i in range(1,b.MAX_TURNS+1)]
        with self.tablet() as req:
            for i,prompt in enumerate(prompts):
                answer,_=self.turn(req,prompt)
                self.assertIn("Core (labo)",answer)
                self.assertEqual("Reconnexion automatique" in answer,i==len(prompts)-1)
            with self.assertRaises((OSError,EOFError,ValueError)):req(p.PING)
        cid=self.store.recent("panel-lab-0")[0]["conversation_id"]
        with self.tablet() as req:
            self.assertIn("Core (labo)",self.turn(req,"Tour suivant explicite")[0])
        new=self.store.recent("panel-lab-0")[0]["conversation_id"]
        self.assertNotEqual(cid,new)
        self.assertEqual([x["turn"]["text"] for x in self.store.page(cid)["items"]],prompts)
        self.assertEqual([x["turn"]["text"] for x in self.store.page(new)["items"]],["Tour suivant explicite"])

    def test_retire_after_reply_lost_no_resend(self):
        self.addCleanup(self.drop_turn_reply.clear)
        with self.tablet() as req:
            answer,_=self.turn(req,"Coupure contrôlée")
            self.assertIn("réponse non confirmée",answer)
            self.assertIn("Reconnexion automatique",answer)
            with self.assertRaises((OSError,EOFError,ValueError)):req(p.PING)
        cid=self.store.recent("panel-lab-0")[0]["conversation_id"]
        with self.tablet() as req:
            # Even a new authenticated session does not repeat the turn.
            self.assertEqual(req(p.PING),(p.PONG,b""))
            self.assertEqual([x["turn"]["text"] for x in self.store.page(cid)["items"]],["Coupure contrôlée"])
            self.assertIn("Core (labo)",self.turn(req,"Suite explicite")[0])
        new=self.store.recent("panel-lab-0")[0]["conversation_id"]
        self.assertNotEqual(cid,new)
        self.assertEqual([x["turn"]["text"] for x in self.store.page(new)["items"]],["Suite explicite"])
        self.assertEqual([x["turn"]["text"] for x in self.store.page(cid)["items"]],["Coupure contrôlée"])

    def test_wrong_store_and_profile_stop_before_prompt(self):
        principal=next(iter(self.devices.values()))
        for change in ({"profile_id":"wrong"},{"store_id":"s-"+"0"*32}):
            self.routes.clear()
            request={"principal":{**principal,**change},"session_key":"wrong-"+str(time.monotonic_ns()),
                     "conversation":None,"sequence":1,"previous":None,"turn_key":"never","prompt":"Ne pas transmettre"}
            self.assertFalse(b.worker(request)["ok"])
            self.assertNotIn(api.PREFIX+"turn",self.routes)

    def test_second_connection_same_certificate_refused_and_voice_refused(self):
        with self.tablet() as first:
            with self.assertRaises((OSError,EOFError,ValueError)):
                with self.tablet():pass
            self.assertEqual(first(p.PING),(p.PONG,b""))
            with self.assertRaises((OSError,EOFError,ValueError)):first(p.VOICE_BEGIN)
        with self.assertRaises((OSError,EOFError,ValueError)):
            with self.tablet(caps=p.DISPLAY|p.VOICE|p.CHAT):pass

if __name__=="__main__":unittest.main()
