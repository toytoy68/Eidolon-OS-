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

    def test_paused_or_unknown_state_refused(self):
        for st in ("paused", "in shutdown", ""):
            (self.d / "state" / "domstate").write_text(st + "\n")
            r = self.run_script(BACKUP)
            self.assertEqual(r.returncode, 6, (st, r.stdout + r.stderr))
            self.assertNotIn("snapshot-create-as", (self.d / "calls").read_text())
        self.assertIn("backup_vm_state_refused", self.alerts())

    def test_shut_off_is_cold_backup_without_snapshot(self):
        (self.d / "state" / "domstate").write_text("shut off\n")
        r = self.run_script(BACKUP)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        calls = (self.d / "calls").read_text()
        self.assertNotIn("snapshot-create-as", calls)
        self.assertIn("borg create", calls)
        ok = json.loads((self.d / "statedir" / "last-success.json").read_text())
        self.assertEqual(ok["consistency"], "cold")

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


NAS_SYNC = ROOT / "pi" / "eidolon-backup-nas-sync"
PRUNE = ROOT / "pi" / "eidolon-backup-prune"


class PruneGuardTests(unittest.TestCase):
    """Piège append-only : une archive disparue hors rotation bloque prune/compact."""

    def setUp(self):
        self.d = pathlib.Path(tempfile.mkdtemp())
        b = self.d / "bin"; b.mkdir()
        (self.d / "archives").write_text("Memory-engine-1\nMemory-engine-2\nMemory-engine-3\n")
        write_bin(b, "borg", f'''#!/usr/bin/env bash
echo "borg $*" >> {self.d}/calls
case "$1" in list) cat {self.d}/archives ;; esac
''')
        self.env = {**os.environ, "BORG": str(b / "borg"), "REPO": str(self.d),
                    "STATE_DIR": str(self.d / "st"), "ALERTS": str(self.d / "alerts.jsonl")}

    def run_prune(self):
        return subprocess.run(["bash", str(PRUNE)], env=self.env, capture_output=True, text=True)

    def test_first_run_records_reference_then_detects_deletion(self):
        r = self.run_prune()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("borg compact", (self.d / "calls").read_text())
        # Un client compromis « supprime » l'archive 2 :
        (self.d / "archives").write_text("Memory-engine-1\nMemory-engine-3\nMemory-engine-4\n")
        (self.d / "calls").write_text("")
        r = self.run_prune()
        self.assertEqual(r.returncode, 4)
        calls = (self.d / "calls").read_text()
        self.assertNotIn("borg prune", calls)
        self.assertNotIn("borg compact", calls)
        self.assertIn("repo_archives_missing", (self.d / "alerts.jsonl").read_text())

    def test_new_archives_only_is_fine(self):
        self.assertEqual(self.run_prune().returncode, 0)
        with open(self.d / "archives", "a") as f:
            f.write("Memory-engine-4\n")
        self.assertEqual(self.run_prune().returncode, 0)


class NasSyncTests(unittest.TestCase):
    """Réveil, copie vérifiée et arrêt conditionnel du NAS (tout simulé)."""

    def setUp(self):
        self.d = pathlib.Path(tempfile.mkdtemp())
        b = self.d / "bin"; b.mkdir()
        (self.d / "repo").mkdir(); (self.d / "repo" / "data").write_bytes(b"x" * 100)
        (self.d / "nas").mkdir()
        write_bin(b, "probe", f"#!/bin/sh\n[ -e {self.d}/nas_on ]\n")
        write_bin(b, "wakeonlan", f"#!/bin/sh\necho wake >> {self.d}/calls\n[ -e {self.d}/wol_broken ] || touch {self.d}/nas_on\n")
        write_bin(b, "borg", "#!/bin/sh\n[ \"$1\" = with-lock ] && { shift 2; exec \"$@\"; }\nexit 0\n")
        # rsync simulé : copie réelle vers $FAKE/nas, passe à blanc = différences éventuelles
        write_bin(b, "rsync", f'''#!/usr/bin/env bash
echo "rsync $*" >> {self.d}/calls
dry=no; for a in "$@"; do [ "$a" = --dry-run ] && dry=yes; done
[ -e {self.d}/rsync_fails ] && exit 12
if [ $dry = yes ]; then [ -e {self.d}/mismatch ] && echo ">f+++++++++ data"; exit 0; fi
cp -a {self.d}/repo/. {self.d}/nas/
''')
        write_bin(b, "curl", f'''#!/usr/bin/env bash
echo "curl $*" >> {self.d}/calls
case "$*" in *get_jobs*) cat {self.d}/jobs 2>/dev/null || echo '[]';; *shutdown*) rm -f {self.d}/nas_on; echo '{{}}';; esac
''')
        conf = self.d / "nas.conf"
        conf.write_text(f"REPO={self.d}/repo\nSTATE_DIR={self.d}/st\nALERTS={self.d}/alerts.jsonl\n"
                        f"BOOT_TIMEOUT=3\nSETTLE_SECONDS=0\nNAS_AUTH_HEADER=/dev/null\nNAS_CA=/dev/null\n")
        self.env = {**os.environ, "EIDOLON_NAS_SYNC_CONF": str(conf), "NAS_PROBE": str(b / "probe"),
                    "BORG": str(b / "borg"), "RSYNC": str(b / "rsync"),
                    "WAKE": str(b / "wakeonlan"), "CURL": str(b / "curl")}

    def run_sync(self, *a):
        return subprocess.run(["bash", str(NAS_SYNC), *a], env=self.env, capture_output=True, text=True)

    def calls(self):
        p = self.d / "calls"
        return p.read_text() if p.exists() else ""

    def alerts(self):
        p = self.d / "alerts.jsonl"
        return [json.loads(l)["event"] for l in p.read_text().splitlines()] if p.exists() else []

    def test_wakes_copies_verifies_and_shuts_down(self):
        r = self.run_sync()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("wake", self.calls())
        self.assertEqual((self.d / "nas" / "data").read_bytes(), b"x" * 100)
        self.assertIn("shutdown", self.calls())
        self.assertFalse((self.d / "nas_on").exists())
        self.assertEqual(json.loads((self.d / "st" / "last-nas-copy.json").read_text())["woke_nas"], "yes")

    def test_nas_already_on_is_left_on(self):
        (self.d / "nas_on").touch()
        r = self.run_sync()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn("wake", self.calls())
        self.assertNotIn("shutdown", self.calls())
        self.assertTrue((self.d / "nas_on").exists())

    def test_running_jobs_prevent_shutdown(self):
        (self.d / "jobs").write_text('[{"id": 1, "method": "pool.scrub"}]')
        r = self.run_sync()
        self.assertEqual(r.returncode, 0)
        self.assertNotIn("shutdown", self.calls())
        self.assertIn("nas_left_on", self.alerts())

    def test_verification_mismatch_keeps_nas_on(self):
        (self.d / "mismatch").touch()
        r = self.run_sync()
        self.assertEqual(r.returncode, 3)
        self.assertNotIn("shutdown", self.calls())
        self.assertIn("nas_copy_mismatch", self.alerts())

    def test_rsync_failure_keeps_nas_on(self):
        (self.d / "rsync_fails").touch()
        r = self.run_sync()
        self.assertEqual(r.returncode, 3)
        self.assertNotIn("shutdown", self.calls())
        self.assertIn("nas_copy_failed", self.alerts())

    def test_wol_timeout_alerts(self):
        (self.d / "wol_broken").touch()
        r = self.run_sync()
        self.assertEqual(r.returncode, 2)
        self.assertIn("nas_wake_failed", self.alerts())

    def test_missing_archives_block_copy_before_wake(self):
        (self.d / "st").mkdir(exist_ok=True)
        (self.d / "st" / "known-archives.txt").write_text("Memory-engine-1\nMemory-engine-2\n")
        r = self.run_sync()
        self.assertEqual(r.returncode, 4)
        self.assertNotIn("wake", self.calls())
        self.assertIn("repo_archives_missing", self.alerts())

    def test_no_shutdown_flag(self):
        r = self.run_sync("--no-shutdown")
        self.assertEqual(r.returncode, 0)
        self.assertNotIn("shutdown", self.calls())


if __name__ == "__main__":
    unittest.main()
