#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = []
# ///
# lock-deps.py  D.S. Leonard 2026
# like uv lock --upgrade, but for cmake :P
# Use branch names for tags in package-sources.cmake; package-lock.cmake pins them to SHAs.
"""Maintain package-sources.cmake (loose refs) and package-lock.cmake (SHAs) for CPM.

  lock-deps.py sync   [--build BUILD] [--configure [--source DIR]] [--lock FILE] [--sources FILE] [--overrides] [--overrides-file=FILE] [--share] [--prune]
  lock-deps.py update [--build BUILD] (--all | --all-overrides | NAME ...) [same options]
  lock-deps.py check  [--lock FILE]

sync:   1. add packages from BUILD/cpm-package-lock.cmake that are missing from package-sources.cmake
        2. lock every package that is _then_ in sources but not in the lock
        Existing sources and lock entries are never touched, with one exception: a "stub"
        sources entry (no GIT_REPOSITORY, e.g. created while a CPM_<NAME>_SOURCE override was
        active) is replaced as soon as a build lock entry with a real repo shows up.
        Stubs are never written to the lock file.

update: First runs sync, then updates locks in specified package (or --all) in package-lock.cmake
        to the latest commit on the tip of the branch specified in package-sources.cmake.
        You run this to move to the latest or can change the branch first and use it to switch to,
        for example, develop branch.

        Lock-only changes are skipped: When the ref is a branch, the old pin is diffed against
        the branch tip, and if nothing outside the lock/sources files differs, (see --ignore-path)
        and the pinned commit is reachable from the tip, the old pin is kept.   A dependency's
        own lock files are never read when it is fetched, so changes that touch
        only them can't change what a consumer builds, and skipping them stops two repos
        that lock each other from chasing each other's bump commits forever.
        Tags and SHAs are always pinned exactly as written.

nolock: append "# nolock" to a package's GIT_TAG line in package-sources.cmake to leave it
        unpinned.  Its lock entry is written as "GIT_TAG <ref>  # nolock" (the same ref, no SHA,
        no network access), so CPM follows that branch at configure time.  Every sync/update
        regenerates it, so the lock never needs hand edits.  Use it for a dependency whose
        commits must never force a commit here (e.g. a demo).  A lock entry with no SHA whose
        sources entry has no "# nolock" is stale (e.g. an old hand edit) and is pinned.
        "# nolock" also works in source-overrides.cmake, separately: there it unpins only the
        local package-lock.local.cmake (following the override's GIT_TAG, else the sources
        ref).  The shared lock is then pinned from the sources repo and ref, as if that
        override didn't exist: the local build doesn't use the pin, so it has no say in it.

overrides: source-overrides.cmake (beside the lock; keep it out of git) uses the same
        CPMDeclarePackage format.  Packages are matched by NAME only.  For a package it names,
        refs are resolved at the override's GIT_REPOSITORY (typically a local clone: absolute
        or ~ paths only, so this script and the wrapper agree) and at the override's GIT_TAG if
        it has one, so you can lock a local, unpushed branch.  Only where the ref is resolved
        changes: the lock still records the sources entry's real GIT_REPOSITORY, so no local path
        leaks into it.  The pushed state is not checked here; run `check` before pushing.

        With --overrides, each sync/update also writes package-lock.local.cmake beside the lock (do not commit):
        the same pins with each overridden package's GIT_REPOSITORY replaced by the override's,
        stamped with the lock's sha256 so a stale copy can be recognized.  Point
        CPMUsePackageLock at it to build against the local clones.  An overridden package's pin
        here is resolved from the override (its GIT_TAG: a branch to follow, or a SHA to pin) and
        kept between runs; the shared lock is always resolved from package-sources.cmake as if
        there were no overrides, so local state never reaches it unless you pass --share (then
        both get the override-resolved pin).  A pull that changes the shared lock makes this file
        stale (the stamp detects it) until the next sync/update --overrides, which keeps your
        local pins and re-resolves them only when named.  Where the lock
        has no SHA (nolock in sources) or the override itself says "# nolock", the overlay
        entry has no SHA either and follows the override's GIT_TAG as written (else the
        sources ref).  Without --overrides (the default) it is deleted instead, so a build can't
        silently use a stale one.

[--overrides] || [--overrides-file=FILE]: apply source-overrides.cmake (or FILE;
        either --overrides for default of source-overrides.cmake, or --overrides=<FILENAME> to
        provide a file.  Without it the overrides file is ignored and package-lock.local.cmake
        is deleted first, so a configure after the run (including --configure here) uses the shared lock.
--all-overrides: update every package the overrides file names; implies --overrides.
--share: also write override-resolved pins to the shared lock (default: the shared lock is
        updated from package-sources.cmake only, as if there were no overrides, and the
        override-resolved pins go only into package-lock.local.cmake).

check:  clone each locked repo (blobless, bare, temporary) and verify the pinned SHA exists,
        i.e. what a fresh CPM configure needs. Catches force-pushed or deleted commits.
        Any branch or tag containing it counts; if the pin isn't on the branch named in
        package-sources.cmake (e.g. a develop SHA on a master target), that is noted and is a failure.
        Overrides are ignored: this is the check against the real remotes.  A nolock entry is
        only checked for its branch or tag still existing there.

--configure runs `cmake BUILD` with  CPM_INCLUDE_ALL_IN_PACKAGE_LOCK=ON first so the build dir's
                  cpm-package-lock.cmake is current.  It's not necessary if you already configured.
                 dsl_get_repo() already forces CPM_INCLUDE_ALL_IN_PACKAGE_LOCK=ON
                 If BUILD has no CMakeCache.txt it is created (`cmake -S SOURCE -B BUILD`, SOURCE
                 defaulting to the lock file's directory; BUILD defaulting to .csp_build when
                 --configure is used without --build) with a warning: that generic build may not
                 see the dependencies your production build does, so pass your own build dir with
                 --build when build options change dependencies, and avoid --prune on a generic build.
                 When --build is omitted, .csp_build is also configured automatically if the
                 directory or its cpm-package-lock.cmake is missing.
"""
import argparse
import fnmatch
import hashlib
import os
import re
import subprocess
import sys
import tempfile

DEFAULT_BUILD_DIR = ".csp_build"

DECLARE_BLOCK_RE = re.compile(r"^CPMDeclarePackage\(\s*([^\s)]+)(.*?)^\)", re.S | re.M)
STRIP_BLOCK_RE = re.compile(r"(?:^#[^\n]*\n)?^CPMDeclarePackage\(\s*([^\s)]+)(.*?)^\)[ \t]*\n?", re.S | re.M)
GIT_TAG_RE = re.compile(r"(\bGIT_TAG\s+)(\S+)([ \t]*#[^\n]*)?")
GIT_REPO_RE = re.compile(r"(\bGIT_REPOSITORY\s+)(\S+)")
COMMIT_SHA_RE = re.compile(r"^[0-9a-f]{40}$")

LOCK_HEADER = ("# CPM Package Lock\n# Generated by lock-deps.py from package-sources.cmake. Commit this file.\n"
               "# DO NOT EDIT BY HAND.  Branches, pins and '# nolock' go in package-sources.cmake\n\n")
SOURCES_HEADER = ("# CPM Package Sources: loose refs (branches, tags). Edit here, then run lock-deps.py.\n"
                  "# Append '# nolock' to a GIT_TAG to leave that package unpinned.\n\n")

# Files whose changes can't affect a consumer: a fetched dependency's own lock/sources
# files are never read (only the top-level project's CPM_LOCK_FILE is).
DEFAULT_IGNORE_PATHS = ["package-lock.cmake", "package-sources.cmake"]


def read_text(path):
    return open(path, encoding="utf-8").read() if os.path.exists(path) else ""


def write_if_changed(path, content):
    if read_text(path) == content:
        return False
    temp_path = path + ".tmp"
    with open(temp_path, "w", encoding="utf-8") as handle:
        handle.write(content)
    os.replace(temp_path, path)
    print(f"wrote {path}")
    return True


def parse_declarations(content):
    """-> ordered {package_name: block_text}. Commented-out entries are ignored."""
    return {match.group(1): match.group(0) for match in DECLARE_BLOCK_RE.finditer(content)}


def extract_field(block, key):
    match = re.search(rf"(?:^|\s){key}\s+(\S+)", block)
    return match.group(1) if match else None


def is_stub(block):
    """A stub has no repo to lock (override or local source). Replaceable in sources, never locked."""
    return not extract_field(block, "GIT_REPOSITORY")


COMMIT_SHA_RE = re.compile(r"^[0-9a-f]{40}$", re.IGNORECASE)
SHORT_SHA_RE = re.compile(r"^[0-9a-f]{6,39}$", re.IGNORECASE)


NOLOCK_RE = re.compile(r"#[^\n]*\bnolock\b", re.IGNORECASE)


def is_nolock(block):
    """The package asked to stay unpinned: '# nolock' in a comment inside its block."""
    return bool(NOLOCK_RE.search(block))


def is_sha_pin(block):
    """A lock entry that pins a full commit SHA (what the script writes for pinned packages)."""
    tag = extract_field(block, "GIT_TAG")
    return bool(tag and COMMIT_SHA_RE.match(tag))


def expand_short_sha(repo_url, short_sha):
    with tempfile.TemporaryDirectory() as temp_dir:
        clone_result = subprocess.run(
            ["git", "clone", "--bare", "--quiet", "--filter=blob:none", repo_url, temp_dir],
            capture_output=True,
            text=True,
            env=git_env(),
        )
        if clone_result.returncode != 0:
            sys.exit(f"git clone failed while expanding '{short_sha}' in {repo_url}: {clone_result.stderr.strip()}")
        rev_result = subprocess.run(
            ["git", "-C", temp_dir, "rev-parse", "--verify", f"{short_sha}^{{commit}}"],
            capture_output=True,
            text=True,
            env=git_env(),
        )
        if rev_result.returncode != 0:
            sys.exit(f"cannot resolve short SHA '{short_sha}' in {repo_url}")
        return rev_result.stdout.strip().lower()


def git_env():
    return dict(os.environ, GIT_TERMINAL_PROMPT="0")


def access_url_for(package_name, url):
    """An override's repo may be a local path: expand ~ and insist on absolute, so the
    script and the cmake wrapper can't disagree about what a relative path means."""
    url = os.path.expanduser(url)
    if "://" not in url and "@" not in url and not os.path.isabs(url):
        sys.exit(f"override for {package_name}: '{url}' must be an absolute path (or ~), or a URL")
    return url


def resolve_ref(repo_url, git_ref):
    """-> (sha, kind) where kind is 'sha', 'branch' or 'tag'."""
    if COMMIT_SHA_RE.match(git_ref):
        return git_ref.lower(), "sha"

    result = subprocess.run(
        [
            "git",
            "ls-remote",
            repo_url,
            f"refs/heads/{git_ref}",
            f"refs/tags/{git_ref}",
            f"refs/tags/{git_ref}^{{}}",
        ],
        capture_output=True,
        text=True,
        env=git_env(),
    )
    if result.returncode != 0:
        sys.exit(f"git ls-remote failed for {repo_url}: {result.stderr.strip()}")

    refs_by_name = {}
    for line in result.stdout.splitlines():
        commit_sha, full_ref_name = line.split("\t")
        refs_by_name[full_ref_name] = commit_sha

    candidates = (  # peeled tag first
        (f"refs/tags/{git_ref}^{{}}", "tag"),
        (f"refs/heads/{git_ref}", "branch"),
        (f"refs/tags/{git_ref}", "tag"),
    )
    for candidate, kind in candidates:
        if candidate in refs_by_name:
            return refs_by_name[candidate], kind

    if SHORT_SHA_RE.match(git_ref):
        return expand_short_sha(repo_url, git_ref.lower()), "sha"

    sys.exit(f"cannot resolve '{git_ref}' in {repo_url}")


def pin_is_reachable(package_name, repo_url, sha):
    """True if some branch or tag of the remote contains sha (what a CPM fetch needs),
    False if not, None if that can't be determined (e.g. clone failed: offline)."""
    with tempfile.TemporaryDirectory() as temp_dir:
        clone_result = subprocess.run(
            ["git", "clone", "--bare", "--quiet", "--filter=blob:none", repo_url, temp_dir],
            capture_output=True, text=True, env=git_env(),
        )
        if clone_result.returncode != 0:
            print(f"  {package_name}: clone failed, can't check pin: {clone_result.stderr.strip()}")
            return None
        exists = subprocess.run(
            ["git", "-C", temp_dir, "cat-file", "-e", f"{sha}^{{commit}}"],
            env=git_env(), stderr=subprocess.DEVNULL,
        ).returncode == 0
        if not exists:
            return False
        containing = subprocess.run(
            ["git", "-C", temp_dir, "for-each-ref", "--contains", sha,
             "--format=%(refname:short)", "refs/heads", "refs/tags"],
            capture_output=True, text=True, env=git_env(),
        ).stdout.split()
        return bool(containing)


def clear_unreachable_pins(lock_path):
    """Remove SHA-pinned lock entries that the remote can no longer serve, so a configure
    doesn't fail on them and the following sync re-pins them from package-sources.cmake.
    Entries that can't be checked (clone failed) and nolock entries are left alone."""
    lock_text = read_text(lock_path)
    unreachable = []
    for package_name, block in parse_declarations(lock_text).items():
        repo_url = extract_field(block, "GIT_REPOSITORY")
        pinned_sha = extract_field(block, "GIT_TAG")
        if not repo_url or not pinned_sha or is_nolock(block) or not COMMIT_SHA_RE.match(pinned_sha):
            continue
        if pin_is_reachable(package_name, repo_url, pinned_sha) is False:
            print(f"  {package_name}: pin {pinned_sha[:12]} is not reachable from any branch or tag "
                  f"of {repo_url}; clearing it so it gets re-pinned")
            unreachable.append(package_name)
    if unreachable:
        lock_text = STRIP_BLOCK_RE.sub(
            lambda match: "" if match.group(1) in unreachable else match.group(0), lock_text)
        write_if_changed(lock_path, re.sub(r"\n{3,}", "\n\n", lock_text))
    return unreachable

def is_ignored_path(path, ignore_patterns):
    return any(path == pattern or fnmatch.fnmatch(path, pattern) for pattern in ignore_patterns)


def only_ignored_changes(package_name, repo_url, previous_sha, tip_sha, ignore_patterns, ref_name="the branch tip"):
    """True if the old pin is still fetchable and nothing outside ignore_patterns differs
    between it and the tip.

    Fetchable means some branch or tag of the repo being resolved (the override clone when
    there is an override, else the remote) contains it, since a CPM clone gets every branch.
    A pin left behind by an amend/rebase has the same tree as its replacement but no ref
    reaches it.  The trees are compared directly, so how history got there doesn't matter.
    Any git failure (clone failed, old pin gone after a force-push) returns False, i.e. the
    caller takes the tip, which is the behavior without this feature.
    """
    with tempfile.TemporaryDirectory() as temp_dir:
        clone_result = subprocess.run(
            ["git", "clone", "--bare", "--quiet", "--filter=blob:none", repo_url, temp_dir],
            capture_output=True,
            text=True,
            env=git_env(),
        )
        if clone_result.returncode != 0:
            print(f"  {package_name}: clone failed, using branch tip: {clone_result.stderr.strip()}")
            return False

        def git(*args):
            return subprocess.run(["git", "-C", temp_dir, *args], capture_output=True, text=True, env=git_env())

        subject = git("log", "-1", "--format=%s", previous_sha).stdout.strip()
        old_pin = f'old pin {previous_sha[:12]}' + (f' "{subject}"' if subject else "")
        moving = f"re-pinning to {ref_name} {tip_sha[:12]}"

        contains_result = git("for-each-ref", "--contains", previous_sha,
                              "--format=%(refname:short)", "refs/heads", "refs/tags")
        containing = contains_result.stdout.split() if contains_result.returncode == 0 else []
        if not containing:
            print(f"  {package_name}: {old_pin} is on no branch or tag of {repo_url} "
                  f"so it can't be fetched; {moving}")
            return False

        if git("merge-base", "--is-ancestor", previous_sha, tip_sha).returncode != 0:
            print(f"  {package_name}: {old_pin} is on {', '.join(containing[:3])} but not on {ref_name}; {moving}")
            return False

        diff_result = subprocess.run(
            ["git", "-C", temp_dir, "diff", "--name-only", "--no-renames", "-z", previous_sha, tip_sha],
            capture_output=True,
            text=True,
            env=git_env(),
        )
        if diff_result.returncode != 0:
            return False
        changed_paths = [path for path in diff_result.stdout.split("\0") if path]
        return all(is_ignored_path(path, ignore_patterns) for path in changed_paths)


def lock_block(package_name, source_block, previous_lock_block, ignore_patterns, override_block=None,
               scope="shared"):
    """Sources block -> lock block with GIT_TAG '<sha> # <ref>'.

    Returns previous_lock_block (possibly None) when the sources entry is a stub, so an
    existing good pin is never lost and a stub is never written to the lock.
    ignore_patterns: paths whose changes are skipped for branch refs; None disables skipping.
    override_block: this package's entry in source-overrides.cmake, if any.  It changes where
    (and, if it has a GIT_TAG, at which ref) the SHA is resolved; the block written is still
    built from the sources entry, so the real GIT_REPOSITORY is what gets recorded.
    scope: "shared" for the committed lock, "local" when the result is a pin for the local lock only
    (only the wording of the status line differs).
    """
    repo_url = extract_field(source_block, "GIT_REPOSITORY")
    git_ref = extract_field(source_block, "GIT_TAG")
    if not repo_url or not git_ref:
        print(
            f"  {package_name}: no GIT_REPOSITORY/GIT_TAG in sources, not locked "
            f"(filled in automatically when a configure without the override runs, "
            f"or edit package-sources.cmake)"
        )
        return previous_lock_block

    access_url, access_ref = repo_url, git_ref  # where the shared pin is resolved
    local_url, local_ref = repo_url, git_ref    # where the local lock fetches from / what it follows
    if override_block:
        local_url = access_url_for(package_name, extract_field(override_block, "GIT_REPOSITORY") or repo_url)
        local_ref = extract_field(override_block, "GIT_TAG") or git_ref
        if not is_nolock(override_block):
            # the local lock uses the shared pin, so it is resolved from the override too.  An
            # unpinned (nolock) override doesn't use it, so it has no say in the shared pin.
            access_url, access_ref = local_url, local_ref
    # one line per package: name the override only when it really changes where/what is resolved
    differs = (access_url, access_ref) != (repo_url, git_ref)
    where = f" @ {access_url} (override)" if differs else ""
    # what the local lock (overlay) does for this package when it is unpinned there
    local_differs = (local_url, local_ref) != (repo_url, git_ref)
    local_unpinned = bool(override_block) and (is_nolock(override_block) or (is_nolock(source_block) and local_differs))
    local_note = (f"; local lock: unpinned, follows {local_ref}" + (f" @ {local_url}" if local_url != repo_url else "")
                  if local_unpinned else "")
    if not local_unpinned and differs and local_url != repo_url:
        local_note = f"; local lock: same pin, fetched from {local_url}"
    # the shared pin is resolved from the override's ref/repo when there is one: say so
    head = f"shared lock pinned from {access_ref}{where}" if differs else access_ref
    if scope == "local":
        head, local_note = f"local lock pinned from {access_ref}{where}", ""

    if is_nolock(source_block):  # unpinned by request: same ref, no resolving, no network
        old_tag = extract_field(previous_lock_block, "GIT_TAG") if previous_lock_block else None
        if previous_lock_block is None:
            was = ""
        elif is_sha_pin(previous_lock_block):
            was = f" (was pinned at {old_tag[:12]})"
        elif is_nolock(previous_lock_block) and old_tag == git_ref:
            was = " (unchanged)"
        else:
            was = f" (was following {old_tag})"
        print(f"  {package_name}: shared lock unpinned, follows {git_ref}{was}{local_note}")
        return GIT_TAG_RE.sub(lambda match: f"{match.group(1)}{git_ref}  # nolock", source_block, count=1)

    resolved_sha, ref_kind = resolve_ref(access_url, access_ref)
    kept_pin = False
    previous_tag = extract_field(previous_lock_block, "GIT_TAG") if previous_lock_block else None
    previous_sha = previous_tag.lower() if previous_tag and COMMIT_SHA_RE.match(previous_tag) else None

    if (
            ignore_patterns is not None
            and ref_kind == "branch"
            and previous_sha
            and resolved_sha != previous_sha
            and only_ignored_changes(package_name, access_url, previous_sha, resolved_sha, ignore_patterns, access_ref)
    ):
        print(f"  {package_name}: only lock files changed since {previous_sha[:12]}, keeping pin{where}{local_note}")
        resolved_sha = previous_sha
        kept_pin = True

    if resolved_sha != previous_sha:
        print(
            f"  {package_name}: {head} -> {resolved_sha[:12]}"
            + (f" (was {previous_sha[:12]})" if previous_sha
               else " (was unpinned)" if previous_lock_block is not None else "")
            + local_note
        )
    elif not kept_pin:
        print(f"  {package_name}: {head} unchanged at {resolved_sha[:12]}{local_note}")
    tag_value = resolved_sha if resolved_sha == access_ref else f"{resolved_sha} # {access_ref}"
    return GIT_TAG_RE.sub(lambda match: match.group(1) + tag_value, source_block, count=1)


def override_differs(package_name, source_block, override_block):
    """True if the override changes where, or at which ref, the package is resolved."""
    repo_url = extract_field(source_block, "GIT_REPOSITORY")
    git_ref = extract_field(source_block, "GIT_TAG")
    if not repo_url or not git_ref:
        return False
    override_repo = extract_field(override_block, "GIT_REPOSITORY")
    url = access_url_for(package_name, override_repo) if override_repo else repo_url
    ref = extract_field(override_block, "GIT_TAG") or git_ref
    return (url, ref) != (repo_url, git_ref)


def read_previous_local_entries(overlay_path):
    """The previous overlay's entries, which hold the local pins kept between runs.
    They are kept whatever the overrides file says now; only naming the package re-resolves."""
    return parse_declarations(read_text(overlay_path))

def write_overlay(overlay_path, lock_path, override_entries, source_entries, local_pins=None):
    """Derived, uncommitted copy of the lock: same pins, but each overridden package's
    GIT_REPOSITORY is the override's.  Stamped with the lock's sha256 so the consumer can
    refuse a stale copy.  Removed when nothing applies.  -> True if the file changed.
    local_pins: {name: sha} for overridden packages whose pin was resolved from the override
    (without --share the shared lock holds the shared pin instead)."""
    local_pins = local_pins or {}
    lock_entries = parse_declarations(read_text(lock_path))
    overridden = {
        name for name in lock_entries
        if name in override_entries
           and (name in local_pins or extract_field(override_entries[name], "GIT_REPOSITORY")
                or is_nolock(override_entries[name]))
    }
    if not overridden:
        if os.path.exists(overlay_path):
            os.remove(overlay_path)
            print(f"removed {overlay_path}")
            return True
        return False
    with open(lock_path, "rb") as handle:
        stamp = hashlib.sha256(handle.read()).hexdigest()
    output_lines = [
        "# CPM Package Lock with local overrides. Generated by lock-deps.py, do not commit.\n"
        "# DO NOT EDIT BY HAND.  Place branches OR pins in source-overrides.cmake\n\n"
        f"# lock-sha256: {stamp}\n\n"
    ]
    for name, block in lock_entries.items():
        if name in overridden:
            override_repo = extract_field(override_entries[name], "GIT_REPOSITORY")
            if override_repo:
                url = access_url_for(name, override_repo)
                block = GIT_REPO_RE.sub(lambda match: match.group(1) + url, block, count=1)
            ref = extract_field(override_entries[name], "GIT_TAG")
            source_block = source_entries.get(name)
            local_ref = ref or (extract_field(source_block, "GIT_TAG") if source_block else None)
            if name in local_pins:  # pinned locally from the override: the shared lock has its own pin
                block = GIT_TAG_RE.sub(
                    lambda match: f"{match.group(1)}{local_pins[name]} # {local_ref or 'override'} (override)",
                    block, count=1)
            elif is_nolock(override_entries[name]) and is_sha_pin(block) and local_ref:
                # unpinned locally only: the shared lock keeps its SHA, the overlay follows the ref
                block = GIT_TAG_RE.sub(lambda match: f"{match.group(1)}{local_ref}  # nolock (override)", block, count=1)
            elif ref and not is_sha_pin(block):  # nolock entry: no SHA to protect, so the override's ref applies
                block = GIT_TAG_RE.sub(lambda match: f"{match.group(1)}{ref}  # nolock (override)", block, count=1)
            elif ref and not COMMIT_SHA_RE.match(ref):  # comment only: the pin is still the lock's SHA
                block = GIT_TAG_RE.sub(
                    lambda match: f"{match.group(1)}{match.group(2)} # {ref} (override)"
                    if COMMIT_SHA_RE.match(match.group(2)) else match.group(0),
                    block,
                    count=1,
                )
        output_lines.append(f"# {name}\n{block}\n\n")
    return write_if_changed(overlay_path, "".join(output_lines))


def check_lockfile(lock_path, sources_path):
    lock_entries = parse_declarations(read_text(lock_path))
    source_entries = parse_declarations(read_text(sources_path))
    if not lock_entries:
        sys.exit(f"no entries in {lock_path}")
    failures = 0
    for package_name, block in lock_entries.items():
        repo_url = extract_field(block, "GIT_REPOSITORY")
        pinned_sha = extract_field(block, "GIT_TAG")
        if repo_url and pinned_sha and is_nolock(block) and not COMMIT_SHA_RE.match(pinned_sha):
            found = subprocess.run(
                ["git", "ls-remote", repo_url, f"refs/heads/{pinned_sha}", f"refs/tags/{pinned_sha}"],
                capture_output=True, text=True, env=git_env(),
            )
            if found.returncode == 0 and found.stdout.strip():
                print(f"  {package_name}: nolock, follows {pinned_sha} (exists)")
            else:
                print(f"  {package_name}: nolock, but {pinned_sha} was not found in {repo_url}")
                failures += 1
            continue
        if not repo_url or not pinned_sha or not COMMIT_SHA_RE.match(pinned_sha):
            print(f"  {package_name}: not a SHA pin and not nolock, skipped")
            continue
        with tempfile.TemporaryDirectory() as temp_dir:
            clone_result = subprocess.run(
                ["git", "clone", "--bare", "--quiet", "--filter=blob:none", repo_url, temp_dir],
                capture_output=True,
                text=True,
                env=git_env(),
            )
            if clone_result.returncode != 0:
                print(f"  {package_name}: clone failed: {clone_result.stderr.strip()}")
                failures += 1
                continue
            commit_exists = (
                    subprocess.run(
                        ["git", "-C", temp_dir, "cat-file", "-e", f"{pinned_sha}^{{commit}}"],
                        env=git_env(),
                        stderr=subprocess.DEVNULL,
                    ).returncode
                    == 0
            )
            containing = []
            if commit_exists:
                containing = subprocess.run(
                    ["git", "-C", temp_dir, "for-each-ref", "--contains", pinned_sha,
                     "--format=%(refname:short)", "refs/heads", "refs/tags"],
                    capture_output=True,
                    text=True,
                    env=git_env(),
                ).stdout.split()
        # fetchable is what a fresh configure needs; the sources ref is only a note
        source_block = source_entries.get(package_name)
        source_ref = extract_field(source_block, "GIT_TAG") if source_block else None
        on_target = (
                not source_ref or not containing
                or COMMIT_SHA_RE.match(source_ref) or SHORT_SHA_RE.match(source_ref)  # pinned in sources: nothing to compare
                or source_ref in containing
        )
        if not commit_exists:
            print(f"  {package_name}: {pinned_sha[:12]} MISSING from remote "
                  f"(not pushed, or history rewritten: update {package_name})")
            failures += 1
        elif not on_target:
            print(f"  {package_name}: {pinned_sha[:12]} is not on {source_ref} "
                  f"(on: {', '.join(containing[:3])}); merge or push it, or update {package_name}")
            failures += 1
        else:
            print(f"  {package_name}: {pinned_sha[:12]} ok")
        failures += not commit_exists
    sys.exit(1 if failures else 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("cmd", choices=["sync", "update", "check"])
    parser.add_argument("names", nargs="*", help="update: packages to re-resolve")
    parser.add_argument("--build", help="CMake build dir (sync/update)")
    parser.add_argument("--configure", action="store_true", help="run cmake on the build dir first")
    parser.add_argument("--source", help="project source dir, used only when --configure has to create the "
                                         "build dir (default: the lock file's directory)")
    parser.add_argument("--lock", default="package-lock.cmake")
    parser.add_argument("--sources", help="default: package-sources.cmake beside the lock")
    parser.add_argument("--overrides", action="store_true",default=False,
                        help="apply local overrides from source-overrides.cmake file beside the lock"
                             "Without it overrides are ignored and "
                             "package-lock.local.cmake is deleted")
    parser.add_argument("--overrides-file",  default=None, metavar="FILE",
                        help="Applies local overrides from <FILE>, beside the lock file. Default: source-overrides.cmake")
    parser.add_argument("--share", action="store_true",
                        help="allow lock writes driven by active overrides to update the shared lock file")
    parser.add_argument("--all", action="store_true",
                        help="update: every package in sources (even one a failed configure never recorded)")
    parser.add_argument("--prune", action="store_true", help="drop entries no longer in the CMake project")
    parser.add_argument("--all-overrides", action="store_true",
                        help="update: every package the overrides file names (implies --overrides)")
    parser.add_argument(
        "--ignore-path",
        action="append",
        default=[],
        metavar="PATTERN",
        help="also treat changes touching only this repo-relative path/glob as lock-only "
             f"(repeatable; defaults: {', '.join(DEFAULT_IGNORE_PATHS)})",
    )
    parser.add_argument(
        "--no-skip-lock-commits",
        action="store_true",
        help="pin branch refs to the exact branch tip, even if the changes only touch lock files",
    )
    args = parser.parse_intermixed_args()

    if args.cmd == "check":
        check_lock_path = os.path.abspath(args.lock)
        check_lockfile(
            check_lock_path,
            os.path.abspath(args.sources or os.path.join(os.path.dirname(check_lock_path), "package-sources.cmake")),
        )
    if args.overrides_file:
        args.overrides = True
    if args.overrides_file is not None and not os.path.isfile(os.path.expanduser(args.overrides_file)):
        sys.exit(f"'{args.overrides_file}' is not a file")
    using_default_build = not args.build
    build_dir = args.build or DEFAULT_BUILD_DIR
    if not build_dir:
        sys.exit("--build is required")
    if args.cmd == "sync" and (args.names or args.all or args.all_overrides):
        sys.exit("sync takes no package names; use 'update' to re-resolve")
    if args.all_overrides and (args.all or args.names):
        sys.exit("--all-overrides can't be combined with --all or package names")
    if args.cmd == "update" and not (args.all or args.names or args.all_overrides):
        sys.exit("update needs --all, --all-overrides or package names")

    ignore_patterns = None if args.no_skip_lock_commits else [*DEFAULT_IGNORE_PATHS, *args.ignore_path]

    lock_path = os.path.abspath(args.lock)
    sources_path = os.path.abspath(
        args.sources or os.path.join(os.path.dirname(lock_path), "package-sources.cmake")
    )
    apply_overrides = args.overrides or args.all_overrides
    if args.overrides_file:
        overrides_path = os.path.abspath(os.path.expanduser(args.overrides_file))
    else:
        overrides_path = os.path.join(os.path.dirname(lock_path), "source-overrides.cmake")

    overlay_path = os.path.join(os.path.dirname(lock_path), "package-lock.local.cmake")

    if not apply_overrides:
        # by default nothing local applies: drop the (reproducible) overlay before any configure so
        # a build can't silently use a stale one, and say so if an overrides file is lying around
        if os.path.exists(overlay_path):
            os.remove(overlay_path)
            print(f"removed {overlay_path} (overrides not applied; pass --overrides to apply them)")
        if os.path.exists(overrides_path):
            print(f"  {os.path.basename(overrides_path)} present, not applied (pass --overrides to apply it)")

    build_lock_path = os.path.join(build_dir, "cpm-package-lock.cmake")
    should_configure = args.configure or (
            using_default_build and (not os.path.isdir(build_dir) or not os.path.exists(build_lock_path))
    )
    if should_configure:
        clear_unreachable_pins(lock_path)
        if os.path.exists(os.path.join(build_dir, "CMakeCache.txt")):
            cmake_cmd = ["cmake", "-DCPM_INCLUDE_ALL_IN_PACKAGE_LOCK=ON", build_dir]
        else:
            source_dir = os.path.abspath(args.source or os.path.dirname(lock_path))
            print(
                f"  No build in directory {build_dir}.  Creating a new one from {source_dir}, but its deps\n"
                f"  could differ from your production build.  Provide your build dir as --build BUILD_DIR\n"
                f"  if build options can change dependencies, and avoid --prune on a generic build."
            )
            if args.prune:
                print("  WARNING: --prune with a generic build deletes entries your other configurations may need.")
            cmake_cmd = ["cmake", "-S", source_dir, "-B", build_dir, "-DCPM_INCLUDE_ALL_IN_PACKAGE_LOCK=ON"]
        print("  " + " ".join(cmake_cmd))
        if subprocess.run(cmake_cmd).returncode != 0:
            sys.exit("cmake configure failed")

    build_lock_entries = parse_declarations(read_text(build_lock_path))
    if not build_lock_entries:
        sys.exit(
            "no entries in the build dir's cpm-package-lock.cmake "
            "(configure with CPM_INCLUDE_ALL_IN_PACKAGE_LOCK=ON, or pass --configure)"
        )

    sources_original = read_text(sources_path)
    sources_text = sources_original
    source_entries = parse_declarations(sources_text)
    lock_entries = parse_declarations(read_text(lock_path))
    guard_override_entries = parse_declarations(read_text(overrides_path))  # always: keeps local URLs out of sources
    override_entries = guard_override_entries if apply_overrides else {}
    previous_local_entries = read_previous_local_entries(overlay_path) if apply_overrides else {}
    local_pins = {}  # {name: sha}: overridden packages' own pins, for the local lock only (unless --share)

    # 1. merge new packages into sources. Real entries win; stubs are replaceable.
    for package_name, block in build_lock_entries.items():
        existing = source_entries.get(package_name)
        override = guard_override_entries.get(package_name)
        override_repo = extract_field(override, "GIT_REPOSITORY") if override else None
        if override_repo and extract_field(block, "GIT_REPOSITORY") == access_url_for(package_name, override_repo):
            # the build used the local override URL: never copy that into sources
            if existing is None or is_stub(existing):
                print(f"  {package_name}: build used the override URL; add its real entry to sources by hand")
            continue
        if existing is not None and not is_stub(existing):
            continue  # real entry: user's, never touched
        if existing is not None and is_stub(block):
            continue  # stub replacing stub: nothing to gain
        if existing is not None:
            sources_text = sources_text.replace(existing, block)
            print(f"  {package_name}: stub in sources replaced with real entry")
        else:
            sources_text = (sources_text or SOURCES_HEADER).rstrip("\n") + f"\n\n# {package_name}\n{block}\n"
            print(f"  {package_name}: added to sources ({extract_field(block, 'GIT_TAG')})")
        source_entries[package_name] = block

    # prune packages that left the CMake project
    all_known_packages = list(dict.fromkeys([*source_entries, *lock_entries]))
    for package_name in [name for name in all_known_packages if name not in build_lock_entries]:
        if args.prune:
            print(f"  {package_name}: no longer in project, pruned")
            source_entries.pop(package_name, None)
            lock_entries.pop(package_name, None)
            sources_text = STRIP_BLOCK_RE.sub(
                lambda match: "" if match.group(1) == package_name else match.group(0),
                sources_text,
            )
        else:
            print(f"  {package_name}: not in this configure, keeping (use --prune to drop)")
    sources_text = re.sub(r"\n{3,}", "\n\n", sources_text)

    if args.all_overrides:
        packages_to_refresh = {name for name in override_entries if name in source_entries}
        for name in override_entries:
            if name not in source_entries:
                print(f"  {name}: in the overrides file but not in sources, ignored")
        if not packages_to_refresh:
            print("  --all-overrides: no overridden packages to update")
    else:
        packages_to_refresh = set(source_entries) if args.all else set(args.names)
    unknown_packages = packages_to_refresh - set(source_entries)
    if unknown_packages:
        sys.exit(f"unknown package '{next(iter(unknown_packages))}'")

    # 2. lock what is unpinned (in sources, not in lock), nolock entries, and anything update was asked for
    output_lines = [LOCK_HEADER]
    ordered_packages = dict.fromkeys([*source_entries, *lock_entries])
    for package_name in ordered_packages:
        previous_lock_block = lock_entries.get(package_name)
        in_sources = package_name in source_entries
        nolock = in_sources and is_nolock(source_entries[package_name])
        unpinned_lock = previous_lock_block is not None and not is_sha_pin(previous_lock_block)
        needs_lock = in_sources and (
                previous_lock_block is None
                or nolock  # regenerated every run: cheap, and a newly added marker takes effect
                or unpinned_lock
                or package_name in packages_to_refresh
        )
        override_block = override_entries.get(package_name)
        # Shared lock: resolved from sources as if there were no overrides, unless --share.  A nolock
        # override or nolock sources never influence the shared pin; they are passed along only so
        # the status line can describe the local lock.
        shared_override = override_block if (
                args.share or nolock or (override_block and is_nolock(override_block))) else None
        if in_sources and unpinned_lock and not nolock:
            print(f"  {package_name}: lock entry has no SHA but sources has no '# nolock'; pinning it")
        if needs_lock:
            block = lock_block(
                package_name,
                source_entries[package_name],
                previous_lock_block,
                ignore_patterns,
                shared_override,
            )
        else:
            block = previous_lock_block  # already locked: untouched
        # Local lock: an overridden package keeps its own pin, resolved from the override and written
        # only to the overlay.  (With --share the shared block above already is the override's pin.)
        if (in_sources and apply_overrides and not args.share and not nolock and override_block
                and not is_nolock(override_block)
                and override_differs(package_name, source_entries[package_name], override_block)):
            previous_local = previous_local_entries.get(package_name)
            if previous_local is None or not is_sha_pin(previous_local) or package_name in packages_to_refresh:
                local_block = lock_block(
                    package_name,
                    source_entries[package_name],
                    previous_local or previous_lock_block,
                    ignore_patterns,
                    override_block,
                    scope="local",
                    )
                local_sha = extract_field(local_block, "GIT_TAG") if local_block else None
                if local_sha and COMMIT_SHA_RE.match(local_sha):
                    local_pins[package_name] = local_sha.lower()
            else:
                local_pins[package_name] = extract_field(previous_local, "GIT_TAG").lower()
        if block is None:
            continue  # stub with no prior pin: leave it out of the lock
        output_lines.append(f"# {package_name}\n{block}\n\n")

    any_change = False
    if sources_text != sources_original:
        any_change |= write_if_changed(sources_path, sources_text)
    any_change |= write_if_changed(lock_path, "".join(output_lines))
    any_change |= write_overlay(overlay_path, lock_path, override_entries, source_entries, local_pins)
    if not any_change:
        print("up to date")


if __name__ == "__main__":
    main()