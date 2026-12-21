"""Publish a tested portable build from the Chanda main branch using Git Credential Manager."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import zipfile
from urllib.error import HTTPError
from urllib.parse import urlencode, urlsplit
from urllib.request import HTTPRedirectHandler, Request, build_opener


ROOT = Path(__file__).resolve().parents[1]
REPO = "FakeMuskElon/chanda"
REPO_ID = 1497032014
API = f"https://api.github.com/repos/{REPO}"


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def publish(tag, commit, built_archive):
    if not re.fullmatch(r"v\d+\.\d+\.\d+", tag):
        raise ValueError("Invalid version tag")
    if git("branch", "--show-current") != "main" or git("rev-parse", "HEAD") != commit or git("status", "--porcelain"):
        raise ValueError("The branch or working tree changed during the build. Rebuild the committed version.")
    if git("remote", "get-url", "--push", "origin") != f"https://github.com/{REPO}.git":
        raise ValueError("Unexpected Git push destination")
    version = tag[1:]
    if f"project(Chanda VERSION {version} LANGUAGES" not in (ROOT / "CMakeLists.txt").read_text(encoding="utf-8"):
        raise ValueError("Tag and project version differ")
    archive = Path(built_archive).resolve()
    if archive.parent != ROOT / "dist" or not re.fullmatch(
            rf"Chanda-{re.escape(version)}-Windows-(x86|x64|arm64)-portable\.zip", archive.name):
        raise ValueError("Unexpected portable archive")
    with zipfile.ZipFile(archive) as package:
        names = set(package.namelist())
        required = {"Chanda.exe", "qt.conf", "Chanda.portable", "plugins/platforms/qwindows.dll"}
        if not required <= names or package.testzip():
            raise ValueError("Incomplete or corrupt portable archive")
        if any(name.lower().startswith(("data/", "aiassist/", ".git/", ".codex/")) or
               name.lower().endswith((".eml", ".ini", ".log", ".key", ".pem", ".pfx", ".pdb"))
               for name in names):
            raise ValueError("Unexpected personal or development files in the portable archive")
    with archive.open("rb") as stream:
        digest = hashlib.sha256()
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    token = os.environ.get("GH_TOKEN")
    if not token:
        filled = subprocess.run(["git", "credential", "fill"], cwd=ROOT, capture_output=True, check=True,
                                input=b"protocol=https\nhost=github.com\nusername=FakeMuskElon\n\n")
        token = dict(line.split(b"=", 1) for line in filled.stdout.splitlines() if b"=" in line)[b"password"].decode()
    opener = build_opener(NoRedirect())

    def api(url, method="GET", data=None, headers=None):
        if urlsplit(url).hostname not in ("api.github.com", "uploads.github.com") or urlsplit(url).scheme != "https":
            raise ValueError("Unexpected GitHub API destination")
        request = Request(url, method=method, data=data, headers={
            "Authorization": "Bearer " + token, "Accept": "application/vnd.github+json",
            "User-Agent": "Chanda-release", "Content-Type": "application/json", **(headers or {})})
        with opener.open(request, timeout=180) as response:
            body = response.read()
            return json.loads(body) if body else None

    repository = api(API)
    if repository["id"] != REPO_ID or repository["full_name"] != REPO or not repository["permissions"]["push"]:
        raise ValueError("Expected write access to the original Chanda repository")
    if git("tag", "--list", tag):
        if git("rev-parse", tag + "^{commit}") != commit:
            raise ValueError("Version already belongs to a different commit. Increment the project version.")
    else:
        git("tag", tag, commit)
    git("push", "--quiet", "--atomic", "origin", f"{commit}:refs/heads/main", f"refs/tags/{tag}")

    try:
        release = api(f"{API}/releases/tags/{tag}")
    except HTTPError as exc:
        if exc.code != 404:
            raise
        # Some GitHub installations omit drafts from the lookup by tag.
        release = next((r for r in api(API + "/releases?per_page=100") if r["tag_name"] == tag), None)
    if not release:
        notes = ROOT / "windows" / "releases" / f"{tag}.md"
        release = api(API + "/releases", "POST", json.dumps({
            "tag_name": tag, "name": f"чанда {version}", "draft": True, "generate_release_notes": True,
            **({"body": notes.read_text(encoding="utf-8")} if notes.is_file() else {}),
        }).encode())
    asset = next((a for a in release["assets"] if a["name"] == archive.name), None)
    if asset and asset["state"] == "starter" and not asset["size"] and release["draft"]:
        api(asset["url"], "DELETE")
        asset = None
    if not asset:
        target = release["upload_url"].split("{")[0] + "?" + urlencode({"name": archive.name})
        with archive.open("rb") as stream:
            asset = api(target, "POST", stream, {"Content-Type": "application/zip", "Content-Length": str(archive.stat().st_size)})
    if (asset["state"] != "uploaded" or asset["size"] != archive.stat().st_size
            or asset.get("digest") != "sha256:" + digest.hexdigest()):
        raise ValueError("The release asset is incomplete or differs from the tested build")
    if release["draft"]:
        release = api(release["url"], "PATCH", b'{"draft":false,"prerelease":false,"make_latest":"true"}')
    print("Release:", release["html_url"])
    print("Download:", f"https://github.com/{REPO}/releases/download/{tag}/{archive.name}")


if __name__ == "__main__":
    publish(*sys.argv[1:])
