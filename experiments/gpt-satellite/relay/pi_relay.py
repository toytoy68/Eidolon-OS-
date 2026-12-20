#!/usr/bin/env python3
"""EDL1 lab ONLY. TLS 1.3 mutual authentication, explicit certificate allowlist.
Optional isolated Core conversation bridge; no production deployment, audio,
actuator commands, or client enrollment endpoints.
"""
import argparse
import datetime as dt
import hashlib
import hmac
import ipaddress
import socket
import ssl
import struct
import subprocess
import threading
import time
from visual_codec import chart, image_frames, lab_image, lab_detail
from core_bridge import CoreConversation, load_config
from zoneinfo import ZoneInfo

HELLO, WELCOME, SNAP_GET, SNAPSHOT, CLOCK_GET, CLOCK, PING, PONG, VOICE_BEGIN, VOICE_END, VOICE_ACK = range(1, 12)
CHAT_BEGIN, CHAT_WRITE, CHAT_SEND, CHAT_POLL, CHAT_ACK, CHAT_CHUNK = range(12,18)
HEADER = struct.Struct("!4sBBHI")
MAX_BODY = 48
MAX_SEQ = 0x7fffffff
DISPLAY, VOICE, CHAT, VISUAL = 1, 2, 4, 8
CHAT_PROMPT = 512
CHAT_REPLY = 2048
CHAT_SECONDS = 120
IDLE_SECONDS = 5
VOICE_SECONDS = 15
MAX_CLIENTS = 4

class ProtocolError(ValueError):
    pass

def frame(kind, seq, body=b""):
    if kind not in range(1,18) or not 1<=seq<=MAX_SEQ or len(body)>MAX_BODY:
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
    if magic!=b"EDL1" or flags or kind not in range(1,18) or size>MAX_BODY or not 1<=seq<=MAX_SEQ:
        raise ProtocolError("header")
    return kind,seq,read_exact(sock,size,deadline)

def chat_text(data):
    if not data:
        raise ProtocolError("empty text")
    try:
        text=data.decode("utf-8",errors="strict")
    except UnicodeError as exc:
        raise ProtocolError("invalid UTF-8") from exc
    for ch in text:
        v=ord(ch)
        if (v<32 and v!=10) or 127<=v<=159 or v in (0x061c,0x200e,0x200f) or 0x202a<=v<=0x202e or 0x2066<=v<=0x2069:
            raise ProtocolError("control character")
    return text

def chunk_text(data,limit=47):
    n=min(len(data),limit)
    while n<len(data) and data[n]&0xc0==0x80:
        n-=1
    return data[:n],data[n:]

class Session:
    def __init__(self,timezone,clock=time.monotonic,chat_enabled=False,visual_enabled=False,core=None):
        self.zone=timezone
        self.clock=clock
        self.seq=0
        self.caps=0
        self.voice_deadline=None
        self.chat_enabled=chat_enabled
        self.visual_enabled=visual_enabled
        self.chat_payloads=iter(())
        self.chat_stage=0
        self.chat_deadline=None
        self.chat_prompt=bytearray()
        self.chat_reply=b""
        self.chat_visual=False
        self.chat_wait=False
        self.core=core
        self.core_pending=False
        self.close_after_reply=False

    def handle(self,kind,seq,body):
        if self.close_after_reply:
            raise ProtocolError("retired Core session")
        now=self.clock()
        if self.voice_deadline is not None and now>=self.voice_deadline:
            raise ProtocolError("voice expired: close session")
        if self.chat_deadline is not None and now>=self.chat_deadline:
            raise ProtocolError("chat expired")
        if seq!=self.seq+1 or seq>MAX_SEQ:
            raise ProtocolError("sequence")
        if not self.caps:
            allowed=[DISPLAY] if self.core else [DISPLAY,DISPLAY|VOICE]
            if self.chat_enabled:
                allowed.append(DISPLAY|CHAT)
                if self.visual_enabled:allowed.append(DISPLAY|CHAT|VISUAL)
                if not self.core:
                    allowed.append(DISPLAY|VOICE|CHAT)
                    if self.visual_enabled:allowed.append(DISPLAY|VOICE|CHAT|VISUAL)
            if kind!=HELLO or len(body)!=1 or body[0] not in allowed:
                raise ProtocolError("hello")
            self.caps=body[0];self.seq=seq
            return frame(WELCOME,seq,bytes([self.caps,1]))
        if kind in (CHAT_BEGIN,CHAT_WRITE,CHAT_SEND,CHAT_POLL):
            if not self.caps&CHAT or self.voice_deadline is not None:
                raise ProtocolError("chat unavailable")
            response=self.handle_chat(kind,seq,body,now)
            self.seq=seq
            return response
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
            if self.voice_deadline is not None or self.chat_stage:
                raise ProtocolError("duplicate begin or chat busy")
            self.voice_deadline=now+VOICE_SECONDS
            return frame(VOICE_ACK,seq,b"\1")
        if kind==VOICE_END:
            self.voice_deadline=None
            return frame(VOICE_ACK,seq,b"\0")
        raise ProtocolError("request type")

    def handle_chat(self,kind,seq,body,now):
        if kind==CHAT_BEGIN and not body and self.chat_stage==0:
            self.chat_stage=1
            self.chat_deadline=now+CHAT_SECONDS
            self.chat_prompt.clear()
            self.chat_payloads=iter(())
            return frame(CHAT_ACK,seq)
        if kind==CHAT_WRITE and self.chat_stage==1 and 0<len(body)<=MAX_BODY:
            chat_text(body)
            if len(self.chat_prompt)+len(body)>CHAT_PROMPT:
                raise ProtocolError("prompt too long")
            self.chat_prompt.extend(body)
            return frame(CHAT_ACK,seq)
        if kind==CHAT_SEND and not body and self.chat_stage==1:
            prompt=chat_text(bytes(self.chat_prompt))
            if not prompt.strip(" \n"):
                raise ProtocolError("blank prompt")
            if self.core:
                self.chat_prompt.clear()
                self.chat_stage=2
                self.chat_reply=self.core.start(prompt,now)
                self.core_pending=not self.chat_reply
                return frame(CHAT_ACK,seq)
            # LAB ONLY. No LLM, commands, house data, persistent chat or logs.
            self.chat_visual=any(word in prompt.casefold() for word in ("graphique","énergie","energie","solaire"))
            answer=("Mode laboratoire : voici un exemple de réponse progressive. "
                    "Les informations sont fictives. "
                    "La connexion au Core Eidolon sera une étape séparée.")
            lower=prompt.casefold()
            if self.caps&VISUAL and ("image" in lower or "illustration" in lower):
                self.chat_payloads=image_frames(*(lab_detail() if "détaillée" in lower else lab_image()))
                self.chat_visual=False
                answer+=" Voici un exemple de raster multicolore fictif." if "détaillée" in lower else " Voici une illustration fictive de la maison solaire."
            elif self.caps&VISUAL and ("courbe" in lower or "histogramme" in lower):
                bars="histogramme" in lower
                self.chat_payloads=iter((chart(2 if bars else 1,2 if bars else 1,6,2,
                    [168,180,215,236,227,201] if bars else [0,340,1250,2200,1440,420]),))
                self.chat_visual=False
                answer+=" Voici des mesures fictives par heure, visualisées localement."
            elif self.chat_visual:
                answer+=" Le graphique compare la production solaire et la consommation de la maison."
            self.chat_reply=answer.encode("utf-8")
            if len(self.chat_reply)>CHAT_REPLY:
                raise ProtocolError("reply too long")
            self.chat_prompt.clear()
            self.chat_stage=2
            self.chat_wait=True
            return frame(CHAT_ACK,seq)
        if kind==CHAT_POLL and not body and self.chat_stage==2:
            if self.core_pending:
                result=self.core.poll(now)
                if result is None:
                    return frame(CHAT_CHUNK,seq,b"\0")
                self.chat_reply=result
                self.core_pending=False
            if self.chat_wait:
                self.chat_wait=False
                return frame(CHAT_CHUNK,seq,b"\0")
            if self.chat_reply:
                part,self.chat_reply=chunk_text(self.chat_reply)
                return frame(CHAT_CHUNK,seq,b"\1"+part)
            payload=next(self.chat_payloads,None)
            if payload is not None:
                return frame(CHAT_CHUNK,seq,payload)
            if self.chat_visual:
                self.chat_visual=False
                return frame(CHAT_CHUNK,seq,struct.pack("!BBII",3,1,1440,350))
            self.chat_stage=0
            self.chat_deadline=None
            # Deliver all text and the ordinary DONE first. The transport
            # supervisor reconnects on EOF; nothing is replayed.
            self.close_after_reply=bool(self.core and self.core.retire)
            return frame(CHAT_CHUNK,seq,b"\2")
        raise ProtocolError("chat state or payload")

def allow_fingerprint(cert,allowed):
    got=hashlib.sha256(cert).digest()
    return any(hmac.compare_digest(got,value) for value in allowed)

def serve_client(raw,ctx,allowed,zone,chat_enabled=False,visual_enabled=False,core_devices=None,active=None,lock=None):
    core=None
    claimed=None
    try:
        raw.settimeout(3)
        with ctx.wrap_socket(raw,server_side=True) as conn:
            cert=conn.getpeercert(binary_form=True)
            if not cert or not allow_fingerprint(cert,allowed):
                return
            if core_devices is not None:
                fp=hashlib.sha256(cert).hexdigest()
                principal=core_devices.get(fp)
                if principal is None:
                    return
                with lock:
                    if fp not in active:
                        active.add(fp)
                        claimed=fp
                if claimed is None:
                    # Drain at most one bounded record, without dispatching
                    # it, before closing a duplicate authenticated session.
                    receive(conn,time.monotonic()+1)
                    return
                core=CoreConversation(principal)
            s=Session(zone,chat_enabled=chat_enabled or core is not None,
                      visual_enabled=visual_enabled or core is not None,core=core)
            while True:
                deadline=time.monotonic()+IDLE_SECONDS
                if s.voice_deadline is not None:
                    deadline=min(deadline,s.voice_deadline)
                if s.chat_deadline is not None:
                    deadline=min(deadline,s.chat_deadline)
                kind,seq,body=receive(conn,deadline)
                response=s.handle(kind,seq,body)
                remaining=deadline-time.monotonic()
                if remaining<=0:
                    return
                conn.settimeout(remaining)
                conn.sendall(response)
                if s.close_after_reply:
                    return
    except (OSError,ValueError,EOFError):
        return
    finally:
        released=False
        try:
            if core:
                core.close()
            released=True
        except (OSError,subprocess.SubprocessError):
            # Do not admit a new job under this identity if a child could
            # not be killed/reaped; operator restart required.
            print("EDL1 Core job cleanup failed; device quarantined",flush=True)
        finally:
            raw.close()
            if claimed is not None and released:
                with lock:
                    active.discard(claimed)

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
    p.add_argument("--visual-lab",action="store_true",help="enable synthetic images/charts with --chat-lab")
    p.add_argument("--chat-lab",action="store_true",help="enable synthetic chat only")
    p.add_argument("--core-chat-lab",metavar="PRIVATE_CONFIG",help="opt-in Core conversation over loopback tunnel; mutually exclusive with synthetic chat")
    p.add_argument("--timezone",default="Europe/Paris")
    a=p.parse_args()
    if a.visual_lab and not a.chat_lab:p.error("--visual-lab requires --chat-lab")
    if a.core_chat_lab and (a.chat_lab or a.visual_lab or a.isolated_lab or a.bind!="127.0.0.1"):
        p.error("Core lab is loopback-only, separate from synthetic chat")
    core_devices=None
    if a.core_chat_lab:
        try:
            core_devices=load_config(a.core_chat_lab)
        except (OSError,ValueError,TypeError):
            p.error("invalid private Core lab configuration")
        if set(core_devices)!=set(x.hex() for x in a.allow_client_sha256) or len(a.allow_client_sha256)!=len(core_devices):
            p.error("certificate allowlist must exactly match Core device mappings")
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
    active=set();lock=threading.Lock()
    def worker(raw):
        try:
            serve_client(raw,ctx,a.allow_client_sha256,zone,a.chat_lab,a.visual_lab,core_devices,active,lock)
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
