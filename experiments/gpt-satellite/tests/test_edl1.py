"""Pure Python relay tests: no sockets outside a local socketpair."""
import pathlib
import socket
import struct
import sys
import time
import unittest
from zoneinfo import ZoneInfo
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/"relay"))
import pi_relay as p

class EDL1Test(unittest.TestCase):
    def setUp(self):
        self.now=0
        self.s=p.Session(ZoneInfo("Europe/Paris"),clock=lambda:self.now)

    def decode(self,wire):
        magic,t,flags,n,seq=p.HEADER.unpack(wire[:12])
        self.assertEqual((magic,flags,n),(b"EDL1",0,len(wire)-12))
        return t,seq,wire[12:]

    def hello(self,voice=False):
        self.assertEqual(self.decode(self.s.handle(p.HELLO,1,bytes([3 if voice else 1]))),
                         (p.WELCOME,1,bytes([3 if voice else 1,1])))

    def chat_session(self,voice=False):
        self.s=p.Session(ZoneInfo("UTC"),clock=lambda:self.now,chat_enabled=True)
        caps=p.DISPLAY|p.CHAT|(p.VOICE if voice else 0)
        self.assertEqual(self.decode(self.s.handle(p.HELLO,1,bytes([caps]))),(p.WELCOME,1,bytes([caps,1])))
        return self.s

    def test_chat_default_off(self):
        with self.assertRaises(p.ProtocolError):self.s.handle(p.HELLO,1,b"\5")
        self.hello()
        with self.assertRaises(p.ProtocolError):self.s.handle(p.CHAT_BEGIN,2,b"")

    def test_chat_stream_and_graph(self):
        s=self.chat_session()
        self.assertEqual(self.decode(s.handle(p.CHAT_BEGIN,2,b"")),(p.CHAT_ACK,2,b""))
        for seq,part in enumerate(["Un graphique ".encode(),"d'énergie".encode()],3):
            self.assertEqual(self.decode(s.handle(p.CHAT_WRITE,seq,part)),(p.CHAT_ACK,seq,b""))
        self.assertEqual(self.decode(s.handle(p.CHAT_SEND,5,b"")),(p.CHAT_ACK,5,b""))
        t,seq,body=self.decode(s.handle(p.CHAT_POLL,6,b""))
        self.assertEqual((t,seq,body),(p.CHAT_CHUNK,6,b"\0"))
        chunks=[];graph=None
        for seq in range(7,70):
            t,_,body=self.decode(s.handle(p.CHAT_POLL,seq,b""))
            self.assertEqual(t,p.CHAT_CHUNK)
            self.assertLessEqual(len(body),48)
            if body[0]==1:chunks.append(body[1:].decode("utf-8"))
            elif body[0]==3:graph=struct.unpack("!BBII",body)
            elif body==b"\2":break
            else:self.fail("unexpected chunk")
        else:self.fail("no completion")
        self.assertIn("Mode laboratoire","".join(chunks))
        self.assertEqual(graph,(3,1,1440,350))
        self.assertEqual(s.chat_stage,0)
        self.assertEqual(self.decode(s.handle(p.CHAT_BEGIN,seq+1,b""))[0],p.CHAT_ACK)

    def test_chat_invalid_and_bounds(self):
        for part in (b"",b"\xc0\x80",b"\0",b"\xc3","\u202e".encode(),b"x"*49):
            s=self.chat_session();s.handle(p.CHAT_BEGIN,2,b"")
            with self.assertRaises(p.ProtocolError):s.handle(p.CHAT_WRITE,3,part)
        s=self.chat_session();s.handle(p.CHAT_BEGIN,2,b"")
        for seq in range(3,13):s.handle(p.CHAT_WRITE,seq,b"x"*48)
        s.handle(p.CHAT_WRITE,13,b"x"*32)
        with self.assertRaises(p.ProtocolError):s.handle(p.CHAT_WRITE,14,b"x")
        s=self.chat_session();s.handle(p.CHAT_BEGIN,2,b"");s.handle(p.CHAT_WRITE,3,b" ")
        with self.assertRaises(p.ProtocolError):s.handle(p.CHAT_SEND,4,b"")

    def test_chat_state_and_expiry(self):
        for kind in (p.CHAT_SEND,p.CHAT_POLL,p.CHAT_ACK,p.CHAT_CHUNK):
            s=self.chat_session()
            with self.assertRaises(p.ProtocolError):s.handle(kind,2,b"")
        s=self.chat_session();s.handle(p.CHAT_BEGIN,2,b"")
        self.now=p.CHAT_SECONDS
        with self.assertRaises(p.ProtocolError):s.handle(p.PING,3,b"")

    def test_chat_voice_exclusive(self):
        s=self.chat_session(True);s.handle(p.CHAT_BEGIN,2,b"")
        with self.assertRaises(p.ProtocolError):s.handle(p.VOICE_BEGIN,3,b"")
        s=self.chat_session(True);s.handle(p.VOICE_BEGIN,2,b"")
        with self.assertRaises(p.ProtocolError):s.handle(p.CHAT_BEGIN,3,b"")

    def test_snapshot_schema(self):
        self.hello()
        t,seq,data=self.decode(self.s.handle(p.SNAP_GET,2,b""))
        self.assertEqual((t,seq,len(data)),(p.SNAPSHOT,2,24))
        self.assertEqual(struct.unpack("!BIIBBB",data[:12]),(1,1440,350,68,0,15))
        self.assertEqual(struct.unpack("!hB",data[12:15]),(215,48))

    def test_clock_is_civil_and_offset(self):
        self.hello()
        t,seq,data=self.decode(self.s.handle(p.CLOCK_GET,2,b""))
        self.assertEqual((t,seq,len(data)),(p.CLOCK,2,9))
        y,m,d,h,mi,s,off=struct.unpack("!HBBBBBh",data)
        self.assertTrue(2000<=y<=2099 and 1<=m<=12 and 1<=d<=31 and h<24 and mi<60 and s<60)
        self.assertIn(off,(60,120))

    def test_no_voice_for_display(self):
        self.hello()
        with self.assertRaises(p.ProtocolError):self.s.handle(p.VOICE_BEGIN,2,b"")

    def test_voice_lifecycle(self):
        self.hello(True)
        self.assertEqual(self.decode(self.s.handle(p.VOICE_BEGIN,2,b"")),(p.VOICE_ACK,2,b"\1"))
        self.now=14.999
        self.assertEqual(self.decode(self.s.handle(p.VOICE_END,3,b"")),(p.VOICE_ACK,3,b"\0"))
        self.assertIsNone(self.s.voice_deadline)

    def test_voice_expiry_closes(self):
        self.hello(True);self.s.handle(p.VOICE_BEGIN,2,b"")
        self.now=15
        with self.assertRaises(p.ProtocolError):self.s.handle(p.PING,3,b"")

    def test_duplicate_begin(self):
        self.hello(True);self.s.handle(p.VOICE_BEGIN,2,b"")
        with self.assertRaises(p.ProtocolError):self.s.handle(p.VOICE_BEGIN,3,b"")

    def test_replay_and_gap(self):
        for seq in (1,3):
            s=p.Session(ZoneInfo("UTC"));s.handle(p.HELLO,1,b"\1")
            with self.assertRaises(p.ProtocolError):s.handle(p.SNAP_GET,seq,b"")

    def test_reject_unknown_capability_and_body(self):
        with self.assertRaises(p.ProtocolError):self.s.handle(p.HELLO,1,b"\4")
        self.hello()
        with self.assertRaises(p.ProtocolError):self.s.handle(p.SNAP_GET,2,b"x")

    def test_no_server_push_request(self):
        self.hello(True)
        with self.assertRaises(p.ProtocolError):self.s.handle(p.VOICE_ACK,2,b"")
    
    def test_framing_and_coalescence(self):
        a,b=socket.socketpair()
        with a,b:
            a.sendall(p.frame(p.HELLO,1,b"\1")+p.frame(p.PING,2))
            self.assertEqual(p.receive(b,time.monotonic()+1),(p.HELLO,1,b"\1"))
            self.assertEqual(p.receive(b,time.monotonic()+1),(p.PING,2,b""))

    def test_oversize_flags_and_magic(self):
        for bad in (p.HEADER.pack(b"EDL1",1,0,49,1),p.HEADER.pack(b"EDL1",1,1,0,1),p.HEADER.pack(b"NOT1",1,0,0,1)):
            a,b=socket.socketpair()
            with a,b:
                a.sendall(bad)
                with self.assertRaises(p.ProtocolError):p.receive(b,time.monotonic()+1)

    def test_absolute_partial_frame_timeout(self):
        a,b=socket.socketpair()
        with a,b:
            a.sendall(b"ED")
            start=time.monotonic()
            with self.assertRaises(TimeoutError):p.receive(b,start+0.07)
            self.assertLess(time.monotonic()-start,1)

    def test_fingerprint_allowlist(self):
        import hashlib
        self.assertTrue(p.allow_fingerprint(b"cert",[hashlib.sha256(b"cert").digest()]))
        self.assertFalse(p.allow_fingerprint(b"cert",[bytes(32)]))
