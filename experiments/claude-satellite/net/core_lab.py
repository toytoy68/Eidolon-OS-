#!/usr/bin/env python3
"""core_lab.py — Core ÉPHÉMÈRE de laboratoire pour qualifier le parcours CHAT
tablette → travailleur → passerelle de GPT → API Core (Claude, 20/12/2026).

Reprend la recette du banc de GPT (tests/core_contract_integration.py) :
VRAI code ConversationServer du Core (CORE_SRC, commit vérifié par l'appelant),
Store vierge dans un dossier temporaire, modèle SIMULÉ, transfert TCP loopback
à ports distincts (représente le tunnel SSH), appairage d'un client dédié par
certificat de tablette, jeton 0600, configuration 0600, puis pi_relay.py de
GPT (non modifié) avec --core-chat-lab. Aucun Pi, aucun Core en service.

Modèle simulé, déclencheurs (tout le reste : SimulatedDialogueModel) :
  « Patiente »  : répond après 6 s (WAIT prolongé, mesure de fluidité)
  « Coupure »   : coupe le « tunnel » 0,5 s après réception, répond 2 s plus tard
                  (réponse enregistrée par le Core mais perdue pour la tablette),
                  puis rétablit le tunnel (coupure ponctuelle)
Usage : core_lab.py CORE_SRC GPT_DIR WORKDIR TABLET_CERT
Écrit « PRÊT PORT » sur stdout ; à SIGTERM, écrit le bilan du Store :
  BILAN conversations=N tours=N missions=N"""
import hashlib, json, os, select, signal, socket, socketserver, ssl, subprocess, sys, threading, time

core_src, gpt, work, tablet_cert = sys.argv[1:5]
sys.path[:0] = [core_src, os.path.join(gpt, "relay")]
from eidolon_core import conversation_api as api
from eidolon_core.client_credentials import ClientCredentials
from eidolon_core.conversation_store import ConversationStore
from eidolon_core.dialogue import SimulatedDialogueModel
from eidolon_core.diagnostics import synthetic_runtime
from eidolon_core.store import Store
import core_bridge as b

cut = threading.Event()
runtime = synthetic_runtime(Store(os.path.join(work, "core-state")))
store = ConversationStore(runtime.store, create=True)
creds = ClientCredentials(runtime.store, create=True)

class LabModel(SimulatedDialogueModel):
    def reply(self, text, *a, **k):
        if "Patiente" in text:
            time.sleep(6)
        if "Coupure" in text:
            time.sleep(0.5); cut.set(); time.sleep(2); cut.clear()   # tunnel rétabli ensuite (coupure ponctuelle)
        return super().reply(text, *a, **k)

core_api = api.ConversationAPI(runtime, dialogue_model=LabModel(runtime.catalog))
core = api.ConversationServer(core_api)
threading.Thread(target=core.serve_forever, daemon=True).start()

class Forward(socketserver.BaseRequestHandler):   # « tunnel » : ports local et Core distincts
    def handle(self):
        if cut.is_set():
            return
        with socket.create_connection(("127.0.0.1", core.server_port), timeout=3) as up:
            peers = {self.request: up, up: self.request}
            while not cut.is_set():
                r, _, _ = select.select(list(peers), [], [], 0.1)
                for s in r:
                    d = s.recv(32768)
                    if not d:
                        return
                    peers[s].sendall(d)
fwd = socketserver.ThreadingTCPServer(("127.0.0.1", 0), Forward); fwd.daemon_threads = True
threading.Thread(target=fwd.serve_forever, daemon=True).start()

fp = hashlib.sha256(ssl.PEM_cert_to_DER_cert(open(tablet_cert).read())).hexdigest()
ident = creds.pair(client_id="panel-claude-lab", actor="panel-claude")
tok = os.path.join(work, "core-token"); open(tok, "w").write(ident["token"] + "\n"); os.chmod(tok, 0o600)
cfg = os.path.join(work, "core-bridge.json")
open(cfg, "wb").write(b.json_bytes({"port": fwd.server_address[1], "core_port": core.server_port, "store_id": store.store_id,
                                    "devices": [{"cert_sha256": fp, "client_id": ident["client_id"], "actor": ident["actor"],
                                                 "profile_id": None, "token_file": tok}]}))
os.chmod(cfg, 0o600)
relay = subprocess.Popen([sys.executable, os.path.join(gpt, "relay/pi_relay.py"), "--port", "0", "--core-chat-lab", cfg,
                          "--ca", os.path.join(work, "ca.crt"), "--cert", os.path.join(work, "eidolon-pi-lab.crt"),
                          "--key", os.path.join(work, "eidolon-pi-lab.key"), "--allow-client-sha256", fp],
                         stdout=subprocess.PIPE, text=True)
line = relay.stdout.readline().strip()
if not line.startswith("EDL1 LAB TLS 127.0.0.1:"):
    print("ÉCHEC relais Core", line, flush=True); relay.kill(); sys.exit(1)
print("PRÊT", line.rsplit(":", 1)[1], flush=True)

def bilan(*_):
    relay.terminate()
    try: relay.wait(3)
    except subprocess.TimeoutExpired: relay.kill()
    convs = store.recent("panel-claude-lab")
    turns = sum(len(store.page(c["conversation_id"])["items"]) for c in convs)
    with runtime.store.connection() as conn:
        missions = conn.execute("SELECT COUNT(*) FROM missions").fetchone()[0]
    kinds = [x["reply"]["kind"] for c in convs for x in store.page(c["conversation_id"])["items"]]
    print("BILAN conversations=%d tours=%d missions=%d types=%s" % (len(convs), turns, missions, ",".join(kinds)), flush=True)
    os._exit(0)
signal.signal(signal.SIGTERM, bilan)
while True:
    time.sleep(1)
