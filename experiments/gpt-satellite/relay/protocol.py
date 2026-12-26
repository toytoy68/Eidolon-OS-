"""LAB ONLY: length-prefixed UTF-8 JSON, one bounded frame at a time.
No production credentials, audio, camera, commands or backend APIs.
"""
import json
import re
import secrets
import struct
import time

VERSION = 0
MAX_FRAME = 16384
MAX_SEQ = 2**31 - 1
TOKEN = re.compile(r"[a-zA-Z0-9_-]{1,64}\Z")

class ProtocolError(ValueError):
    pass

def _unique_pairs(pairs):
    out = {}
    for key, value in pairs:
        if key in out:
            raise ProtocolError("duplicate key")
        out[key] = value
    return out

def _bad_constant(value):
    raise ProtocolError("nonfinite number")

def _validate_tree(obj, depth=0):
    if depth > 8:
        raise ProtocolError("nesting limit")
    if type(obj) is dict:
        if len(obj) > 32:
            raise ProtocolError("object limit")
        for key, value in obj.items():
            if len(key) > 64:
                raise ProtocolError("key limit")
            _validate_tree(value, depth + 1)
    elif type(obj) is list:
        if len(obj) > 32:
            raise ProtocolError("array limit")
        for value in obj:
            _validate_tree(value, depth + 1)
    elif type(obj) is str:
        if len(obj) > 256 or any(0xD800 <= ord(c) <= 0xDFFF for c in obj):
            raise ProtocolError("string limit or invalid Unicode")
    elif type(obj) is int:
        if not -MAX_SEQ <= obj <= MAX_SEQ:
            raise ProtocolError("integer limit")
    elif obj is not None and type(obj) is not bool:
        raise ProtocolError("unsupported scalar")

def decode(raw):
    try:
        msg = json.loads(raw.decode("utf-8"), object_pairs_hook=_unique_pairs,
                         parse_constant=_bad_constant)
        _validate_tree(msg)
    except (UnicodeError, ValueError, RecursionError) as exc:
        raise ProtocolError("invalid JSON/frame") from exc
    if type(msg) is not dict:
        raise ProtocolError("object required")
    return msg

def encode(msg):
    _validate_tree(msg)
    if type(msg) is not dict:
        raise ProtocolError("object required")
    raw = json.dumps(msg, ensure_ascii=True, separators=(",", ":"), allow_nan=False).encode("utf-8")
    if not 1 <= len(raw) <= MAX_FRAME:
        raise ProtocolError("frame size")
    return struct.pack(">I", len(raw)) + raw

def _read_exact(sock, n, *, eof_ok=False):
    data = bytearray()
    while len(data) < n:
        part = sock.recv(n - len(data))
        if not part:
            if eof_ok and not data:
                return None
            raise ProtocolError("truncated frame")
        data.extend(part)
    return bytes(data)

def receive(sock):
    header = _read_exact(sock, 4, eof_ok=True)
    if header is None:
        return None
    n = struct.unpack(">I", header)[0]
    if not 1 <= n <= MAX_FRAME:
        raise ProtocolError("frame size")
    return decode(_read_exact(sock, n))

def send(sock, msg):
    sock.sendall(encode(msg))

def token(value):
    return type(value) is str and TOKEN.fullmatch(value) is not None

def integer(value, low, high):
    return type(value) is int and low <= value <= high

def check_fields(msg, fields):
    if type(msg) is not dict or set(msg) != set(fields):
        raise ProtocolError("unknown or missing fields")

def envelope(msg, typ, fields):
    check_fields(msg, {"v", "type", "seq", "session", *fields})
    if type(msg["v"]) is not int or msg["v"] != VERSION or msg["type"] != typ:
        raise ProtocolError("version/type")
    if not integer(msg["seq"], 1, MAX_SEQ) or not token(msg["session"]):
        raise ProtocolError("sequence/session")

class RelaySession:
    """One synthetic session per connection. Serial request/response, no push."""
    def __init__(self, clock=time.monotonic):
        self.clock = clock
        self.session = None
        self.seq = 0
        self.capabilities = set()
        self.voice_deadline = None

    def close(self):
        self.session = None
        self.seq = 0
        self.voice_deadline = None
        self.capabilities = set()

    def reply(self, typ, **fields):
        return {"v": VERSION, "type": typ, "seq": self.seq, "session": self.session, **fields}

    def handle(self, msg):
        try:
            return self._handle(msg)
        except ProtocolError:
            self.close()
            raise

    def _handle(self, msg):
        _validate_tree(msg)
        if self.session is None:
            check_fields(msg, {"v", "type", "device", "capabilities"})
            caps = msg["capabilities"]
            if (type(msg["v"]) is not int or msg["v"] != VERSION or msg["type"] != "hello"
                    or not token(msg["device"]) or type(caps) is not list
                    or any(type(c) is not str for c in caps)
                    or len(caps) != len(set(caps)) or "display" not in caps
                    or not set(caps) <= {"display", "voice"}):
                raise ProtocolError("hello")
            self.session = secrets.token_hex(16)   # lab correlation, NOT authentication
            self.capabilities = set(caps)
            return self.reply("welcome", capabilities=sorted(self.capabilities), lab_only=True)
        typ = msg.get("type") if type(msg) is dict else None
        if typ not in ("snapshot.get", "ping", "voice.begin", "voice.end", "voice.cancel"):
            raise ProtocolError("message not allowed")
        envelope(msg, typ, set())
        if msg["session"] != self.session or msg["seq"] != self.seq + 1:
            raise ProtocolError("replay or sequence gap")
        self.seq = msg["seq"]
        now = self.clock()
        if self.voice_deadline is not None and now >= self.voice_deadline:
            self.voice_deadline = None
        if typ == "snapshot.get":
            return self.reply("dashboard.snapshot", synthetic=True, solar_w=1440,
                              house_w=350, battery_pct=68, alerts=0)
        if typ == "ping":
            return self.reply("pong")
        if "voice" not in self.capabilities:
            raise ProtocolError("voice capability required")
        if typ == "voice.begin":
            if self.voice_deadline is not None:
                raise ProtocolError("duplicate voice begin")
            self.voice_deadline = now + 15
            return self.reply("voice.ack", active=True)
        self.voice_deadline = None
        return self.reply("voice.ack", active=False)

class LabClient:
    """Lab state; native touch UI is separate, never triggered by relay responses."""
    def __init__(self, voice=False, clock=time.monotonic):
        self.capabilities = ["display"] + (["voice"] if voice else [])
        self.clock = clock
        self.session = None
        self.seq = 0
        self.pending = None
        self.snapshot = None
        self.received_at = None
        self.local_pressed = False
        self.press_deadline = None

    def disconnect(self):
        self.session = None
        self.seq = 0
        self.pending = None
        self.local_pressed = False
        self.press_deadline = None

    def hello(self):
        self.disconnect()
        self.snapshot = None  # never carry a snapshot into a new session
        self.received_at = None
        self.pending = "welcome"
        return {"v": VERSION, "type": "hello", "device": "synthetic-panel",
                "capabilities": self.capabilities[:]}

    def expire(self):
        if self.local_pressed and self.clock() >= self.press_deadline:
            self.disconnect()  # close transport externally; no ambiguous active session
            return True
        return False

    def request(self, typ):
        if self.expire() or not self.session or self.pending:
            raise ProtocolError("not connected or pending")
        if typ not in ("snapshot.get", "ping", "voice.begin", "voice.end", "voice.cancel"):
            raise ProtocolError("unsupported request")
        if typ == "voice.begin" and not self.local_pressed:
            raise ProtocolError("requires local press")
        if self.seq >= MAX_SEQ:
            self.disconnect()
            raise ProtocolError("sequence exhausted")
        self.seq += 1
        self.pending = {"snapshot.get":"dashboard.snapshot", "ping":"pong"}.get(typ, "voice.ack")
        return {"v": VERSION, "type": typ, "seq": self.seq, "session": self.session}

    def local_touch(self, down):
        if self.expire():
            raise ProtocolError("voice timeout")
        if "voice" not in self.capabilities or not self.session:
            raise ProtocolError("voice not available")
        if self.pending:
            # Release before ack must stop immediately and abandon the session.
            self.disconnect()
            raise ProtocolError("touch during pending request: disconnect")
        if down:
            if self.local_pressed:
                raise ProtocolError("duplicate press")
            self.local_pressed = True
            self.press_deadline = self.clock() + 15
            return self.request("voice.begin")
        if not self.local_pressed:
            return None
        self.local_pressed = False
        self.press_deadline = None
        return self.request("voice.end")

    def accept(self, msg):
        try:
            if self.expire():
                raise ProtocolError("voice timeout")
            return self._accept(msg)
        except ProtocolError:
            self.disconnect()
            raise

    def _accept(self, msg):
        if not self.pending or type(msg) is not dict or msg.get("type") != self.pending:
            raise ProtocolError("unsolicited or unexpected response")
        if self.pending == "welcome":
            check_fields(msg, {"v","type","seq","session","capabilities","lab_only"})
            if (type(msg["v"]) is not int or msg["v"] != 0 or type(msg["seq"]) is not int
                    or msg["seq"] != 0 or not token(msg["session"]) or msg["lab_only"] is not True
                    or msg["capabilities"] != sorted(self.capabilities)):
                raise ProtocolError("welcome")
            self.session = msg["session"]
        else:
            fields = {"dashboard.snapshot":{"synthetic","solar_w","house_w","battery_pct","alerts"},
                      "pong":set(),"voice.ack":{"active"}}[self.pending]
            envelope(msg, self.pending, fields)
            if msg["session"] != self.session or msg["seq"] != self.seq:
                raise ProtocolError("response correlation")
            if self.pending == "dashboard.snapshot":
                if msg["synthetic"] is not True or not all(integer(msg[k],0,m) for k,m in
                   (("solar_w",99999),("house_w",99999),("battery_pct",100),("alerts",99))):
                    raise ProtocolError("snapshot values")
                self.snapshot = {k:msg[k] for k in ("solar_w","house_w","battery_pct","alerts")}
                self.received_at = self.clock()
            elif self.pending == "voice.ack":
                if type(msg["active"]) is not bool or msg["active"] != self.local_pressed:
                    raise ProtocolError("voice acknowledgement inconsistent with local input")
        self.pending = None

    def view(self):
        age = int(max(0,self.clock()-self.received_at)*1000) if self.received_at is not None else 0
        return {"connected":self.session is not None, "fresh":self.session is not None and
                self.snapshot is not None and age<10000, "snapshot":self.snapshot, "age_ms":age}
