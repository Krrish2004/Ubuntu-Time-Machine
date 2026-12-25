#!/usr/bin/env python3
"""End-to-end tests of utm-core. Usage: test_cli.py PATH_TO_UTM_CORE [unittest options]"""
import json
import os
import shutil
import signal
import sqlite3
import stat
import subprocess
import sys
import tempfile
import time
import unittest

CORE = os.path.abspath(sys.argv.pop(1))


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="utm-test-")
        self.src, self.dst, self.cfg = (os.path.join(self.tmp, d) for d in ("src", "dst", "cfg"))
        os.mkdir(self.src)
        os.mkdir(self.dst)
        self.env = {k: v for k, v in os.environ.items() if k != "UTM_PASSPHRASE"}
        self.settings(minFreeSpaceMb=0)

    def tearDown(self):
        subprocess.run(["chmod", "-R", "u+rwX", self.tmp], stderr=subprocess.DEVNULL)
        shutil.rmtree(self.tmp)

    def raw(self, *args, stdin="", config=None):
        return subprocess.run([CORE, "--config", config or self.cfg, "--json", *args], input=stdin,
                              capture_output=True, text=True, env=self.env)

    def core(self, *args, code=0, stdin=""):
        r = self.raw(*args, stdin=stdin)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return json.loads(r.stdout.strip().splitlines()[-1])

    def settings(self, **kw):
        self.core("save-settings", "--settings-data", json.dumps(kw))

    def profile(self, **kw):
        data = {"name": "Test", "sourcePaths": [self.src], "destinationPath": self.dst, **kw}
        return self.core("save-profile", "--profile-data", json.dumps(data))["profile"]["id"]

    def write(self, rel, data="x", root=None):
        path = os.path.join(root or self.src, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb" if isinstance(data, bytes) else "w") as f:
            f.write(data)
        return path

    def read(self, path):
        with open(path, "rb") as f:
            return f.read()

    def backup(self, pid, *args, code=0):
        return self.core("start-backup", "-p", pid, *args, code=code)

    def store(self, pid):
        return os.path.join(self.dst, "ubuntu-time-machine", pid)

    def stored(self, info, path):
        pid, name = info["id"].split("@")
        return os.path.join(self.store(pid), name, "data") + path

    def backups(self, pid):
        return self.core("list-backups", "-p", pid)["backups"]

    def restore_to(self, bid, path, **kw):
        out = os.path.join(self.tmp, "out")
        args = [x for k, v in kw.items() for x in ("--" + k, v)]
        return out, self.core("start-restore", "-b", bid, "--path", path, "--target-path", out, *args)


class Backups(Case):
    def test_round_trip_keeps_metadata(self):
        a = self.write("dir/a.txt", "hello")
        os.chmod(a, 0o640)
        os.utime(a, ns=(1, 1600000000123456789))
        self.write("dir/empty", "")
        self.write("odd name \n'\"$(x).txt", "odd")
        os.makedirs(os.path.join(self.src, "emptydir"))
        os.chmod(os.path.join(self.src, "emptydir"), 0o555)
        os.symlink("dir/a.txt", os.path.join(self.src, "link"))
        os.symlink("/nowhere", os.path.join(self.src, "dangling"))
        with open(os.path.join(os.fsencode(self.src), b"bad\xff"), "w") as f:
            f.write("bytes")
        sparse = os.path.join(self.src, "sparse")
        with open(sparse, "wb") as f:
            f.truncate(50 << 20)
            f.seek(10 << 20)
            f.write(b"middle")
        os.setxattr(a, "user.note", b"\x00\x01")
        os.mkfifo(os.path.join(self.src, "pipe"))

        info = self.backup(self.profile())
        self.assertEqual((info["status"], info["fileCount"], info["specialFilesSkipped"]), ("success", 5, 1))
        out, r = self.restore_to(info["id"], self.src)
        self.assertEqual(r["restoredFiles"], 5)
        self.assertEqual(subprocess.run(["diff", "-r", "--no-dereference", "-x", "pipe", self.src, out + "/src"]).returncode, 0)
        st = os.stat(out + "/src/dir/a.txt")
        self.assertEqual((stat.S_IMODE(st.st_mode), st.st_mtime_ns), (0o640, 1600000000123456789))
        self.assertEqual(os.getxattr(out + "/src/dir/a.txt", "user.note"), b"\x00\x01")
        self.assertEqual(stat.S_IMODE(os.stat(out + "/src/emptydir").st_mode), 0o555)
        self.assertEqual(os.readlink(out + "/src/dangling"), "/nowhere")
        self.assertLess(os.stat(out + "/src/sparse").st_blocks * 512, 1 << 20)
        self.assertLess(os.stat(self.stored(info, sparse)).st_blocks * 512, 1 << 20)
        self.assertEqual(os.stat(out + "/src").st_mtime_ns, os.stat(self.src).st_mtime_ns)

    def test_incremental_links_unchanged_files(self):
        a, b = self.write("a", "one"), self.write("b", "two")
        pid = self.profile()
        one = self.backup(pid)
        self.write("b", "changed")
        self.write("c", "new")
        two = self.backup(pid)
        self.assertEqual((two["copiedFiles"], two["linkedFiles"]), (2, 1))
        self.assertEqual(os.stat(self.stored(one, a)).st_ino, os.stat(self.stored(two, a)).st_ino)
        self.assertEqual(self.read(self.stored(one, b)), b"two")
        self.assertEqual(self.backup(pid, "--full")["copiedFiles"], 3)
        self.assertEqual(os.readlink(self.store(pid) + "/latest"), self.backups(pid)[-1]["id"].split("@")[1])

    def test_same_size_and_time_but_other_content(self):
        a = self.write("a", "one")
        os.utime(a, (1000, 1000))
        pid = self.profile()
        self.backup(pid)
        time.sleep(0.02)
        self.write("a", "two")
        os.utime(a, (1000, 1000))
        info = self.backup(pid)
        self.assertEqual(self.read(self.stored(info, a)), b"two")
        # A mere chmod does not store the contents again.
        time.sleep(0.02)
        os.chmod(a, 0o600)
        self.assertEqual(self.backup(pid)["copiedFiles"], 0)

    def test_hard_linked_sources_are_stored_once(self):
        a = self.write("a", "data")
        os.link(a, os.path.join(self.src, "b"))
        info = self.backup(self.profile())
        self.assertEqual((info["copiedFiles"], info["fileCount"]), (1, 2))

    def test_several_sources_with_equal_names(self):
        x, y = self.write("x/f", "1"), self.write("y/f", "2")
        pid = self.profile(sourcePaths=[os.path.dirname(x), os.path.dirname(y)])
        info = self.backup(pid)
        self.assertEqual((self.read(self.stored(info, x)), self.read(self.stored(info, y))), (b"1", b"2"))
        top = self.core("browse-backup", "-b", info["id"], "--path", "/")
        self.assertEqual([i["name"] for i in top["items"]], [self.src.split("/")[1]])

    def test_exclusions(self):
        for f in ("keep", "a.tmp", "node_modules/x", "sub/skip/x", "sub/skipper", ".cache/x", "tagged/x", "sticky/x"):
            self.write(f)
        self.write("tagged/CACHEDIR.TAG", "Signature: 8a477f597d28d172789f06886806bc55\n")
        self.core("exclude", os.path.join(self.src, "sticky"))
        os.rename(os.path.join(self.src, "sticky"), os.path.join(self.src, "moved"))
        self.assertTrue(self.core("is-excluded", os.path.join(self.src, "moved"))["items"][0]["excluded"])
        pats = ["*.tmp", "node_modules", os.path.join(self.src, "sub/skip") + "/"]
        info = self.backup(self.profile(excludePatterns=pats))
        kept = sorted(f for _, _, fs in os.walk(self.stored(info, self.src)) for f in fs)
        self.assertEqual(kept, ["keep", "skipper"])

    def test_destination_inside_source(self):
        self.write("f")
        self.dst = os.path.join(self.src, "backups")
        os.mkdir(self.dst)
        self.write("own", root=self.dst)
        pid = self.profile()
        self.backup(pid)
        self.assertEqual(self.backup(pid)["fileCount"], 2)

    def test_dry_run_writes_nothing(self):
        self.write("a", "12345")
        r = self.backup(self.profile(), "--dry-run")
        self.assertEqual((r["fileCount"], r["size"]), (1, 5))
        self.assertEqual(os.listdir(self.dst), [])

    @unittest.skipIf(os.geteuid() == 0, "root can read everything")
    def test_unreadable_files_do_not_stop_the_backup(self):
        os.chmod(self.write("secret"), 0)
        self.write("ok")
        os.makedirs(self.src + "/locked")
        os.chmod(self.src + "/locked", 0)
        info = self.backup(self.profile(), code=3)
        self.assertEqual((info["status"], info["errorCount"], info["fileCount"]), ("partial", 2, 1))

    def test_missing_source_fails(self):
        self.write("a")
        pid = self.profile()
        self.backup(pid)
        os.rename(self.src, self.src + "2")
        self.assertIn("Cannot back up", self.backup(pid, code=1)["error"])
        self.assertEqual(len(self.backups(pid)), 1)
        self.assertIn("Cannot back up", self.core("status")["profiles"][0]["lastError"])


class Safety(Case):
    def test_unmounted_disk_is_not_written_to(self):
        self.write("a")
        pid = self.profile()
        self.backup(pid)
        os.rename(self.dst, self.dst + "-unplugged")
        os.mkdir(self.dst)  # the empty mount point that stays behind
        self.assertIn("not connected", self.backup(pid, code=1)["error"])
        self.assertEqual(os.listdir(self.dst), [])
        self.assertFalse(self.core("status")["profiles"][0]["connected"])
        # Another profile's disk is not accepted either, until told so.
        other = self.profile(name="Other")
        self.backup(other)
        self.assertIn("different backup disk", self.backup(pid, code=1)["error"])
        self.core("reset-destination", "-p", pid)
        self.backup(pid)

    def slow_backup(self, pid):
        """Starts a backup and returns once it is copying."""
        p = subprocess.Popen([CORE, "--config", self.cfg, "--json", "start-backup", "-p", pid],
                             stdout=subprocess.PIPE, text=True, env=self.env)
        for line in p.stdout:
            if '"copying"' in line and '"processedFiles":0' not in line:
                return p
        self.fail("backup finished too early")

    def big_source(self):
        self.write("aaa", "first")
        for i in range(60):
            self.write("big%02d" % i, os.urandom(8 << 20))

    def test_stop_and_resume(self):
        self.big_source()
        pid = self.profile(compressionLevel=1, verifyAfterBackup=False)
        p = self.slow_backup(pid)
        self.assertTrue(self.core("status")["profiles"][0]["running"])
        self.assertIn("already running", self.backup(pid, code=1)["error"])
        self.core("cancel-backup", "-p", pid)
        p.stdout.read()
        self.assertEqual(p.wait(10), 130)
        p.stdout.close()
        self.assertEqual(self.backups(pid), [])
        self.assertIn("No backup is running", self.core("cancel-backup", "-p", pid, code=1)["error"])

        # Not only a polite stop, also a crash.
        p = self.slow_backup(pid)
        p.kill()
        p.wait()
        p.stdout.close()
        info = self.backup(pid)
        self.assertEqual(info["fileCount"], 61)
        self.assertGreater(info["linkedFiles"], 0)
        self.assertEqual([d for d in os.listdir(self.store(pid)) if "progress" in d], [])
        self.assertEqual(self.core("verify", "-b", info["id"])["damaged"], [])

    def test_damage_is_found_and_healed(self):
        a = self.write("a", "good data")
        pid = self.profile()
        info = self.backup(pid)
        with open(self.stored(info, a), "r+b") as f:
            f.write(b"BAD")
        self.assertEqual(self.core("verify", "-b", info["id"], code=1)["damaged"], [a])
        out = os.path.join(self.tmp, "out")
        r = self.core("start-restore", "-b", info["id"], "--path", a, "--target-path", out, code=3)
        self.assertIn("damaged", r["errors"][0])
        self.assertEqual(os.listdir(out), [])
        healed = self.backup(pid)
        self.assertEqual(healed["copiedFiles"], 1)
        self.assertEqual(self.core("verify", "-b", healed["id"])["damaged"], [])

    def test_hostile_index_cannot_escape(self):
        a = self.write("a")
        info = self.backup(self.profile())
        db = sqlite3.connect(self.stored(info, "/../manifest.db"))
        db.execute("UPDATE entries SET path=? WHERE path=?", (os.fsencode(self.src + "/../../evil"), os.fsencode(a)))
        db.commit()
        db.close()
        r = self.raw("start-restore", "-b", info["id"], "--path", self.src, "--target-path", self.tmp + "/out")
        self.assertEqual(r.returncode, 1)
        self.assertIn("must not contain", r.stdout)

    def test_retention_after_backup(self):
        self.write("a")
        pid = self.profile(retention={"keepHourly": 0, "keepDaily": 1, "keepWeekly": 0, "keepMonthly": 0, "keepYearly": 0})
        for _ in range(3):
            last = self.backup(pid)
        self.assertEqual([b["id"] for b in self.backups(pid)], [last["id"]])
        pid = self.profile(name="Keep", retention={"autoDelete": False, "keepHourly": 0, "keepDaily": 0})
        for _ in range(3):
            self.backup(pid)
        self.assertEqual(len(self.backups(pid)), 3)

    def test_full_disk(self):
        mnt = os.path.join(self.tmp, "small")
        os.mkdir(mnt)
        if subprocess.run(["mount", "-t", "tmpfs", "-o", "size=40m", "none", mnt], stderr=subprocess.DEVNULL).returncode:
            self.skipTest("cannot mount")
        self.addCleanup(lambda: None)
        try:
            self.dst = mnt
            pid = self.profile()
            for _ in range(5):  # 5 x 15 MB cannot fit: the oldest have to go
                self.write("f", os.urandom(15 << 20))
                info = self.backup(pid)
            self.assertLess(len(self.backups(pid)), 3)
            self.assertEqual(self.core("verify", "-b", info["id"])["damaged"], [])
            self.write("f", os.urandom(45 << 20))
            self.assertIn("Not enough space", self.backup(pid, code=1)["error"])
            self.assertEqual(self.backups(pid)[-1]["id"], info["id"])  # the last good one survives
        finally:
            subprocess.run(["umount", mnt], check=True)


class Restoring(Case):
    def test_conflicts(self):
        a = self.write("a.txt", "old")
        info = self.backup(self.profile())
        self.write("a.txt", "new")
        restore = lambda c: self.core("start-restore", "-b", info["id"], "--path", a, "--conflict", c)
        self.assertEqual(restore("skip")["skippedFiles"], 1)
        self.assertEqual(self.read(a), b"new")
        restore("rename")
        restore("rename")
        names = sorted(os.listdir(self.src))
        self.assertEqual(len(names), 3)
        self.assertTrue(all(n.endswith(".txt") for n in names))
        self.assertEqual(self.read(a), b"new")
        restore("overwrite")
        self.assertEqual(self.read(a), b"old")

    def test_switching_encryption_on_and_off(self):
        a = self.write("a", "content")
        pid = self.profile()
        ids = [self.backup(pid)["id"]]
        self.profile(id=pid, encryptionEnabled=True)
        self.core("set-passphrase", "-p", pid, stdin="correct horse battery\n")
        ids.append(self.backup(pid)["id"])
        self.assertNotIn(b"content", self.read(self.stored({"id": ids[1]}, a)))
        self.profile(id=pid)
        ids.append(self.backup(pid)["id"])
        for i in ids:
            out, _ = self.restore_to(i, a, conflict="overwrite")
            self.assertEqual(self.read(out + "/a"), b"content")
        os.unlink(self.store(pid) + "/encryption.json")
        self.profile(id=pid, encryptionEnabled=True)
        self.assertIn("missing", self.backup(pid, code=1)["error"])

    def test_deleted_folder_returns_to_its_place(self):
        a = self.write("deep/er/a", "data")
        os.chmod(self.src + "/deep", 0o750)
        info = self.backup(self.profile())
        shutil.rmtree(self.src + "/deep")
        self.core("start-restore", "-b", info["id"], "--path", a)
        self.assertEqual(self.read(a), b"data")
        self.assertEqual(stat.S_IMODE(os.stat(self.src + "/deep").st_mode), 0o750)

    def test_restore_replaces_link_instead_of_following_it(self):
        a = self.write("a", "backup")
        info = self.backup(self.profile())
        victim = self.write("victim", "precious", root=self.tmp)
        os.unlink(a)
        os.symlink(victim, a)
        self.core("start-restore", "-b", info["id"], "--path", a, "--conflict", "overwrite")
        self.assertEqual((self.read(victim), self.read(a), os.path.islink(a)), (b"precious", b"backup", False))

    def test_unchanged_files_restore_from_every_backup(self):
        a = self.write("a", "content")
        for kw in ({}, {"compressionLevel": 6}):
            pid = self.profile(name=str(kw), **kw)
            for n in range(3):
                info = self.backup(pid)
                self.assertEqual((info["linkedFiles"], info["size"]), (1 if n else 0, 7))
                out, _ = self.restore_to(info["id"], a, conflict="overwrite")
                self.assertEqual(self.read(out + "/a"), b"content")

    def test_browse_and_history(self):
        a = self.write("a", "1")
        pid = self.profile()
        one = self.backup(pid)
        self.backup(pid)
        self.write("a", "22")
        three = self.backup(pid)
        v = self.core("file-history", "-p", pid, "--path", a)["versions"]
        self.assertEqual([(x["backupId"], x["size"]) for x in v], [(one["id"], 1), (three["id"], 2)])
        self.assertFalse(self.core("browse-backup", "-b", pid + "@latest", "--path", "/none")["exists"])
        self.assertIn("Not in this backup", self.core("start-restore", "-b", one["id"], "--path", "/etc", code=1)["error"])

    def test_encrypted_and_compressed(self):
        a = self.write("a", "TOPSECRET " * 50000)
        pid = self.profile(encryptionEnabled=True, compressionLevel=6)
        self.assertIn("no passphrase", self.backup(pid, code=1)["error"])
        self.core("set-passphrase", "-p", pid, stdin="correct horse battery\n")
        self.assertEqual(stat.S_IMODE(os.stat(f"{self.cfg}/keys/{pid}").st_mode), 0o600)
        info = self.backup(pid)
        raw = self.read(self.stored(info, a))
        self.assertNotIn(b"TOPSECRET", raw)
        self.assertLess(len(raw), 20000)
        self.assertEqual(self.backup(pid)["linkedFiles"], 1)
        out, _ = self.restore_to(info["id"], a)
        self.assertEqual(self.read(out + "/a"), self.read(a))
        self.assertIn("Wrong passphrase", self.core("set-passphrase", "-p", pid, stdin="something else\n", code=1)["error"])
        # Checking needs no passphrase, reading does.
        os.unlink(f"{self.cfg}/keys/{pid}")
        self.core("verify", "-b", info["id"])
        self.core("start-restore", "-b", info["id"], "--path", a, "--target-path", out, code=1)


class Service(Case):
    def daemon(self, seconds):
        p = subprocess.Popen([CORE, "--config", self.cfg, "daemon", "--interval", "1"], stderr=subprocess.PIPE, env=self.env)
        time.sleep(seconds)
        p.send_signal(signal.SIGTERM)
        _, err = p.communicate(timeout=10)
        self.assertEqual(p.returncode, 0, err)

    def test_daemon_runs_due_profiles_once(self):
        self.write("a")
        on = self.profile(schedule={"enabled": True, "frequency": "hourly"})
        off = self.profile(name="Manual")
        self.settings(pauseOnBattery=False)
        self.daemon(3.5)
        self.assertEqual((len(self.backups(on)), len(self.backups(off))), (1, 0))
        self.assertGreater(self.core("status")["profiles"][1]["nextRun"], time.time() + 3000)

    def test_daemon_waits_for_the_disk(self):
        self.write("a")
        pid = self.profile(schedule={"enabled": True, "frequency": "hourly"})
        self.settings(pauseOnBattery=False)
        os.rename(self.dst, self.dst + "-away")
        self.daemon(1.5)
        self.assertEqual(self.core("status")["profiles"][0]["lastAttempt"], 0)
        os.rename(self.dst + "-away", self.dst)
        self.daemon(2)
        self.assertEqual(len(self.backups(pid)), 1)


class CommandLine(Case):
    def test_usage_errors(self):
        for args in (["nonsense"], ["start-backup"], ["--bogus"], ["start-backup", "-p"]):
            self.assertEqual(self.raw(*args).returncode, 2, args)
        self.assertEqual(self.raw("start-backup", "-p", "none").returncode, 1)
        self.assertIn("Backing up", self.raw("--help").stdout)

    def test_profiles_and_deletion(self):
        self.write("a")
        pid = self.profile()
        one, two = self.backup(pid), self.backup(pid)
        self.core("delete-backup", "-b", one["id"])
        self.assertEqual([b["id"] for b in self.backups(pid)], [two["id"]])
        self.core("delete-profile", "-p", pid)
        self.assertEqual(self.core("list-profiles")["profiles"], [])
        self.assertTrue(os.path.isdir(self.store(pid)))

    def test_imports_version_2_profiles(self):
        old = os.path.join(self.tmp, "data/ubuntu-time-machine/ubuntu-time-machine/profiles")
        os.makedirs(old)
        with open(old + "/Home.json", "w") as f:
            json.dump({"name": "Home", "sourcePaths": [self.src], "destinationPath": self.dst, "useCompression": "false"}, f)
        env = {**self.env, "XDG_DATA_HOME": self.tmp + "/data", "XDG_CONFIG_HOME": self.tmp + "/newcfg"}
        r = subprocess.run([CORE, "--list-profiles"], capture_output=True, text=True, env=env)
        self.assertIn("Home", r.stdout)


if __name__ == "__main__":
    unittest.main()
