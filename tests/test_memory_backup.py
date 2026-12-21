#!/usr/bin/python3
"""Tests hors matériel de la sauvegarde Memory-engine (virsh et borg simulés).
Lancement : python3 -m unittest tests/test_memory_backup.py
"""
import datetime as dt, hashlib, importlib.util, json, os, pathlib, subprocess
import tempfile, textwrap, unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent / "deployment" / "x399" / "memory-backup"
BACKUP = ROOT / "eidolon-memory-backup"
RESTORE = ROOT / "eidolon-memory-restore-test"

FAKE_VIRSH = r'''#!/usr/bin/env bash
# virsh simulé : l'état (disque courant, overlay) vit dans $FAKE/state
S=$FAKE/state; mkdir -p "$S"; [ -f "$S/src" ] || echo "$FAKE/images/Memory-engine.qcow2" > "$S/src"
echo "virsh $*" >> "$FAKE/calls"
case "$1" in
  domstate) cat "$S/domstate" 2>/dev/null || echo running ;;
  domblklist) echo " Type   Device   Target   Source"; echo "---"
              echo " file   disk     vda      $(cat "$S/src")"
              echo " file   cdrom    hda      $FAKE/images/seed.iso" ;;
  dumpxml) echo "<domain type='kvm'><name>Memory-engine</name></domain>" ;;
  snapshot-create-as)
    quiesce=no; file=""
    for a in "$@"; do [ "$a" = --quiesce ] && quiesce=yes
      case "$a" in vda,file=*) file=${a#vda,file=};; esac; done
    if [ "$quiesce" = yes ] && [ -e "$S/no_quiesce" ]; then echo "error: guest agent" >&2; exit 1; fi
    : > "$file"; echo "$file" > "$S/src" ;;
  blockcommit) [ -e "$S/commit_fails" ] && { echo "error: commit" >&2; exit 1; }
               echo "$FAKE/images/Memory-engine.qcow2" > "$S/src" ;;
  *) exit 0 ;;
esac
'''

FAKE_BORG = r'''#!/usr/bin/env bash
# borg simulé : une archive = un dossier $FAKE/repo/<nom> avec les chemins complets
echo "borg $*" >> "$FAKE/calls"
R=$FAKE/repo; mkdir -p "$R"
case "$1" in
  info) [ -e "$FAKE/state/repo_down" ] && exit 2
        if [ "${2:-}" = --json ]; then
          n=${3#::}; s=$(du -sb "$R/$n" | cut -f1); echo "{\"archives\":[{\"stats\":{\"original_size\":$s}}]}"
        fi ;;
  create) shift; while [ "${1#--}" != "$1" ]; do [ "$1" = --compression ] && shift; shift; done
          name=${1#::}; shift; mkdir -p "$R/$name"
          for f in "$@"; do mkdir -p "$R/$name$(dirname "$f")"; cp "$f" "$R/$name$f"; done ;;
  list) ls "$R" | sort | tail -1 ;;
  extract) n=${2#::}; cp -a "$R/$n/." . ;;
esac
'''


def write_bin(d, name, body):
    p = pathlib.Path(d) / name
    p.write_text(body)
    p.chmod(0o755)
    return str(p)


class BackupTests(unittest.TestCase):
    def setUp(self):
        self.d = pathlib.Path(tempfile.mkdtemp())
        (self.d / "images").mkdir()
        self.img = self.d / "images" / "Memory-engine.qcow2"
        self.img.write_bytes(os.urandom(4096))
        bins = self.d / "bin"; bins.mkdir()
        write_bin(bins, "virsh", FAKE_VIRSH)
        write_bin(bins, "borg", FAKE_BORG)
        write_bin(bins, "qemu-img", "#!/bin/sh\n[ -e \"$FAKE/state/qemu_bad\" ] && exit 2; exit 0\n")
        write_bin(bins, "virt-xml-validate", "#!/bin/sh\nexit 0\n")
        conf = self.d / "backup.conf"
        conf.write_text(textwrap.dedent(f"""\
            STATE_DIR={self.d}/statedir
            SCRATCH_ROOT={self.d}/scratch
            ALERTS={self.d}/alerts.jsonl
            BORG_REPO=fake
        """))
        self.env = {**os.environ, "FAKE": str(self.d), "EIDOLON_MEMORY_BACKUP_CONF": str(conf),
                    "VIRSH": str(bins / "virsh"), "BORG": str(bins / "borg"),
                    "QEMU_IMG": str(bins / "qemu-img"),
                    "VIRT_XML_VALIDATE": str(bins / "virt-xml-validate")}
        (self.d / "state").mkdir()

    def run_script(self, script, *args):
        return subprocess.run(["bash", str(script), *args], env=self.env,
                              capture_output=True, text=True)

    def flag(self, name):
        (self.d / "state" / name).touch()

    def alerts(self):
        p = self.d / "alerts.jsonl"
        return [json.loads(l)["event"] for l in p.read_text().splitlines()] if p.exists() else []

    def current_src(self):
        return (self.d / "state" / "src").read_text().strip()

    def overlays(self):
        return sorted(p.name for p in (self.d / "images").glob(".backup-overlay-*"))

    def test_happy_path_quiesced_and_back_on_base(self):
        r = self.run_script(BACKUP)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self.current_src(), str(self.img))
        self.assertEqual(self.overlays(), [])
        ok = json.loads((self.d / "statedir" / "last-success.json").read_text())
        self.assertEqual(ok["consistency"], "quiesced")
        self.assertEqual(ok["sha256"], hashlib.sha256(self.img.read_bytes()).hexdigest())
        self.assertEqual(self.alerts(), [])
        calls = (self.d / "calls").read_text()
        self.assertIn("--quiesce", calls)
        self.assertIn("hda,snapshot=no", calls)
        self.assertLess(calls.index("borg create"), calls.index("virsh blockcommit"))

    def test_quiesce_refused_aborts_without_touching_vm(self):
        self.flag("no_quiesce")
        r = self.run_script(BACKUP)
        self.assertEqual(r.returncode, 5)
        self.assertEqual(self.current_src(), str(self.img))
        self.assertNotIn("borg create", (self.d / "calls").read_text())
        self.assertIn("backup_failed", self.alerts())

    def test_quiesce_refused_crash_consistent_when_allowed(self):
        self.flag("no_quiesce")
        with open(self.env["EIDOLON_MEMORY_BACKUP_CONF"], "a") as f:
            f.write("ALLOW_CRASH_CONSISTENT=yes\n")
        r = self.run_script(BACKUP)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("backup_not_quiesced", self.alerts())
        self.assertEqual(self.current_src(), str(self.img))

    def test_commit_failure_keeps_overlay_and_alerts(self):
        self.flag("commit_fails")
        r = self.run_script(BACKUP)
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual(len(self.overlays()), 1)  # écritures récentes conservées
        self.assertIn("backup_commit_failed", self.alerts())
        self.assertFalse((self.d / "statedir" / "last-success.json").exists())

    def test_repo_unreachable_no_snapshot(self):
        self.flag("repo_down")
        r = self.run_script(BACKUP)
        self.assertEqual(r.returncode, 4)
        self.assertNotIn("snapshot-create-as", (self.d / "calls").read_text())

    def test_refuses_when_previous_overlay_active(self):
        (self.d / "state" / "src").write_text(str(self.d / "images" / ".backup-overlay-old.qcow2") + "\n")
        (self.d / "images" / ".backup-overlay-old.qcow2").touch()
        r = self.run_script(BACKUP)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("backup_overlay_left", self.alerts())

    def test_dry_run_changes_nothing(self):
        r = self.run_script(BACKUP, "--dry-run")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        calls = (self.d / "calls").read_text()
        self.assertNotIn("snapshot-create-as", calls)
        self.assertNotIn("borg create", calls)

    def test_restore_roundtrip_and_tamper_detection(self):
        self.assertEqual(self.run_script(BACKUP).returncode, 0)
        r = self.run_script(RESTORE)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        res = json.loads((self.d / "statedir" / "last-restore-test.json").read_text())
        self.assertEqual(res["result"], "ok")
        self.assertEqual(list((self.d / "scratch").iterdir()), [])  # dossier jetable nettoyé
        # Altération de l'image dans l'archive : le test doit échouer.
        arch = next((self.d / "repo").iterdir())
        img = next(arch.rglob("Memory-engine.qcow2"))
        img.write_bytes(b"corrompu")
        r = self.run_script(RESTORE)
        self.assertEqual(r.returncode, 1)
        self.assertIn("restore_test_failed", self.alerts())

    def test_restore_detects_qemu_img_errors(self):
        self.assertEqual(self.run_script(BACKUP).returncode, 0)
        self.flag("qemu_bad")
        self.assertEqual(self.run_script(RESTORE).returncode, 1)


spec = importlib.util.spec_from_file_location("chk", ROOT / "eidolon-memory-backup-check.py")
chk = importlib.util.module_from_spec(spec); spec.loader.exec_module(chk)


class FreshnessTests(unittest.TestCase):
    def test_grace_after_boot(self):
        self.assertEqual(chk.evaluate(None, None, uptime=1, max_backup=36, max_restore=192, grace=2), [])

    def test_stale_and_never(self):
        p = chk.evaluate(40, None, uptime=5, max_backup=36, max_restore=192, grace=2)
        self.assertEqual([e for e, _ in p], ["backup_stale", "restore_test_stale"])

    def test_transitions_only(self):
        d = pathlib.Path(tempfile.mkdtemp())
        up = d / "uptime"; up.write_text("36000 0\n")
        args = ["--state", str(d), "--alerts", str(d / "a.jsonl"), "--uptime-file", str(up)]
        self.assertEqual(chk.main(args), 1)
        self.assertEqual(chk.main(args), 1)
        lines = (d / "a.jsonl").read_text().splitlines()
        self.assertEqual(len(lines), 2)  # pas de répétition au 2e passage
        now = dt.datetime.now(dt.timezone.utc).isoformat()
        (d / "last-success.json").write_text(json.dumps({"last_success": now}))
        (d / "last-restore-test.json").write_text(json.dumps({"last_restore_test": now}))
        self.assertEqual(chk.main(args), 0)
        events = [json.loads(l)["event"] for l in (d / "a.jsonl").read_text().splitlines()]
        self.assertEqual(sorted(events[2:]), ["backup_ok", "restore_test_ok"])


if __name__ == "__main__":
    unittest.main()
