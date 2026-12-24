"""Build two source snapshots from public GitHub repositories without checking out module code."""

import argparse
import json
import os
import subprocess
from urllib.parse import quote


MODULES = {
    "cash-control": "Cash Control",
    "paid-vehicles": "Paid Vehicles",
    "dynamic-missions": "Dynamic Missions",
    "save-manager": "Save Manager",
    "land-ownership": "Land Ownership",
}
OWNER = "ChickenHacker1"


def git(*args, data=None):
    return subprocess.check_output(["git", *args], input=data).decode().rstrip("\n")


def latest_release(repo):
    # GitHub's "latest" badge can point to an older release.
    latest = None
    page = 1
    headers = "Accept: application/vnd.github+json\n"
    if token := os.getenv("GH_TOKEN"):
        headers += f"Authorization: Bearer {token}\n"
    while True:
        url = f"https://api.github.com/repos/{repo}/releases?per_page=100&page={page}"
        releases = json.loads(subprocess.check_output(
            ["curl", "-fsS", "--retry", "3", "--max-time", "30", "-H", "@-", url],
            input=headers.encode(),
        ))
        for release in releases:
            if release["draft"] or release["prerelease"]:
                continue
            if latest is None or release["published_at"] > latest["published_at"]:
                latest = release
        if len(releases) < 100:
            return latest["tag_name"] if latest else None
        page += 1


def fetch(url, ref):
    git("check-ref-format", ref)
    git("fetch", "--quiet", "--no-tags", "--no-recurse-submodules", url + ".git", ref)
    return git("rev-parse", "--verify", "FETCH_HEAD^{commit}")


def tree(entries):
    return git("mktree", "-z", data="".join(entry + "\0" for entry in entries).encode())


def snapshot(branch, base):
    entries = []
    rows = [f"# Modules on `{branch}`", "", "| Module | Source | Commit |", "| --- | --- | --- |"]
    for folder, name in MODULES.items():
        repo = f"{OWNER}/Dirt-Town-{name.replace(' ', '-')}"
        url = f"https://github.com/{repo}"
        if branch == "main":
            tag = latest_release(repo)
            if tag is None:
                if git("ls-tree", base, "--", f"modules/{folder}"):
                    raise RuntimeError(f"{repo} no longer lists a full release. Keeping existing snapshots.")
                rows.append(f"| {name} | [Awaiting first full release]({url}/releases) | — |")
                continue
            ref = f"refs/tags/{tag}"
            source = f"[`{tag}`]({url}/releases/tag/{quote(tag, safe='')})"
        else:
            ref = "refs/heads/main"
            source = f"[`main`]({url}/tree/main)"

        commit = fetch(url, ref)
        print(f"{branch}  {repo}  {ref}  {commit}", flush=True)
        oid = git("rev-parse", commit + "^{tree}")
        entries.append(f"040000 tree {oid}\t{folder}")
        rows.append(f"| [{name}](./{folder}/) | {source} | [`{commit[:8]}`]({url}/commit/{commit}) |")

    index = git("hash-object", "-w", "--stdin", data=("\n".join(rows) + "\n").encode())
    entries.append(f"100644 blob {index}\tREADME.md")
    # Preserve all other top-level entries and import the original trees byte for byte.
    root = [entry for entry in git("ls-tree", "-z", base).split("\0")
            if entry and entry.split("\t", 1)[1] != "modules"]
    root.append(f"040000 tree {tree(entries)}\tmodules")
    return tree(root)


def sync(push):
    updates = []
    for branch in ("main", "development"):
        base = git("rev-parse", "--verify", f"refs/remotes/origin/{branch}")
        result = snapshot(branch, base)
        if result == git("rev-parse", base + "^{tree}"):
            print(f"{branch} is up to date.")
            continue
        print(git("diff", "--stat", "--no-ext-diff", base, result, "--", "modules"))
        if push:
            message = "Sync published module releases" if branch == "main" else "Sync module main branches"
            commit = git("commit-tree", result, "-p", base, "-m", message)
            updates.append(f"{commit}:refs/heads/{branch}")
    if updates:
        # A concurrent edit or a failed fetch must never cause a partial update.
        git("push", "--atomic", "origin", *updates)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--push", action="store_true", help="Publish changed snapshots to origin")
    sync(parser.parse_args().push)
