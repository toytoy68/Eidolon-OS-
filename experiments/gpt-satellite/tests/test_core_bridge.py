"""Contract boundaries; no real Core, network outside loopback, or secrets."""
import base64
import copy
import http.server
import json
import os
from pathlib import Path
import socket
import sys
import subprocess
import tempfile
import threading
import time
import unittest
from unittest.mock import Mock

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"relay"))
import core_bridge as b
import pi_relay as p
from zoneinfo import ZoneInfo

STORE="s-"+"a"*32
CONV="c-"+"b"*32
TURN="t-"+"c"*32
KEY="turn-test"
PROMPT="Bonjour, Eidolon."
IDENTITY={"client_id":"panel-lab-a","actor":"guest-lab","profile_id":"guest-lab",
          "authentication":"paired_key","other_profiles_disclosed":False}

def make_turn(principal,conv,key,text,seq=1,previous=None):
    t={"protocol":b.TURN_PROTOCOL,"store_id":principal["store_id"],"client_id":principal["client_id"],
       "conversation_id":conv,"client_turn_key":key,"role":"user","text":text,"sequence":seq,
       "previous_turn_sha256":previous,"turn_id":TURN}
    r={"protocol":b.REPLY_PROTOCOL,"store_id":principal["store_id"],"conversation_id":conv,"in_reply_to":TURN,
       "turn_sha256":b.digest(t),"authorizes_execution":False,"model_text_is_evidence":False,
       "model_text":"Bonjour !","kind":"ANSWER","proposal":None,"proposal_sha256":None}
    return {"protocol":b.PROTOCOL,"turn":t,"reply":r,"pending":False,"replayed":False,"model_called":True}

class BridgeTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.d=Path(self.tmp.name)
        self.token=self.d/"token"
        self.token.write_text("ecc_"+"A"*43+"\n")
        self.token.chmod(0o600)
        self.principal={"cert_sha256":"a"*64,"client_id":"panel-lab-a","actor":"guest-lab",
                        "profile_id":"guest-lab","token_file":str(self.token),"port":1,"core_port":1,"store_id":STORE}
        self.config=self.d/"config.json"
        self.save_config()

    def save_config(self,**changes):
        dev={k:v for k,v in self.principal.items() if k not in ("port","core_port","store_id")}
        d={"port":1234,"core_port":8767,"store_id":STORE,"devices":[dev]}
        d.update(changes)
        self.config.write_bytes(b.json_bytes(d))
        self.config.chmod(0o600)

    def test_config_and_file_modes(self):
        self.assertEqual(list(b.load_config(str(self.config))),["a"*64])
        self.token.chmod(0o644)
        with self.assertRaises(b.BridgeError):b.load_config(str(self.config))
        self.token.chmod(0o600);self.config.chmod(0o644)
        with self.assertRaises(b.BridgeError):b.load_config(str(self.config))

    def test_symlink_fifo_and_oversize_private_files(self):
        link=self.d/"link";link.symlink_to(self.token)
        with self.assertRaises(OSError):b.private_read(str(link),128)
        fifo=self.d/"fifo";os.mkfifo(fifo,0o600)
        with self.assertRaises(b.BridgeError):b.private_read(str(fifo),128)
        self.token.write_bytes(b"x"*129)
        with self.assertRaises(b.BridgeError):b.private_read(str(self.token),128)

    def test_config_duplicate_and_unapproved_identity(self):
        dev={k:v for k,v in self.principal.items() if k not in ("store_id","port","core_port")}
        self.save_config(devices=[dev,{**dev,"cert_sha256":"b"*64}])
        with self.assertRaises(b.BridgeError):b.load_config(str(self.config))
        self.save_config(port=True)
        with self.assertRaises(b.BridgeError):b.load_config(str(self.config))
        self.config.write_text('{"port":1,"port":2}')
        with self.assertRaises(b.BridgeError):b.load_config(str(self.config))

    def test_status_and_open_require_expected_identity_profile_store(self):
        b.validate_status(IDENTITY,self.principal)
        for k in ("client_id","actor","profile_id","authentication","other_profiles_disclosed"):
            with self.subTest(k=k),self.assertRaises(b.BridgeError):
                b.validate_status({**IDENTITY,k:"wrong"},self.principal)
        opened={"protocol":b.PROTOCOL,"client_id":self.principal["client_id"],"actor":self.principal["actor"],
                "store_id":STORE,"conversation_id":CONV,"created":True}
        self.assertEqual(b.validate_open(opened,self.principal,None),CONV)
        for k in ("store_id","actor","conversation_id","client_id"):
            with self.subTest(k=k),self.assertRaises(b.BridgeError):b.validate_open({**opened,k:"wrong"},self.principal,None)
        with self.assertRaises(b.BridgeError):b.validate_open(opened,self.principal,CONV)

    def result(self,value):
        return b.format_reply(value,self.principal,CONV,KEY,PROMPT,1,None)

    def test_reply_bound_to_turn_and_no_execution(self):
        value=make_turn(self.principal,CONV,KEY,PROMPT)
        good=self.result(value)
        self.assertEqual(base64.b64decode(good["answer"]),"Core (labo) : Bonjour !".encode())
        for part,key,wrong in (("turn","text","other"),("turn","sequence",True),("turn","client_turn_key","other"),
                               ("reply","turn_sha256","other"),("reply","in_reply_to","wrong"),
                               ("reply","store_id","wrong"),("reply","conversation_id","wrong"),
                               ("reply","authorizes_execution",True),("reply","model_text_is_evidence",True),
                               ("reply","kind","EXECUTE"),("reply","proposal",{"action":"run"})):
            with self.subTest(part=part,key=key),self.assertRaises(b.BridgeError):
                bad=copy.deepcopy(value);bad[part][key]=wrong;self.result(bad)
        with self.assertRaises(b.BridgeError):self.result({**value,"pending":True})

    def test_proposal_never_exposes_body_or_approval(self):
        v=make_turn(self.principal,CONV,KEY,PROMPT)
        v["reply"].update(kind="PROPOSAL",proposal={"secret":"DO_NOT_EXPOSE","cmd":"run"},model_text="DO_NOT_EXPOSE")
        out=base64.b64decode(self.result(v)["answer"]).decode()
        self.assertIn("Aucune action exécutée",out)
        self.assertNotIn("DO_NOT_EXPOSE",out)

    def test_sanitization_and_utf8_limit(self):
        v=make_turn(self.principal,CONV,KEY,PROMPT)
        v["reply"]["model_text"]="a\x00\u202e\x1b"+"é"*3000
        out=base64.b64decode(self.result(v)["answer"])
        self.assertLessEqual(len(out),2048)
        self.assertIn(b"???",out)
        self.assertNotIn(b"\x00",out)
        p.chat_text(out)
        self.assertIn(b"tronquee",out)

    def test_worker_http_routes_and_refusal_without_prompt(self):
        calls=[]; wrong=[False]; bad_reply=[False]
        principal=self.principal
        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self,*a):pass
            def do_POST(self):
                route=self.path.rsplit("/",1)[1]
                if self.headers.get("Host")!="127.0.0.1:8767":
                    self.send_error(403);return
                data=json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                calls.append((route,data))
                if route=="session_status":value={**IDENTITY,"profile_id":"wrong" if wrong[0] else IDENTITY["profile_id"]}
                elif route=="open":value={"protocol":b.PROTOCOL,"client_id":principal["client_id"],"actor":principal["actor"],
                                          "store_id":STORE,"conversation_id":CONV,"created":True}
                elif route=="turn":
                    value=make_turn(principal,data["conversation_id"],data["client_turn_key"],data["text"])
                    if bad_reply[0]:value["reply"]["authorizes_execution"]=True
                else:raise AssertionError(route)
                raw=b.json_bytes(value);self.send_response(200);self.send_header("Content-Type","application/json")
                self.send_header("Content-Length",str(len(raw)));self.end_headers();self.wfile.write(raw)
        server=http.server.HTTPServer(("127.0.0.1",0),H)
        thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
        self.addCleanup(server.server_close);self.addCleanup(server.shutdown)
        principal["port"]=server.server_port;principal["core_port"]=8767
        request={"principal":principal,"session_key":"panel-demo","conversation":None,"sequence":1,"previous":None,
                 "turn_key":KEY,"prompt":PROMPT}
        self.assertTrue(b.worker(request)["ok"])
        self.assertEqual([x[0] for x in calls],["session_status","open","turn"])
        self.assertEqual(calls[-1][1],{"conversation_id":CONV,"client_turn_key":KEY,"text":PROMPT})
        wrong[0]=True;calls.clear()
        self.assertFalse(b.worker(request)["ok"]);self.assertEqual([x[0] for x in calls],["session_status"])
        wrong[0]=False;bad_reply[0]=True;calls.clear()
        self.assertFalse(b.worker(request)["ok"]);self.assertEqual([x[0] for x in calls].count("turn"),1)
        with self.assertRaises(b.BridgeError):b.CoreHTTP(principal,time.monotonic()+2).post("submit",{})

    def test_worker_watchdog_and_no_replay(self):
        with socket.socket() as listener:
            listener.bind(("127.0.0.1",0));listener.listen()
            self.principal["port"]=listener.getsockname()[1]
            conv=b.CoreConversation(self.principal)
            t=time.monotonic();self.assertEqual(conv.start(PROMPT,t),b"")
            self.assertIsNone(conv.poll(t))
            self.assertIn(b"non confirm",conv.poll(t+b.JOB_SECONDS))
            self.assertTrue(conv.blocked)
            self.assertIn(b"session termin",conv.start(PROMPT,t+b.JOB_SECONDS+1))
            conv.close()
            self.assertIsNone(conv.job)

    def test_job_timeout_poll_does_not_wait_and_keeps_ownership(self):
        conv=b.CoreConversation(self.principal)
        job=Mock(spec=b.CoreJob)
        job.process=Mock()
        job.process.poll.return_value=None
        job.poll.side_effect=subprocess.TimeoutExpired("worker",1)
        conv.job=job
        answer=conv.poll(time.monotonic())
        self.assertIn(b"non confirm",answer)
        self.assertIn(b"Reconnexion automatique",answer)
        self.assertTrue(conv.retire)
        self.assertIs(conv.job,job)
        job.close.assert_not_called()
        job.close.side_effect=subprocess.TimeoutExpired("worker",1)
        with self.assertRaises(subprocess.TimeoutExpired):conv.close()
        self.assertIs(conv.job,job)
        job.close.side_effect=None
        conv.close()
        self.assertIsNone(conv.job)

    def test_job_watchdog_returns_before_wait(self):
        job=b.CoreJob.__new__(b.CoreJob)
        job.deadline=10
        job.process=Mock()
        job.process.poll.return_value=None
        self.assertFalse(job.poll(10)["ok"])
        job.process.kill.assert_called_once_with()
        job.process.wait.assert_not_called()

    def test_retirement_notice_is_bounded_utf8(self):
        conv=b.CoreConversation(self.principal)
        conv.sequence=b.MAX_TURNS
        answer=conv.final_notice(("é"*1024).encode())
        self.assertLessEqual(len(answer),b.MAX_ANSWER)
        self.assertTrue(answer.endswith(b.TEXT_RECONNECT.encode()))
        self.assertIn("tronquee",p.chat_text(answer))

    def test_retire_sends_done_before_closing_and_refuses_more_requests(self):
        class Fake:
            retire=True
            def start(self,prompt,now):return b"Termine."
        s=p.Session(ZoneInfo("UTC"),chat_enabled=True,core=Fake())
        s.handle(p.HELLO,1,bytes([p.DISPLAY|p.CHAT]))
        s.handle(p.CHAT_BEGIN,2,b"")
        s.handle(p.CHAT_WRITE,3,b"Bonjour")
        s.handle(p.CHAT_SEND,4,b"")
        self.assertEqual(s.handle(p.CHAT_POLL,5,b"")[12:],b"\1Termine.")
        self.assertFalse(s.close_after_reply)
        self.assertEqual(s.handle(p.CHAT_POLL,6,b"")[12:],b"\2")
        self.assertTrue(s.close_after_reply)
        with self.assertRaises(p.ProtocolError):s.handle(p.CHAT_BEGIN,7,b"")

    def test_disconnect_kills_child(self):
        with socket.socket() as listener:
            listener.bind(("127.0.0.1",0));listener.listen()
            self.principal["port"]=listener.getsockname()[1]
            conv=b.CoreConversation(self.principal)
            self.assertEqual(conv.start(PROMPT,time.monotonic()),b"")
            proc=conv.job.process
            conv.close()
            self.assertIsNone(conv.job)
            self.assertIsNotNone(proc.poll())

    def test_core_mode_refuses_network_bind_and_synthetic_mixing(self):
        relay=Path(__file__).resolve().parents[1]/"relay/pi_relay.py"
        base=[sys.executable,str(relay),"--core-chat-lab",str(self.config),
              "--ca","unused","--cert","unused","--key","unused",
              "--allow-client-sha256","a"*64]
        for extra in (["--bind","192.168.1.1"],["--isolated-lab"],["--chat-lab"],["--visual-lab"]):
            result=subprocess.run(base+extra,capture_output=True,timeout=3)
            self.assertEqual(result.returncode,2)
            self.assertIn(b"lab",result.stderr)

    def test_pull_wait_keeps_clock_and_snapshot_alive_no_voice(self):
        class Fake:
            def start(self,prompt,now):return b""
            def poll(self,now):return None
        s=p.Session(ZoneInfo("UTC"),chat_enabled=True,visual_enabled=True,core=Fake())
        self.assertEqual(s.handle(p.HELLO,1,bytes([p.DISPLAY|p.CHAT]))[12:],b"\x05\x01")
        s.handle(p.CHAT_BEGIN,2,b"");s.handle(p.CHAT_WRITE,3,b"Bonjour");s.handle(p.CHAT_SEND,4,b"")
        self.assertEqual(s.handle(p.CHAT_POLL,5,b"")[12:],b"\0")
        self.assertEqual(s.handle(p.PING,6,b"")[4],p.PONG)
        self.assertEqual(s.handle(p.CLOCK_GET,7,b"")[4],p.CLOCK)
        self.assertEqual(s.handle(p.SNAP_GET,8,b"")[4],p.SNAPSHOT)
        with self.assertRaises(p.ProtocolError):s.handle(p.VOICE_BEGIN,9,b"")

if __name__=="__main__":unittest.main()
