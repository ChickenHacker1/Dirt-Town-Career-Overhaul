"""Build two source snapshots from public GitHub repositories without checking out module code."""

import argparse
import json
import os
import re
import subprocess
from urllib.parse import quote


MODULES = {
    "cash-control": "Cash Control",
    "paid-vehicles": "Paid Vehicles",
    "dynamic-missions": "Dynamic Missions",
    "save-manager": "Save Manager",
    "land-ownership": "Land Ownership",
    "editor-vehicles": "Editor Vehicles",
}
OWNER = "ChickenHacker1"
MODULE_PATHS = {"main": "modules", "development": "Career Overhaul/modules"}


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


def replace_directory(base, path, replacement):
    """Rebuild only the trees along an existing path, preserving every sibling."""
    name, _, remaining = path.partition("/")
    entries = git("ls-tree", "-z", base).split("\0")
    for i, entry in enumerate(entries):
        metadata, _, filename = entry.partition("\t")
        if filename == name and metadata.startswith("040000 tree "):
            if remaining:
                replacement = replace_directory(metadata.split()[2], remaining, replacement)
            entries[i] = f"040000 tree {replacement}\t{name}"
            return tree(filter(None, entries))
    raise RuntimeError(f"Missing sync directory {path!r} in {base}. Check the branch layout.")


def source_version(oid, folder):
    manifest = git("show", f"{oid}:package/{folder.replace('-', '_')}/mod.toml")
    version = re.search(r'^version\s*=\s*"([^"]+)"', manifest, re.MULTILINE)
    if not version:
        raise RuntimeError(f"Missing version in {folder} manifest")
    return version.group(1)


def snapshot(branch, base):
    path = MODULE_PATHS[branch]
    entries = []
    public = branch == "main"
    nexus = json.loads(git("show", f"{base}:.github/nexus.json")) if public else {}
    if public:
        rows = ["# Public releases", "", "Nexus versions reflect the last verified **Main files**. "
                "The source version comes from each checked-in manifest.", "",
                "| Module | Source version | Nexus download | Source |", "| --- | --- | --- | --- |"]
    else:
        rows = [f"# Modules on `{branch}`", "", "| Module | Source | Commit |", "| --- | --- | --- |"]

    def add_release(folder, name, oid, source):
        version = source_version(oid, folder)
        download = "—"
        if folder in nexus:
            record = nexus[folder]
            url = f"https://www.nexusmods.com/dirttown/mods/{record['mod_id']}?tab=files"
            download = f"[`{record['version']}`]({url})"
            if version != record["version"]:
                print(f"::warning::{name} source {version} differs from the last verified Nexus file {record['version']}.")
        rows.append(f"| [{name}](./{folder}/) | `{version}` | {download} | {source} |")
        entries.append(f"040000 tree {oid}\t{folder}")

    github_releases = set()
    for folder, name in MODULES.items():
        repo = f"{OWNER}/Dirt-Town-{name.replace(' ', '-')}"
        url = f"https://github.com/{repo}"
        if public:
            tag = latest_release(repo)
            if tag is None:
                if nexus.get(folder, {}).get("tree"):
                    # Keep the verified Nexus source until the first full GitHub release.
                    continue
                if git("ls-tree", base, "--", f"{path}/{folder}"):
                    raise RuntimeError(f"{repo} no longer lists a full release. Keeping existing snapshots.")
                continue
            ref = f"refs/tags/{tag}"
            source = f"[`{tag}`]({url}/releases/tag/{quote(tag, safe='')})"
        else:
            ref = "refs/heads/main"
            source = f"[`main`]({url}/tree/main)"

        commit = fetch(url, ref)
        print(f"{branch}  {repo}  {ref}  {commit}", flush=True)
        oid = git("rev-parse", commit + "^{tree}")
        if public:
            if source_version(oid, folder) != tag.removeprefix("v"):
                raise RuntimeError(f"{repo} release {tag} does not match its manifest")
            add_release(folder, name, oid, f"{source} · [`{commit[:8]}`]({url}/commit/{commit})")
            github_releases.add(folder)
        else:
            entries.append(f"040000 tree {oid}\t{folder}")
            rows.append(f"| [{name}](./{folder}/) | {source} | [`{commit[:8]}`]({url}/commit/{commit}) |")

    # A development repository may exist before a GitHub release does.
    for folder, record in nexus.items():
        if folder in github_releases:
            continue
        oid = git("rev-parse", "--verify", f"{base}:{path}/{folder}")
        if oid != record["tree"] or source_version(oid, folder) != record["version"]:
            raise RuntimeError(f"Verify the {folder} source and update .github/nexus.json before syncing")
        add_release(folder, record["name"], oid, "Local release source")

    index = git("hash-object", "-w", "--stdin", data=("\n".join(rows) + "\n").encode())
    entries.append(f"100644 blob {index}\tREADME.md")
    return replace_directory(base, path, tree(entries))


def sync(push):
    updates = []
    for branch, path in MODULE_PATHS.items():
        base = git("rev-parse", "--verify", f"refs/remotes/origin/{branch}")
        result = snapshot(branch, base)
        if result == git("rev-parse", base + "^{tree}"):
            print(f"{branch} is up to date.")
            continue
        print(git("diff", "--stat", "--no-ext-diff", base, result, "--", path))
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
