#!/usr/bin/python3
"""Tests hors matériel : garde de veille GPU, suivi ECC, états Darme.
Lancement : python3 -m unittest tests/test_x399_v100_guard.py
"""
import datetime as dt, importlib.util, json, os, pathlib, subprocess, sys
import tempfile, textwrap, unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent / "deployment" / "x399"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ecc = load("ecc", ROOT / "v100-ecc" / "eidolon-v100-ecc-check.py")
GUARD = ROOT / "gpu-sleep-guard" / "eidolon-gpu-sleep-guard"

def gpu_xml(vol_dbe=0, agg_dbe=80, ret_dbe=3, pending="No", ecc=True,
            bus="00000000:0C:00.0", name="Tesla V100-SXM2-32GB"):
    if not ecc:
        return (f'<gpu id="{bus}"><product_name>{name}</product_name>'
                '<ecc_errors><volatile><single_bit><total>N/A</total></single_bit>'
                '<double_bit><total>N/A</total></double_bit></volatile></ecc_errors>'
                '<retired_pages><double_bit_retirement><retired_count>N/A</retired_count>'
                '</double_bit_retirement></retired_pages></gpu>')
    return f"""<gpu id="{bus}"><product_name>{name}</product_name>
 <ecc_errors><volatile><single_bit><total>0</total></single_bit>
 <double_bit><device_memory>{vol_dbe}</device_memory><total>{vol_dbe}</total></double_bit></volatile>
 <aggregate><single_bit><total>0</total></single_bit>
 <double_bit><device_memory>{agg_dbe}</device_memory><total>{agg_dbe}</total></double_bit></aggregate></ecc_errors>
 <retired_pages><multiple_single_bit_retirement><retired_count>0</retired_count></multiple_single_bit_retirement>
 <double_bit_retirement><retired_count>{ret_dbe}</retired_count></double_bit_retirement>
 <pending_blacklist>{pending}</pending_blacklist><pending_retirement>No</pending_retirement></retired_pages>
 <temperature><gpu_temp>22 C</gpu_temp></temperature></gpu>"""


def smi_xml(*gpus):
    return "<?xml version=\"1.0\" ?><nvidia_smi_log>" + "".join(gpus) + "</nvidia_smi_log>\n"


RTX = gpu_xml(ecc=False, bus="00000000:0A:00.0", name="NVIDIA GeForce RTX 3050 Ti Laptop GPU")
V100_OK = gpu_xml()


def fake_bin(d, name, body):
    p = pathlib.Path(d) / name
    p.write_text("#!/bin/sh\n" + textwrap.dedent(body))
    p.chmod(0o755)
    return str(p)


class EccTests(unittest.TestCase):
    def run_check(self, d, output, *extra):
        smi = fake_bin(d, "smi", f"cat <<'EOF'\n{output}EOF\n")
        if not output.startswith("<?xml"):
            raise AssertionError("fixture XML attendue")
        return ecc.main(["--state", d, "--alerts", d + "/alerts.jsonl",
                         "--nvidia-smi", smi, *extra])

    def alerts(self, d):
        p = pathlib.Path(d, "alerts.jsonl")
        return [json.loads(l) for l in p.read_text().splitlines()] if p.exists() else []

    def test_rtx_ignored_baseline_quiet(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_check(d, smi_xml(RTX, V100_OK)), 0)
            self.assertEqual(self.alerts(d), [])
            st = json.loads(pathlib.Path(d, "last.json").read_text())
            self.assertEqual(list(st["gpus"]), ["00000000:0C:00.0"])

    def test_new_dbe_page_is_critical_once(self):
        with tempfile.TemporaryDirectory() as d:
            self.run_check(d, smi_xml(V100_OK))
            worse = smi_xml(gpu_xml(agg_dbe=81, ret_dbe=4, pending="Yes"))
            self.assertEqual(self.run_check(d, worse), 2)
            names = [a["event"] for a in self.alerts(d)]
            self.assertIn("gpu_pages_retired_dbe", names)
            self.assertIn("gpu_ecc_dbe_aggregate_increase", names)
            self.assertIn("gpu_page_retirement_pending", names)
            n = len(names)
            self.assertEqual(self.run_check(d, worse), 0)  # pas de répétition
            self.assertEqual(len(self.alerts(d)), n)

    def test_uncorrected_volatile(self):
        with tempfile.TemporaryDirectory() as d:
            bad = smi_xml(gpu_xml(vol_dbe=80))
            self.assertEqual(self.run_check(d, bad), 2)
            self.assertEqual(self.alerts(d)[0]["event"], "gpu_ecc_uncorrected")

    def test_unreadable(self):
        with tempfile.TemporaryDirectory() as d:
            smi = fake_bin(d, "smi", "echo 'NVIDIA-SMI has failed' >&2; exit 9\n")
            rc = ecc.main(["--state", d, "--alerts", d + "/alerts.jsonl",
                           "--nvidia-smi", smi])
            self.assertEqual(rc, 3)
            self.assertEqual(self.alerts(d)[0]["event"], "gpu_ecc_unreadable")


    def test_existing_aggregate_is_baseline_not_alert(self):
        # 80 DBE agrégées et 3 pages retirées le 21/12 : référence, pas d'alerte.
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_check(d, smi_xml(RTX, V100_OK)), 0)
            st = json.loads(pathlib.Path(d, "last.json").read_text())
            self.assertEqual(st["gpus"]["00000000:0C:00.0"]["aggregate_dbe"], 80)


    def test_real_x399_capture(self):
        # Capture réelle du 21/12/2026 18h58 (serial/uuid retirés).
        xml = (pathlib.Path(__file__).parent / "fixtures" / "x399-nvidia-smi-20261221.xml").read_text()
        gpus = ecc.parse_xml(xml)
        self.assertEqual(list(gpus), ["00000000:0C:00.0"])  # RTX sans ECC ignorée
        v = gpus["00000000:0C:00.0"]
        self.assertEqual((v["aggregate_dbe"], v["retired_dbe"], v["volatile_dbe"], v["pending"]),
                         (80, 3, 0, False))


class GuardTests(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.log = os.path.join(self.d, "calls")
        # systemctl factice : ollama actif tant qu'on ne l'a pas arrêté.
        fake_bin(self.d, "systemctl", f"""
            echo "$@" >> {self.log}
            case "$1" in
              is-active) [ ! -e {self.d}/stopped_ollama ] ;;
              stop) touch {self.d}/stopped_ollama ;;
              *) exit 0 ;;
            esac
        """)

    def run_guard(self, phase, smi_body):
        fake_bin(self.d, "nvidia-smi", smi_body)
        env = {**os.environ, "SYSTEMCTL": self.d + "/systemctl",
               "NVIDIA_SMI": self.d + "/nvidia-smi",
               "EIDOLON_GPU_SLEEP_GUARD_RUN": self.d + "/run",
               "EIDOLON_GPU_SLEEP_GUARD_CONF": self.d + "/none.conf"}
        conf = pathlib.Path(self.d, "none.conf")
        conf.write_text("RELEASE_TIMEOUT=2\n")
        return subprocess.run(["bash", str(GUARD), phase], env=env,
                              capture_output=True, text=True)

    def calls(self):
        return pathlib.Path(self.log).read_text().splitlines()

    def test_frees_gpu_then_allows_sleep_and_restarts_on_resume(self):
        smi = f"[ -e {self.d}/stopped_ollama ] || echo '13675, llama-server'\n"
        r = self.run_guard("pre", smi)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("stop ollama.service", self.calls())
        r = self.run_guard("post", "true\n")
        self.assertEqual(r.returncode, 0)
        self.assertIn("start --no-block ollama.service", self.calls())
        self.assertIn("start --no-block eidolon-v100-ecc-check.service", self.calls())

    def test_refuses_sleep_if_gpu_stays_busy(self):
        r = self.run_guard("pre", "echo '999, python3'\n")
        self.assertEqual(r.returncode, 1)
        self.assertIn("REFUS DE VEILLE", r.stdout)
        self.assertIn("start --no-block ollama.service", self.calls())

    def test_refuses_sleep_if_nvidia_smi_fails(self):
        r = self.run_guard("pre", "exit 6\n")
        self.assertEqual(r.returncode, 1)
        self.assertIn("nvidia-smi en erreur", r.stdout)


class PowerStateTests(unittest.TestCase):
    def setUp(self):
        self.d = pathlib.Path(tempfile.mkdtemp())
        os.environ["DARME_POWER_INTENTS"] = str(self.d / "intents.json")
        os.environ["DARME_POWER_CONFIG"] = str(self.d / "hosts.json")
        os.environ["DARME_POWER_STATE"] = str(self.d)
        self.ps = load("ps", ROOT / "darme-power-state" / "darme_power_state.py")
        self.cfg = dict(self.ps.DEFAULTS)
        self.t0 = dt.datetime(2026, 12, 21, 15, 51, tzinfo=dt.timezone.utc)

    def intent(self, state, minutes_ago=1, **kw):
        return {"state": state, "set_at": (self.t0 - dt.timedelta(minutes=minutes_ago)).isoformat(), **kw}

    def test_planned_off_is_blue_not_red(self):
        r = self.ps.classify({}, self.intent("off"), {"state": "available"}, False, self.t0, self.cfg)
        self.assertEqual(r["state"], "planned_off")

    def test_unplanned_needs_two_failures(self):
        r1 = self.ps.classify({}, None, {"state": "available"}, False, self.t0, self.cfg)
        self.assertEqual(r1["state"], "available")
        r2 = self.ps.classify({}, None, r1, False, self.t0, self.cfg)
        self.assertEqual(r2["state"], "abnormal")

    def test_waking_then_boot_timeout(self):
        r = self.ps.classify({}, self.intent("waking", 3), {}, False, self.t0, self.cfg)
        self.assertEqual(r["state"], "starting")
        r = self.ps.classify({}, self.intent("waking", 15), {}, False, self.t0, self.cfg)
        self.assertEqual((r["state"], r["reason"]), ("abnormal", "boot_timeout"))

    def test_intent_superseded_when_seen_up_later(self):
        prev = {"state": "available", "fail_count": 5,
                "last_available": (self.t0 - dt.timedelta(minutes=1)).isoformat()}
        r = self.ps.classify({}, self.intent("off", 60), prev, False, self.t0, self.cfg)
        self.assertEqual(r["state"], "abnormal")

    def test_expired_intent(self):
        it = self.intent("off", 120, expires_at=(self.t0 - dt.timedelta(minutes=5)).isoformat())
        r = self.ps.classify({}, it, {}, False, self.t0, self.cfg)
        self.assertEqual(r["reason"], "planned_off_expired")

    def test_check_and_require_available_end_to_end(self):
        (self.d / "hosts.json").write_text(json.dumps(
            {"hosts": {"truenas": {"address": "127.0.0.1", "port": 9}}}))
        self.ps.main(["intent", "set", "truenas", "off", "--by", "test"])
        self.assertEqual(self.ps.main(["check"]), 0)
        st = json.loads((self.d / "host-state.json").read_text())
        self.assertEqual(st["truenas"]["state"], "planned_off")
        self.assertEqual(self.ps.main(["require-available", "truenas"]), 1)
        alerts = [json.loads(l) for l in (self.d / "alerts.jsonl").read_text().splitlines()]
        self.assertEqual([a["severity"] for a in alerts], ["info"])  # pas d'alerte rouge


if __name__ == "__main__":
    unittest.main()
