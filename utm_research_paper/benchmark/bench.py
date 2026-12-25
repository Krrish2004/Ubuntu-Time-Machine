#!/usr/bin/env python3
"""Measurements for the paper. Needs utm-core, rsync and restic.

    bench.py SOURCE_DIR DESTINATION_DIR TREE PART RESULT.json [--kill]

SOURCE_DIR and DESTINATION_DIR should be empty folders on different disks. TREE is a folder
with many small files; it is copied. PART is the folder in it that is restored. Every backup is timed until its data is on the disk. Run it once for
the times and the space, and again with --kill for the interruptions.
"""
import json, os, random, shutil, signal, subprocess, sys, time

SRC, DST, TREE, PART, OUT = sys.argv[1:6]
KILL_ONLY = "--kill" in sys.argv
REPEATS = 3
ENV = {**os.environ, "RESTIC_PASSWORD": "benchmark", "RESTIC_CACHE_DIR": f"{SRC}/restic-cache", "LC_ALL": "C"}


def run(*cmd, check=True):
    return subprocess.run(cmd, check=check, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)


def files(root):
    for d, _, names in os.walk(root):
        for n in names:
            p = os.path.join(d, n)
            if not os.path.islink(p):
                yield p


def evict(*roots):
    """Drop file contents from the page cache, which works without root. Metadata stays cached."""
    for root in roots:
        for p in files(root):
            fd = os.open(p, os.O_RDONLY)
            os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)
            os.close(fd)


def used(root):
    return int(run("du", "-s", "--block-size=1", root).stdout.split()[0])


class Utm:
    def __init__(self, src, dst, **options):
        self.src, self.dst, self.conf = src, dst, dst + ".config"
        profile = {"name": "b", "sourcePaths": [src], "destinationPath": dst, "useStandardExclusions": False, **options}
        self.id = json.loads(run("utm-core", "--json", "--config", self.conf, "save-profile", "--profile-data",
                                 json.dumps(profile)).stdout)["profile"]["id"]
        if options.get("encryptionEnabled"):
            subprocess.run(["utm-core", "--config", self.conf, "set-passphrase", "-p", self.id], input="benchmark\n",
                           text=True, check=True, stdout=subprocess.DEVNULL)

    def cmd(self, *a):
        return ["utm-core", "--config", self.conf, *a]

    def backup(self):
        run(*self.cmd("start-backup", "-p", self.id))

    def restore(self, to):
        run(*self.cmd("start-restore", "-b", f"{self.id}@latest", "--path", self.path, "--target-path", to))


class Rsync:
    def __init__(self, src, dst):
        self.src, self.dst, self.n = src, dst, 0

    def backup(self):
        link = [f"--link-dest={self.dst}/{self.n - 1}"] if self.n else []
        run("rsync", "-aHAX", *link, self.src + "/", f"{self.dst}/{self.n}")
        self.n += 1

    def restore(self, to):
        run("rsync", "-aHAX", self.path.replace(self.src, f"{self.dst}/{self.n - 1}"), to)


class Restic:
    def __init__(self, src, dst):
        self.src, self.dst = src, dst
        run("restic", "init", "-r", dst)

    def backup(self):
        run("restic", "backup", "-r", self.dst, self.src)

    def restore(self, to):
        run("restic", "restore", f"latest:{os.path.dirname(self.path)}", "-r", self.dst, "--include", "/" + os.path.basename(self.path), "--target", to)


TOOLS = {
    "utm": Utm,
    "utm-noverify": lambda s, d: Utm(s, d, verifyAfterBackup=False),
    "utm-enc": lambda s, d: Utm(s, d, compressionLevel=6, encryptionEnabled=True),
    "rsync": Rsync,
    "restic": Restic,
}


def timed(fn, disk, *cold):
    evict(*cold)
    run("sync")
    start = time.monotonic()
    fn()
    run("sync", "-f", disk)
    return time.monotonic() - start


def change_tree(src, seed):
    rng = random.Random(seed)
    every = sorted(files(src))
    for p in rng.sample(every, len(every) // 100):
        with open(p, "ab") as f:
            f.write(b"\n// changed\n")


def change_large(src, seed):
    """One megabyte in the middle of one of the large files."""
    p = sorted(files(src))[seed % 4]
    with open(p, "r+b") as f:
        f.seek(os.path.getsize(p) // 2)
        f.write(random.Random(seed).randbytes(1 << 20))


def make_large(path):
    os.makedirs(path)
    for i in range(4):
        with open(f"{path}/{i}.bin", "wb") as f:
            for _ in range(512):
                f.write(os.urandom(1 << 20))


def measure(workload, src, part, change, results):
    """Restores are measured on one folder or file, given by part."""
    for r in range(REPEATS):
        order = list(TOOLS)
        random.Random(r).shuffle(order)
        for tool in order:
            dst = f"{DST}/{workload}-{tool}-{r}"
            os.makedirs(dst)
            t = TOOLS[tool](src, dst)
            t.path = f"{src}/{part}"
            row = {"workload": workload, "tool": tool, "run": r}
            row["first"] = timed(t.backup, DST, src)
            row["first_space"] = used(dst)
            row["unchanged"] = timed(t.backup, DST, src, dst)
            row["unchanged_space"] = used(dst) - row["first_space"]
            change(src, r * 10 + order.index(tool))
            before = used(dst)
            row["changed"] = timed(t.backup, DST, src, dst)
            row["changed_space"] = used(dst) - before
            to = f"{SRC}/restored"
            os.makedirs(to)
            row["restore"] = timed(lambda: t.restore(to), SRC, dst)
            same = run("diff", "-r", "--no-dereference", t.path, f"{to}/{part}", check=False)
            assert same.returncode == 0, (tool, same.stdout[:500])
            shutil.rmtree(to)
            shutil.rmtree(dst)
            results.append(row)
            print(row, flush=True)


def kills(src, trials=20):
    """Kill the program at random moments, in full backups and in ones that link unchanged files.
    Every finished backup must still verify, and work must go on."""
    dst = f"{DST}/kill"
    os.makedirs(dst)
    t = Utm(src, dst)
    rng = random.Random(1)
    length = {"--full": timed(t.backup, DST)}
    change_tree(src, 999)
    length[""] = timed(t.backup, DST)
    out = {"trials": 2 * trials, "killed_full": 0, "killed_linked": 0, "finished_early": 0, "listed_damaged": 0}
    for i in range(2 * trials):
        mode = "--full" if i % 2 else ""
        change_tree(src, 1000 + i)
        p = subprocess.Popen(t.cmd("start-backup", "-p", t.id, *filter(None, [mode])),
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(rng.uniform(0, length[mode]))
        if p.poll() is None:
            p.send_signal(signal.SIGKILL)
            out["killed_full" if mode else "killed_linked"] += 1
        else:
            out["finished_early"] += 1
        p.wait()
        v = run(*t.cmd("--json", "verify", "-b", f"{t.id}@latest"), check=False).stdout.strip().splitlines()[-1]
        v = json.loads(v)
        assert v.get("files", 0) > 0, v
        out["listed_damaged"] += bool(v["damaged"])
        print(i, mode or "linked", p.returncode, v["files"], len(v["damaged"]), flush=True)
    t.backup()
    to = f"{SRC}/restored"
    os.makedirs(to)
    t.path = f"{src}/{PART}"
    t.restore(to)
    same = run("diff", "-r", "--no-dereference", t.path, f"{to}/{PART}", check=False)
    out["final_restore_equal"] = same.returncode == 0
    shutil.rmtree(to)
    shutil.rmtree(dst)
    return out


def main():
    tree, large = f"{SRC}/tree", f"{SRC}/large"
    if KILL_ONLY:
        data = json.load(open(OUT))
        data["kill"] = kills(tree)
    else:
        shutil.copytree(TREE, tree, symlinks=True)
        make_large(large)
        info = {w: {"files": sum(1 for _ in files(p)), "bytes": sum(os.path.getsize(f) for f in files(p))}
                for w, p in (("tree", tree), ("large", large), ("part", f"{tree}/{PART}"))}
        runs = []
        data = {"workloads": info, "runs": runs}
        measure("tree", tree, PART, change_tree, runs)
        measure("large", large, "0.bin", change_large, runs)
    with open(OUT, "w") as f:
        json.dump(data, f, indent=1)
    print(data.get("kill", "Now run again with --kill at the end."))


if __name__ == "__main__":
    main()
