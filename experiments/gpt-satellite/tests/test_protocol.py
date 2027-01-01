import importlib.util
import pathlib
import socket
import struct
import sys
import threading
import unittest

BASE=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(BASE/"relay"))
from protocol import LabClient, RelaySession, ProtocolError, encode, decode, receive, send, MAX_FRAME
from relay import serve_connection

class FakeClock:
    def __init__(self):self.now=0
    def __call__(self):return self.now

class SessionTest(unittest.TestCase):
    def setUp(self):
        self.clock=FakeClock();self.s=RelaySession(self.clock);self.c=LabClient(True,self.clock)
        self.c.accept(self.s.handle(self.c.hello()))
    def exchange(self,request):
        reply=self.s.handle(request);self.c.accept(reply);return reply
    def test_snapshot_and_offline(self):
        self.exchange(self.c.request("snapshot.get"))
        self.assertEqual(self.c.view()["snapshot"]["solar_w"],1440)
        self.assertTrue(self.c.view()["fresh"]);self.clock.now=11
        self.assertFalse(self.c.view()["fresh"])
        self.c.disconnect();self.assertFalse(self.c.view()["connected"])
        self.assertIsNotNone(self.c.view()["snapshot"]);self.c.hello()
        self.assertIsNone(self.c.view()["snapshot"])
    def test_local_voice_and_release(self):
        self.assertTrue(self.exchange(self.c.local_touch(True))["active"])
        self.assertFalse(self.exchange(self.c.local_touch(False))["active"])
        self.assertFalse(self.c.local_pressed)
    def test_release_before_ack(self):
        self.c.local_touch(True)
        with self.assertRaises(ProtocolError):self.c.local_touch(False)
        self.assertIsNone(self.c.session);self.assertFalse(self.c.local_pressed)
    def test_timeout(self):
        self.exchange(self.c.local_touch(True));self.clock.now=16
        self.assertTrue(self.c.expire());self.assertFalse(self.c.local_pressed)
        req={"v":0,"type":"ping","seq":2,"session":self.s.session}
        self.s.handle(req);self.assertIsNone(self.s.voice_deadline)
    def test_replay_closes(self):
        req=self.c.request("ping");self.exchange(req)
        with self.assertRaises(ProtocolError):self.s.handle(req)
        self.assertIsNone(self.s.session)
    def test_gap(self):
        req=self.c.request("ping");req["seq"]+=1
        with self.assertRaises(ProtocolError):self.s.handle(req)
    def test_cross_session(self):
        req=self.c.request("ping");self.s.close()
        self.c.accept(self.s.handle(self.c.hello()))
        with self.assertRaises(ProtocolError):self.s.handle(req)
    def test_no_remote_capture(self):
        with self.assertRaises(ProtocolError):
            self.c.accept({"v":0,"type":"voice.begin","session":self.c.session,"seq":1})
        self.assertFalse(self.c.local_pressed)
    def test_forged_ack(self):
        self.c.request("ping")
        with self.assertRaises(ProtocolError):
            self.c.accept({"v":0,"type":"voice.ack","session":self.c.session,"seq":1,"active":True})
        self.assertFalse(self.c.local_pressed)
    def test_wrong_response_id(self):
        req=self.c.request("snapshot.get");resp=self.s.handle(req);resp["seq"]=2
        with self.assertRaises(ProtocolError):self.c.accept(resp)
    def test_invalid_snapshot(self):
        req=self.c.request("snapshot.get");resp=self.s.handle(req);resp["battery_pct"]=101
        with self.assertRaises(ProtocolError):self.c.accept(resp)
    def test_extra_field(self):
        req=self.c.request("ping");req["shell"]="ls"
        with self.assertRaises(ProtocolError):self.s.handle(req)
    def test_bool_sequence(self):
        req=self.c.request("ping");req["seq"]=True
        with self.assertRaises(ProtocolError):self.s.handle(req)
    def test_display_rejects_voice(self):
        s=RelaySession();c=LabClient(False);c.accept(s.handle(c.hello()))
        with self.assertRaises(ProtocolError):c.local_touch(True)
        with self.assertRaises(ProtocolError):s.handle({"v":0,"type":"voice.begin","session":s.session,"seq":1})
    def test_no_press_no_voice(self):
        with self.assertRaises(ProtocolError):self.c.request("voice.begin")
    def test_duplicate_caps(self):
        s=RelaySession();msg=self.c.hello();msg["capabilities"]=["display","display"]
        with self.assertRaises(ProtocolError):s.handle(msg)
    def test_bad_caps(self):
        s=RelaySession();msg=self.c.hello();msg["capabilities"]=["display",{}]
        with self.assertRaises(ProtocolError):s.handle(msg)

class WireTest(unittest.TestCase):
    def test_fragment_and_coalescence(self):
        a,b=socket.socketpair()
        with a,b:
            frame=encode({"hello":"world"})
            for chunk in (frame[:1],frame[1:3],frame[3:6],frame[6:]+encode({"second":1})):
                a.sendall(chunk)
            self.assertEqual(receive(b),{"hello":"world"})
            self.assertEqual(receive(b),{"second":1})
    def test_oversize(self):
        a,b=socket.socketpair()
        with a,b:
            a.sendall(struct.pack(">I",MAX_FRAME+1))
            with self.assertRaises(ProtocolError):receive(b)
    def test_zero(self):
        a,b=socket.socketpair()
        with a,b:
            a.sendall(b"\0"*4)
            with self.assertRaises(ProtocolError):receive(b)
    def test_truncated(self):
        a,b=socket.socketpair()
        with a,b:
            a.sendall(struct.pack(">I",10)+b"{}");a.shutdown(socket.SHUT_WR)
            with self.assertRaises(ProtocolError):receive(b)
    def test_truncated_header(self):
        a,b=socket.socketpair()
        with a,b:
            a.sendall(b"\0\0");a.shutdown(socket.SHUT_WR)
            with self.assertRaises(ProtocolError):receive(b)
    def test_eof(self):
        a,b=socket.socketpair()
        with a,b:
            a.shutdown(socket.SHUT_WR);self.assertIsNone(receive(b))
    def test_duplicate_keys(self):
        with self.assertRaises(ProtocolError):decode(b'{"v":1,"v":0}')
    def test_nonfinite(self):
        with self.assertRaises(ProtocolError):decode(b'{"v":NaN}')
    def test_bad_utf8(self):
        with self.assertRaises(ProtocolError):decode(b'{"v":"\xff"}')
    def test_depth(self):
        with self.assertRaises(ProtocolError):decode(b'{"a":'+b'['*12+b'0'+b']'*12+b'}')
    def test_string_bound(self):
        with self.assertRaises(ProtocolError):encode({"s":"a"*257})
    def test_object_only(self):
        with self.assertRaises(ProtocolError):decode(b'[]')
    def test_end_to_end_socketpair(self):
        a,b=socket.socketpair()
        def worker():
            with b:serve_connection(b)
        thread=threading.Thread(target=worker);thread.start()
        with a:
            a.settimeout(2);c=LabClient();send(a,c.hello());c.accept(receive(a))
            send(a,c.request("snapshot.get"));c.accept(receive(a))
            self.assertEqual(c.snapshot["battery_pct"],68)
            send(a,{"v":0,"type":"camera.start","session":c.session,"seq":2})
            self.assertIsNone(receive(a))
        thread.join(2);self.assertFalse(thread.is_alive())

if __name__=="__main__":unittest.main()
