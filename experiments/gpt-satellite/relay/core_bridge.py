"""Eidolon Panel OS -> Core conversation API, isolated laboratory only.

The parent EDL1 server has one job per authenticated session. A disposable
child performs ONLY session_status/open/turn on a fixed loopback SSH tunnel.
No connection to a URL supplied by a tablet, no command routes, no retries.
The child receives no secret via argv; the per-device token file stays on Pi.
"""
import base64
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import secrets
import signal
import stat
import subprocess
import sys
import time

PROTOCOL = "eidolon-conversation-api/1"
TURN_PROTOCOL = "eidolon-conversation-turn/1"
REPLY_PROTOCOL = "eidolon-conversation-reply/1"
MAX_HTTP = 262144
MAX_PACKET = 4096
MAX_ANSWER = 2048
JOB_SECONDS = 90
MAX_TURNS = 16
ROUTES = frozenset(("session_status", "open", "turn"))
ID = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,79}")
STORE = re.compile(r"s-[0-9a-f]{32}")
CONVERSATION = re.compile(r"c-[0-9a-f]{32}")
TURN = re.compile(r"t-[0-9a-f]{32}")
SHA = re.compile(r"[0-9a-f]{64}")
TOKEN = re.compile(r"ecc_[A-Za-z0-9_-]{43}")
TEXT_UNCERTAIN = "Core (labo) : réponse non confirmée. Ne pas renvoyer automatiquement."
TEXT_RECONNECT = "Nouvelle conversation à la prochaine question. Reconnexion automatique."
TEXT_UNAVAILABLE = "Core (labo) : indisponible ou identité refusée. Aucun envoi de question confirmé."

class BridgeError(ValueError):
    pass

def json_bytes(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True,
                      separators=(",", ":"), allow_nan=False).encode("utf-8")

def strict_json(data):
    def pairs(items):
        d = {}
        for k, v in items:
            if k in d:
                raise BridgeError("duplicate key")
            d[k] = v
        return d
    def reject(_):
        raise BridgeError("nonfinite")
    value = json.loads(data.decode("utf-8"), object_pairs_hook=pairs, parse_constant=reject)
    if type(value) is not dict:
        raise BridgeError("expected object")
    return value

def matches(pattern, value):
    return isinstance(value, str) and pattern.fullmatch(value) is not None

def private_read(path, limit):
    if not isinstance(path, str) or not os.path.isabs(path) or len(path) > 512:
        raise BridgeError("private path")
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC)
    with os.fdopen(fd, "rb") as f:
        s = os.fstat(f.fileno())
        if not stat.S_ISREG(s.st_mode) or s.st_uid != os.geteuid() or stat.S_IMODE(s.st_mode) not in (0o400, 0o600):
            raise BridgeError("private file permissions")
        data = f.read(limit + 1)
    if len(data) > limit:
        raise BridgeError("private file too large")
    return data

def load_config(path):
    d = strict_json(private_read(path, 16384))
    if (set(d) != {"port", "core_port", "store_id", "devices"} or
        any(type(d[k]) is not int or not 1 <= d[k] <= 65535 for k in ("port","core_port")) or
        not matches(STORE, d["store_id"])):
        raise BridgeError("configuration")
    if type(d["devices"]) is not list or not 1 <= len(d["devices"]) <= 4:
        raise BridgeError("devices")
    result, clients, paths = {}, set(), set()
    for dev in d["devices"]:
        if type(dev) is not dict or set(dev) != {"cert_sha256", "client_id", "actor", "profile_id", "token_file"}:
            raise BridgeError("device fields")
        f = dev["cert_sha256"]
        # Null profile is reserved for an isolated Core without profile services.
        if (not matches(SHA, f) or not matches(ID, dev["client_id"]) or
            not matches(ID, dev["actor"]) or
            (dev["profile_id"] is not None and not matches(ID, dev["profile_id"]))):
            raise BridgeError("device identity")
        path = dev["token_file"]
        secret = private_read(path, 128).decode("ascii").removesuffix("\n")
        if not matches(TOKEN, secret):
            raise BridgeError("invalid credential file")
        if f in result or dev["client_id"] in clients or os.path.realpath(path) in paths:
            raise BridgeError("duplicate device")
        clients.add(dev["client_id"]); paths.add(os.path.realpath(path))
        result[f] = {**dev, "port": d["port"], "core_port": d["core_port"], "store_id": d["store_id"]}
    return result

def digest(value):
    return hashlib.sha256(json_bytes(value)).hexdigest()

def bounded_text(text):
    if not isinstance(text, str) or len(text) > 4000:
        raise BridgeError("model text")
    safe = []
    for c in text:
        v = ord(c)
        if c == "\t":
            safe.append(" ")
        elif c == "\r":
            safe.append("\n")
        elif ((v < 32 and v != 10) or 127 <= v <= 159 or
              v in (0x061c, 0x200e, 0x200f) or 0x202a <= v <= 0x202e or
              0x2066 <= v <= 0x2069 or 0xd800 <= v <= 0xdfff):
            safe.append("?")
        else:
            safe.append(c)
    data = "".join(safe).encode("utf-8")
    if len(data) > MAX_ANSWER:
        suffix = b"\n[Reponse tronquee sur la tablette.]"
        data = data[:MAX_ANSWER-len(suffix)].decode("utf-8","ignore").encode("utf-8")+suffix
    return data

class CoreHTTP:
    def __init__(self, principal, deadline):
        self.principal, self.deadline = principal, deadline
        self.token = private_read(principal["token_file"], 128).decode("ascii").removesuffix("\n")
        if not matches(TOKEN, self.token):
            raise BridgeError("credential")

    def post(self, route, data):
        if route not in ROUTES:
            raise BridgeError("route forbidden")
        remaining = self.deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("deadline")
        # No proxy, redirects, DNS, arbitrary host or plain LAN HTTP.
        # Parent watchdog covers e.g. slow HTTP headers that evade socket idle timeout.
        conn = http.client.HTTPConnection("127.0.0.1", self.principal["port"], timeout=remaining)
        try:
            conn.request("POST", "/v1/conversations/" + route, body=json_bytes(data),
                         headers={"Authorization": "Bearer " + self.token,
                                  "Host": "127.0.0.1:" + str(self.principal["core_port"]),
                                  "Content-Type": "application/json",
                                  "Accept": "application/json", "Connection": "close"})
            response = conn.getresponse()
            if response.status != 200 or response.getheader("Content-Type","").split(";")[0].strip().lower() != "application/json":
                raise BridgeError("core HTTP error")
            if response.getheader("Transfer-Encoding") is not None:
                raise BridgeError("transfer encoding")
            lengths = response.headers.get_all("Content-Length", [])
            if len(lengths) != 1 or not lengths[0].isdigit() or not 1 <= int(lengths[0]) <= MAX_HTTP:
                raise BridgeError("response length")
            expected = int(lengths[0])
            raw = response.read(expected)
            if len(raw) != expected or time.monotonic() >= self.deadline:
                raise BridgeError("truncation/deadline")
            return strict_json(raw)
        finally:
            conn.close()

def validate_status(status,p):
    if (status.get("client_id") != p["client_id"] or status.get("actor") != p["actor"] or
        "profile_id" not in status or status["profile_id"] != p["profile_id"] or
        status.get("authentication") != "paired_key" or status.get("other_profiles_disclosed") is not False):
        raise BridgeError("identity/profile refused")

def validate_open(opened,p,prior):
    if (opened.get("protocol") != PROTOCOL or opened.get("client_id") != p["client_id"] or
        opened.get("actor") != p["actor"] or opened.get("store_id") != p["store_id"] or
        not matches(CONVERSATION,opened.get("conversation_id")) or
        type(opened.get("created")) is not bool or
        (prior is not None and (opened["conversation_id"] != prior or opened["created"]))):
        raise BridgeError("wrong identity/store/conversation")
    return opened["conversation_id"]

def format_reply(value,p,conv,key,prompt,seq,previous):
    if value.get("protocol") != PROTOCOL or value.get("pending") is not False:
        raise BridgeError("pending or wrong API")
    t, r = value.get("turn"), value.get("reply")
    if not isinstance(t, dict) or not isinstance(r, dict):
        raise BridgeError("turn/reply")
    turn_digest = digest(t)
    if (t.get("protocol") != TURN_PROTOCOL or t.get("store_id") != p["store_id"] or
        t.get("client_id") != p["client_id"] or t.get("conversation_id") != conv or
        t.get("client_turn_key") != key or t.get("role") != "user" or t.get("text") != prompt or
        type(t.get("sequence")) is not int or t["sequence"] != seq or
        "previous_turn_sha256" not in t or t["previous_turn_sha256"] != previous or
        not matches(TURN, t.get("turn_id")) or
        r.get("protocol") != REPLY_PROTOCOL or r.get("store_id") != p["store_id"] or
        r.get("conversation_id") != conv or r.get("in_reply_to") != t["turn_id"] or
        r.get("turn_sha256") != turn_digest or r.get("authorizes_execution") is not False or
        r.get("model_text_is_evidence") is not False):
        raise BridgeError("response binding")
    kind = r.get("kind")
    if kind == "PROPOSAL":
        # Neither proposal body nor approval token/target/path is relayed.
        answer = "Core (labo) : proposition reçue. Aucune action exécutée. Validation uniquement dans le client Core."
    elif kind == "UNAVAILABLE":
        answer = "Core (labo) : modèle ou service indisponible. Aucune action exécutée."
    elif kind in ("ANSWER", "CLARIFICATION", "OUT_OF_SCOPE"):
        if r.get("proposal") is not None or r.get("proposal_sha256") is not None:
            raise BridgeError("unexpected proposal")
        text = r.get("model_text")
        if not isinstance(text, str) or not text.strip():
            raise BridgeError("empty text")
        text = bounded_text(text).decode("utf-8")
        prefix = {"ANSWER":"Core (labo) : ", "CLARIFICATION":"Core (labo) - précision : ",
                  "OUT_OF_SCOPE":"Core (labo) - hors périmètre : "}[kind]
        answer = prefix + text
    else:
        raise BridgeError("unknown reply kind")
    return {"ok": True, "conversation":conv,"sequence":seq,"previous":turn_digest,
            "answer": base64.b64encode(bounded_text(answer)).decode("ascii")}

def worker(request):
    """No automatic retry. Open is idempotent per TLS session. Before a turn,
    recheck principal/profile/store; the Core call may persist a conversation."""
    sent = False
    try:
        p = request["principal"]
        client = CoreHTTP(p, time.monotonic()+JOB_SECONDS)
        validate_status(client.post("session_status",{}),p)
        opened = client.post("open",{"client_key":request["session_key"]})
        conv = validate_open(opened,p,request["conversation"])
        sent = True  # conservative, even a failed connect is treated as uncertain
        result = client.post("turn",{"conversation_id":conv,"client_turn_key":request["turn_key"],"text":request["prompt"]})
        return format_reply(result,p,conv,request["turn_key"],request["prompt"],request["sequence"],request["previous"])
    except (OSError, ValueError, UnicodeError, KeyError, TypeError, RecursionError, http.client.HTTPException):
        return {"ok":False,"answer":base64.b64encode((TEXT_UNCERTAIN if sent else TEXT_UNAVAILABLE).encode()).decode("ascii")}

class CoreJob:
    """One bounded child; payloads are shorter than the minimum Linux PIPE_BUF.
    A child never inherits the EDL1 socket. Only local trusted code writes
    stdout, capped at MAX_PACKET; no Core response ever goes directly to stdout.
    """
    def __init__(self, now):
        self.deadline = now + JOB_SECONDS
        self.process = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "--worker"],
                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, close_fds=True)

    def send(self, request):
        data = json_bytes(request)
        if len(data) >= MAX_PACKET:
            raise BridgeError("job too large")
        if self.process.stdin.write(data) != len(data):
            raise BridgeError("job input")
        self.process.stdin.close()

    def abort(self):
        if self.process.poll() is None:
            self.process.kill()

    def close(self):
        # Only the session teardown may wait for a live child.
        try:
            self.abort()
            self.process.wait(timeout=1)
        finally:
            self.close_pipes()

    def close_pipes(self):
        if self.process.stdin and not self.process.stdin.closed:
            self.process.stdin.close()
        if self.process.stdout and not self.process.stdout.closed:
            self.process.stdout.close()

    def poll(self, now):
        if now >= self.deadline:
            self.abort()
            return {"ok":False,"answer":TEXT_UNCERTAIN.encode()}
        rc = self.process.poll()
        if rc is None:
            return None
        try:
            raw = self.process.stdout.read(MAX_PACKET)
            if rc or not raw or len(raw) >= MAX_PACKET:
                raise BridgeError("job failed")
            result = strict_json(raw)
            answer = base64.b64decode(result["answer"],validate=True)
            if not 1 <= len(answer) <= MAX_ANSWER or bounded_text(answer.decode("utf-8")) != answer:
                raise BridgeError("job answer")
            if result.get("ok") is True:
                if (set(result) != {"ok","conversation","sequence","previous","answer"} or
                    not matches(CONVERSATION,result["conversation"]) or not matches(SHA,result["previous"]) or
                    type(result["sequence"]) is not int):
                    raise BridgeError("job metadata")
            elif result.get("ok") is not False or set(result) != {"ok","answer"}:
                raise BridgeError("job error")
            result["answer"] = answer
            return result
        except (ValueError,TypeError,KeyError,UnicodeError):
            return {"ok":False,"answer":TEXT_UNCERTAIN.encode()}

class CoreConversation:
    def __init__(self, principal):
        self.principal = principal
        self.session_key = "panel-" + secrets.token_hex(16)
        self.conversation = None
        self.sequence = 0
        self.previous = None
        self.job = None
        self.blocked = False

    @property
    def retire(self):
        return self.blocked or self.sequence >= MAX_TURNS

    def final_notice(self, answer):
        if not self.retire:
            return answer
        notice = ("\n" + TEXT_RECONNECT).encode()
        if len(answer)+len(notice) > MAX_ANSWER:
            suffix=b"\n[Reponse tronquee sur la tablette.]"
            answer=answer[:MAX_ANSWER-len(notice)-len(suffix)].decode("utf-8","ignore").encode()+suffix
        return answer+notice

    def start(self,prompt,now):
        if self.job or self.retire:
            return self.final_notice("Core (labo) : session terminée.".encode())
        request = {"principal":self.principal,"session_key":self.session_key,
                   "conversation":self.conversation,"sequence":self.sequence+1,
                   "previous":self.previous,"turn_key":"turn-"+secrets.token_hex(16),"prompt":prompt}
        try:
            # Keep ownership even when sending to the child fails.
            self.job = CoreJob(now)
            self.job.send(request)
        except (OSError,ValueError,subprocess.SubprocessError):
            self.blocked = True
            return self.final_notice(TEXT_UNAVAILABLE.encode())
        return b""

    def poll(self,now):
        if not self.job:
            raise BridgeError("no job")
        try:
            result = self.job.poll(now)
            if result is None:
                return None
            # poll() reaps an exited child; do not wait here for a child
            # that did not exit after being killed. Retain it for teardown.
            if self.job.process.poll() is not None:
                self.job.close_pipes()
                self.job = None
        except (OSError,ValueError,subprocess.SubprocessError):
            result = {"ok":False,"answer":TEXT_UNCERTAIN.encode()}
        if result["ok"]:
            if result["sequence"] != self.sequence+1 or (self.conversation is not None and self.conversation != result["conversation"]):
                self.blocked = True
                return self.final_notice(TEXT_UNCERTAIN.encode())
            self.conversation = result["conversation"]
            self.sequence = result["sequence"]
            self.previous = result["previous"]
        else:
            # Result might have been persisted after timeout or disconnect.
            # Do not silently resume or replay a turn through a new job.
            self.blocked = True
        return self.final_notice(result["answer"])

    def close(self):
        if self.job:
            self.job.close()
            self.job = None

if __name__ == "__main__":
    if sys.argv[1:] != ["--worker"]:
        sys.exit(2)
    signal.signal(signal.SIGALRM, signal.SIG_DFL)
    signal.alarm(JOB_SECONDS)
    raw = sys.stdin.buffer.read(MAX_PACKET)
    if not 1 <= len(raw) < MAX_PACKET:
        sys.exit(2)
    try:
        out = json_bytes(worker(strict_json(raw)))
    except (ValueError,TypeError,RecursionError):
        sys.exit(2)
    if len(out) >= MAX_PACKET:
        sys.exit(2)
    sys.stdout.buffer.write(out)
