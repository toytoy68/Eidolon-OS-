#!/usr/bin/env python3
"""EDL1 lab ONLY. TLS 1.3 mutual authentication, explicit certificate allowlist.
No production APIs, audio, actuator commands, or client enrollment endpoints.
"""
import argparse
import datetime as dt
import hashlib
import hmac
import ipaddress
import socket
import ssl
import struct
import threading
import time
from zoneinfo import ZoneInfo

HELLO, WELCOME, SNAP_GET, SNAPSHOT, CLOCK_GET, CLOCK, PING, PONG, VOICE_BEGIN, VOICE_END, VOICE_ACK = range(1, 12)
HEADER = struct.Struct("!4sBBHI")
MAX_BODY = 48
MAX_SEQ = 0x7fffffff
DISPLAY, VOICE = 1, 2
IDLE_SECONDS = 5
VOICE_SECONDS = 15
MAX_CLIENTS = 4

class ProtocolError(ValueError):
    pass

def frame(kind, seq, body=b""):
    if kind not in range(1,12) or not 1<=seq<=MAX_SEQ or len(body)>MAX_BODY:
        raise ProtocolError("frame")
    return HEADER.pack(b"EDL1",kind,0,len(body),seq)+body

def read_exact(sock, size, deadline):
    data=bytearray()
    while len(data)<size:
        remaining=deadline-time.monotonic()
        if remaining<=0:
            raise TimeoutError("frame deadline")
        sock.settimeout(remaining)
        block=sock.recv(size-len(data))
        if not block:
            raise EOFError("connection closed")
        data.extend(block)
    return bytes(data)

def receive(sock, deadline):
    magic,kind,flags,size,seq=HEADER.unpack(read_exact(sock,HEADER.size,deadline))
    if magic!=b"EDL1" or flags or kind not in range(1,12) or size>MAX_BODY or not 1<=seq<=MAX_SEQ:
        raise ProtocolError("header")
    return kind,seq,read_exact(sock,size,deadline)

class Session:
    def __init__(self,timezone,clock=time.monotonic):
        self.zone=timezone
        self.clock=clock
        self.seq=0
        self.caps=0
        self.voice_deadline=None

    def handle(self,kind,seq,body):
        now=self.clock()
        if self.voice_deadline is not None and now>=self.voice_deadline:
            raise ProtocolError("voice expired: close session")
        if seq!=self.seq+1 or seq>MAX_SEQ:
            raise ProtocolError("sequence")
        if not self.caps:
            if kind!=HELLO or len(body)!=1 or body[0] not in (DISPLAY,DISPLAY|VOICE):
                raise ProtocolError("hello")
            self.caps=body[0];self.seq=seq
            return frame(WELCOME,seq,bytes([self.caps,1]))
        if body:
            raise ProtocolError("nonempty request")
        self.seq=seq
        if kind==SNAP_GET:
            data=struct.pack("!BIIBBB",1,1440,350,68,0,15)
            data+=b"".join(struct.pack("!hB",t,h) for t,h in [(215,48),(224,53),(193,47),(208,45)])
            return frame(SNAPSHOT,seq,data)
        if kind==CLOCK_GET:
            local=dt.datetime.now(self.zone)
            offset=int(local.utcoffset().total_seconds()//60)
            return frame(CLOCK,seq,struct.pack("!HBBBBBh",local.year,local.month,local.day,local.hour,local.minute,local.second,offset))
        if kind==PING:
            return frame(PONG,seq)
        if not self.caps&VOICE:
            raise ProtocolError("not voice-capable")
        if kind==VOICE_BEGIN:
            if self.voice_deadline is not None:
                raise ProtocolError("duplicate begin")
            self.voice_deadline=now+VOICE_SECONDS
            return frame(VOICE_ACK,seq,b"\1")
        if kind==VOICE_END:
            self.voice_deadline=None
            return frame(VOICE_ACK,seq,b"\0")
        raise ProtocolError("request type")

def allow_fingerprint(cert,allowed):
    got=hashlib.sha256(cert).digest()
    return any(hmac.compare_digest(got,value) for value in allowed)

def serve_client(raw,ctx,allowed,zone):
    try:
        raw.settimeout(3)
        with ctx.wrap_socket(raw,server_side=True) as conn:
            cert=conn.getpeercert(binary_form=True)
            if not cert or not allow_fingerprint(cert,allowed):
                return
            s=Session(zone)
            while True:
                deadline=time.monotonic()+IDLE_SECONDS
                if s.voice_deadline is not None:
                    deadline=min(deadline,s.voice_deadline)
                kind,seq,body=receive(conn,deadline)
                response=s.handle(kind,seq,body)
                remaining=deadline-time.monotonic()
                if remaining<=0:
                    return
                conn.settimeout(remaining)
                conn.sendall(response)
    except (OSError,ValueError,EOFError):
        return
    finally:
        raw.close()

def fingerprint(value):
    if len(value)!=64 or any(c not in "0123456789abcdefABCDEF" for c in value):
        raise argparse.ArgumentTypeError("expected 64 hex digits")
    return bytes.fromhex(value)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bind",default="127.0.0.1")
    p.add_argument("--isolated-lab",action="store_true",help="explicit test-network binding; never use production network")
    p.add_argument("--port",type=int,default=8766)
    p.add_argument("--ca",required=True);p.add_argument("--cert",required=True);p.add_argument("--key",required=True)
    p.add_argument("--allow-client-sha256",type=fingerprint,action="append",required=True)
    p.add_argument("--timezone",default="Europe/Paris")
    a=p.parse_args()
    address=ipaddress.IPv4Address(a.bind)
    if not address.is_loopback and (not a.isolated_lab or not address.is_private or address.is_unspecified or address.is_multicast or address.is_link_local):
        p.error("loopback default; an explicit isolated private IPv4 lab address is required")
    if len(a.allow_client_sha256)>MAX_CLIENTS or not 0<=a.port<=65535:
        p.error("invalid allowlist or port")
    zone=ZoneInfo(a.timezone)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version=ctx.maximum_version=ssl.TLSVersion.TLSv1_3
    ctx.verify_mode=ssl.CERT_REQUIRED
    ctx.load_cert_chain(a.cert,a.key);ctx.load_verify_locations(cafile=a.ca)
    ctx.num_tickets=0
    slots=threading.BoundedSemaphore(MAX_CLIENTS)
    def worker(raw):
        try:
            serve_client(raw,ctx,a.allow_client_sha256,zone)
        finally:
            slots.release()
    with socket.socket() as listener:
        listener.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        listener.bind((str(address),a.port));listener.listen(MAX_CLIENTS)
        print(f"EDL1 LAB TLS {listener.getsockname()[0]}:{listener.getsockname()[1]}",flush=True)
        while True:
            raw,_=listener.accept()
            if not slots.acquire(blocking=False):
                raw.close()
                continue
            try:
                threading.Thread(target=worker,args=(raw,),daemon=True).start()
            except BaseException:
                raw.close();slots.release();raise

if __name__=="__main__":
    main()
