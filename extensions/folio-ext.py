#!/usr/bin/env python3
"""Optional VSIX manager; no runtime starts unless explicitly requested."""

import argparse
import concurrent.futures
import ctypes
import errno
import hashlib
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import tempfile
import urllib.parse
import urllib.request
import zipfile

BASE = (
    pathlib.Path(os.environ.get("XDG_DATA_HOME", pathlib.Path.home() / ".local/share"))
    / "folio"
    / "extensions"
)
CACHE = (
    pathlib.Path(os.environ.get("XDG_CACHE_HOME", pathlib.Path.home() / ".cache"))
    / "folio"
    / "extensions"
)
ICON_LIMIT = 768 * 1024
TEXT_LIMIT = 512 * 1024
LIMIT = 128 * 1024 * 1024
JSON_LIMIT = 2 * 1024 * 1024
MANIFEST_LIMIT = 1024 * 1024
MAX_ENTRIES = 20000
ALLOWED_HOST = "open-vsx.org"
# Open VSX serves VSIX files from its Eclipse CDN after a redirect.  The API
# host stays the only place metadata and the expected SHA-256 come from.
DOWNLOAD_HOSTS = (ALLOWED_HOST, "openvsx.eclipsecontent.org")


def ident(value):
    if not isinstance(value, str) or not re.fullmatch(
        r"[A-Za-z0-9_-]+\.[A-Za-z0-9_.-]+", value
    ) or ".." in value:
        raise ValueError("invalid extension ID")
    return value.lower()


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def entry(root, rel):
    path = (root / rel).resolve()
    if not path.is_relative_to(root.resolve()) or not path.is_file():
        raise ValueError("invalid extension path")
    return path


def validate_open_vsx_url(url, hosts=(ALLOWED_HOST,)):
    parsed = urllib.parse.urlparse(url)
    if (
        parsed.scheme != "https"
        or parsed.hostname not in hosts
        or parsed.username is not None
        or parsed.password is not None
        or parsed.port not in (None, 443)
    ):
        raise ValueError("unexpected download host; download VSIX manually")
    return url


class ValidatingRedirectHandler(urllib.request.HTTPRedirectHandler):
    max_redirections = 5

    def __init__(self, hosts=(ALLOWED_HOST,)):
        super().__init__()
        self.hosts = hosts

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        validate_open_vsx_url(newurl, self.hosts)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def open_validated(url, timeout, hosts=(ALLOWED_HOST,)):
    validate_open_vsx_url(url)
    opener = urllib.request.build_opener(ValidatingRedirectHandler(hosts))
    request = urllib.request.Request(url, headers={"User-Agent": "Folio"})
    response = opener.open(request, timeout=timeout)
    validate_open_vsx_url(response.geturl(), hosts)
    return response


def read_json_url(url, timeout=20):
    with open_validated(url, timeout) as response:
        data = response.read(JSON_LIMIT + 1)
    if len(data) > JSON_LIMIT:
        raise ValueError("Open VSX response too large")
    return json.loads(data)


def rename_no_replace(source, destination):
    """Atomically publish source only if destination does not exist."""
    syscall_numbers = {
        "x86_64": 316,
        "AMD64": 316,
        "i386": 353,
        "i686": 353,
        "armv7l": 382,
        "armv6l": 382,
        "aarch64": 276,
        "arm64": 276,
        "riscv64": 276,
    }
    number = syscall_numbers.get(platform.machine())
    if number is not None:
        libc = ctypes.CDLL(None, use_errno=True)
        result = libc.syscall(
            number,
            -100,  # AT_FDCWD
            os.fsencode(source),
            -100,
            os.fsencode(destination),
            1,  # RENAME_NOREPLACE
        )
        if result == 0:
            return
        error = ctypes.get_errno()
        if error == errno.EEXIST:
            raise ValueError("already installed; remove first")
        if error not in (errno.ENOSYS, errno.EINVAL):
            raise OSError(error, os.strerror(error), str(destination))

    # Portable fallback: claim the destination first, then move children.
    # This cannot replace an existing extension, though publication is not
    # atomic on platforms without renameat2.
    try:
        destination.mkdir()
    except FileExistsError:
        raise ValueError("already installed; remove first") from None
    try:
        for child in source.iterdir():
            child.rename(destination / child.name)
        source.rmdir()
    except BaseException:
        shutil.rmtree(destination, ignore_errors=True)
        raise


def install(file):
    BASE.mkdir(parents=True, exist_ok=True, mode=0o700)
    with tempfile.TemporaryDirectory(dir=BASE) as td, zipfile.ZipFile(file) as archive:
        staging = pathlib.Path(td) / "extension"
        staging.mkdir()
        total = 0
        seen = set()
        entries = archive.infolist()
        if len(entries) > MAX_ENTRIES:
            raise ValueError("VSIX exceeds extraction budget")

        for info in entries:
            if not info.filename.startswith("extension/"):
                continue
            rel = pathlib.PurePosixPath(info.filename[len("extension/"):])
            if not rel.parts:
                continue
            mode_type = (info.external_attr >> 16) & 0o170000
            if (
                rel.is_absolute()
                or any(part in ("", ".", "..") for part in rel.parts)
                or "\\" in str(rel)
                or "\x00" in str(rel)
                or info.flag_bits & 0x1
                or mode_type not in (0, 0o040000, 0o100000)
            ):
                raise ValueError("unsafe VSIX entry")
            destination = staging.joinpath(*rel.parts)
            if destination in seen:
                raise ValueError("duplicate entry")
            seen.add(destination)

            if info.is_dir():
                destination.mkdir(parents=True, exist_ok=True)
                continue
            if destination.exists() or destination.is_symlink():
                raise ValueError("duplicate entry")
            destination.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(info) as source, destination.open("xb") as output:
                while True:
                    chunk = source.read(65536)
                    if not chunk:
                        break
                    total += len(chunk)
                    if total > LIMIT:
                        raise ValueError("VSIX exceeds extraction budget")
                    output.write(chunk)

        manifest_path = staging / "package.json"
        if not manifest_path.is_file() or manifest_path.stat().st_size > MANIFEST_LIMIT:
            raise ValueError("invalid extension manifest")
        manifest = read(manifest_path)
        if not isinstance(manifest, dict):
            raise ValueError("invalid extension manifest")
        extension_id = ident(manifest["publisher"] + "." + manifest["name"])
        rename_no_replace(staging, BASE / extension_id)
        print("Installed", extension_id, "(not executed)")


HEX6 = re.compile(r"#[0-9a-fA-F]{6}")


def color6(value):
    """Return #rrggbb for #rgb, #rrggbb or #rrggbbaa; None otherwise."""
    if not isinstance(value, str):
        return None
    if re.fullmatch(r"#[0-9a-fA-F]{3}", value):
        return "#" + "".join(ch * 2 for ch in value[1:]).lower()
    if re.fullmatch(r"#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?", value):
        return value[:7].lower()
    return None


def load_theme_file(root, rel, depth=0):
    """Load a VS Code theme, following relative "include" chains."""
    if depth > 4:
        raise ValueError("theme include chain too deep")
    path = entry(root, rel)
    value = read_jsonc(path)
    if not isinstance(value, dict):
        raise ValueError("invalid theme file")
    include = value.get("include")
    if isinstance(include, str):
        base_rel = str(pathlib.PurePosixPath(rel).parent / include)
        base = load_theme_file(root, base_rel, depth + 1)
        colors = dict(base.get("colors", {}))
        colors.update(value.get("colors", {}) or {})
        tokens = list(base.get("tokenColors", []) or []) + list(
            value.get("tokenColors", []) or [])
        value = dict(value, colors=colors, tokenColors=tokens)
    return value


SYNTAX_SCOPES = {
    "comment": ("comment",),
    "string": ("string",),
    "number": ("constant.numeric", "constant"),
    "keyword": ("keyword.control", "keyword", "storage.modifier"),
    "type": ("entity.name.type", "storage.type", "support.type",
             "entity.name.class", "support.class"),
    "function": ("entity.name.function", "support.function", "meta.function-call"),
    "operator": ("keyword.operator", "punctuation"),
    "preprocessor": ("meta.preprocessor", "keyword.control.directive",
                     "keyword.control.import"),
}


def syntax_colors(tokens):
    """Pick a foreground for each Folio token kind from TextMate rules."""
    best = {}
    for rule in tokens if isinstance(tokens, list) else []:
        if not isinstance(rule, dict):
            continue
        settings = rule.get("settings") or {}
        fg = color6(settings.get("foreground"))
        if not fg:
            continue
        scopes = rule.get("scope", "")
        if isinstance(scopes, str):
            scopes = [part.strip() for part in scopes.split(",")]
        if not isinstance(scopes, list):
            continue
        for scope in scopes:
            if not isinstance(scope, str) or " " in scope.strip():
                continue  # descendant selectors are too specific
            scope = scope.strip()
            for kind, prefixes in SYNTAX_SCOPES.items():
                for rank, prefix in enumerate(prefixes):
                    if scope == prefix or scope.startswith(prefix + "."):
                        # prefer earlier prefixes, then shorter (broader) scopes
                        score = (rank, scope.count("."))
                        if kind not in best or score < best[kind][0]:
                            best[kind] = (score, fg)
    return {kind: value[1] for kind, value in best.items()}


def theme(extension_id, index, out):
    root = BASE / ident(extension_id)
    manifest = read(root / "package.json")
    theme_entry = manifest["contributes"]["themes"][index]
    value = load_theme_file(root, theme_entry["path"])
    typ = "light" if theme_entry.get("uiTheme") in ("vs", "hc-light") else "dark"
    colors = value.get("colors", {}) or {}
    mapped = {}
    mapping = {
        "editor.background": ("editor.background",),
        "editor.foreground": ("editor.foreground", "foreground"),
        "sidebar.background": ("sideBar.background", "editor.background"),
        "activityBar.background": ("activityBar.background", "sideBar.background"),
        "statusBar.background": ("statusBar.background",),
        "panel.background": ("panel.background", "editor.background"),
        "titleBar.background": ("titleBar.activeBackground", "sideBar.background"),
        "text.secondary": ("descriptionForeground", "sideBar.foreground"),
        "text.muted": ("editorLineNumber.foreground", "disabledForeground"),
        "border": ("sideBar.border", "panel.border", "editorGroup.border",
                   "contrastBorder"),
        "accent": ("button.background", "activityBarBadge.background", "focusBorder"),
        "sidebar.selection": ("list.activeSelectionBackground",
                              "list.inactiveSelectionBackground"),
        "hover": ("list.hoverBackground",),
    }
    for dest, sources in mapping.items():
        for source in sources:
            color = color6(colors.get(source))
            if color:
                mapped[dest] = color
                break
    syntax = syntax_colors(value.get("tokenColors"))
    if "editor.foreground" in mapped:
        syntax["text"] = mapped["editor.foreground"]
    label = str(theme_entry.get("label", manifest["name"]))
    pathlib.Path(out).write_text(
        json.dumps(
            {
                "name": label.encode("utf-8")[:60].decode("utf-8", "ignore"),
                "type": typ,
                "colors": mapped,
                "syntax": syntax,
            },
            indent=2,
        )
    )
    print("Theme ready:", label)


# ---------------------------------------------------------------------------
# Languages: turn an extension's language contribution into a Folio custom
# language definition.  Folio has no TextMate engine, so keywords are taken
# from simple word alternations in the grammar and comments/strings from the
# language configuration.  Built-in languages keep their own extensions.

WORD_LIST = re.compile(r"^[A-Za-z_@#$][\w$@#-]*(?:\|[A-Za-z_@#$][\w$@#-]*)+$")


def words_from_regex(rx):
    if not isinstance(rx, str) or len(rx) > 4000:
        return []
    core = rx.strip()
    core = re.sub(r"^(\^|\\b|\(\?<![^)]*\)|\(\?i\))+", "", core)
    core = re.sub(r"(\\b|\$|\(\?![^)]*\)|\(\?=[^)]*\))+$", "", core)
    while core.startswith("(") and core.endswith(")"):
        core = core[1:-1]
        if core.startswith("?:"):
            core = core[2:]
    core = core.replace("\\-", "-")
    return core.split("|") if WORD_LIST.match(core) else []


def grammar_words(grammar):
    kinds = {"keywords": set(), "types": set(), "constants": set()}
    stack, seen = [grammar], 0
    while stack and seen < 20000:
        node = stack.pop()
        seen += 1
        if isinstance(node, list):
            stack.extend(node)
            continue
        if not isinstance(node, dict):
            continue
        name = node.get("name") or ""
        if isinstance(name, str) and "match" in node:
            words = words_from_regex(node["match"])
            if words:
                if name.startswith(("constant.language", "constant.other.boolean")):
                    kinds["constants"].update(words)
                elif name.startswith(("storage.type", "support.type", "entity.name.type",
                                      "support.class")):
                    kinds["types"].update(words)
                elif name.startswith(("keyword", "storage", "variable.language")):
                    if not name.startswith("keyword.operator"):
                        kinds["keywords"].update(words)
        for key in ("patterns", "repository", "captures", "beginCaptures",
                    "endCaptures"):
            child = node.get(key)
            if isinstance(child, dict):
                stack.extend(child.values())
            elif isinstance(child, list):
                stack.extend(child)
    return {k: sorted(w for w in v if 0 < len(w) <= 63)[:400] for k, v in kinds.items()}


def safe_id(value):
    text = re.sub(r"[^A-Za-z0-9_+#.-]", "-", str(value)).strip("-.")
    return text[:60] or "language"


def languages(extension_id, out_dir, known=""):
    directory, manifest = manifest_of(extension_id)
    contributes = manifest.get("contributes", {}) or {}
    known_ext = {k.lower() for k in known.split()}
    grammars = contributes.get("grammars", []) or []
    out = pathlib.Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob("ext-" + directory.name + "--*.json"):
        old.unlink()
    written = 0
    for language in contributes.get("languages", [])[:16]:
        lang_id = language.get("id")
        if not isinstance(lang_id, str):
            continue
        exts = []
        for e in language.get("extensions", []) or []:
            if isinstance(e, str):
                e = e.lstrip(".").lower()
                if e and re.fullmatch(r"[a-z0-9_+#.-]{1,63}", e) and e not in known_ext:
                    exts.append(e)
        names = [f for f in language.get("filenames", []) or []
                 if isinstance(f, str) and f.lower() not in known_ext and len(f) < 128
                 and "/" not in f][:32]
        if not exts and not names:
            record("L", lang_id, "built in", "")
            continue
        aliases = language.get("aliases") or []
        definition = {
            "name": clean(aliases[0] if aliases else lang_id, 80),
            "id": safe_id("ext-" + lang_id),
            "extensions": exts[:64],
            "filenames": names,
        }
        config_rel = language.get("configuration")
        if isinstance(config_rel, str):
            try:
                config = read_jsonc(entry(directory, config_rel))
                comments = config.get("comments", {}) or {}
                line = comments.get("lineComment")
                if isinstance(line, dict):
                    line = line.get("comment")
                if isinstance(line, str) and 0 < len(line) <= 8:
                    definition["lineComments"] = [line]
                block = comments.get("blockComment")
                if (isinstance(block, list) and len(block) == 2
                        and all(isinstance(b, str) and 0 < len(b) <= 8 for b in block)):
                    definition["blockComments"] = [block]
                quotes = []
                for pair in config.get("autoClosingPairs", []) or []:
                    open_ = pair.get("open") if isinstance(pair, dict) else (
                        pair[0] if isinstance(pair, list) and pair else None)
                    if open_ in ('"', "'", "`") and [open_, open_] not in quotes:
                        quotes.append([open_, open_])
                if quotes:
                    definition["strings"] = quotes[:6]
            except (OSError, ValueError, AttributeError):
                pass
        for grammar in grammars:
            if grammar.get("language") == lang_id and isinstance(grammar.get("path"), str):
                try:
                    words = grammar_words(read_jsonc(entry(directory, grammar["path"])))
                except (OSError, ValueError):
                    continue
                for key, value in words.items():
                    if value:
                        definition[key] = value
                break
        target = out / ("ext-" + directory.name + "--" + safe_id(lang_id) + ".json")
        target.write_text(json.dumps(definition, indent=1))
        record("L", lang_id, "enabled", " ".join(exts[:8]))
        written += 1
    print("Languages enabled:", written)


def expected_sha256(metadata):
    url = metadata.get("files", {}).get("sha256")
    if not url:
        return None
    with open_validated(validate_open_vsx_url(url), 20, DOWNLOAD_HOSTS) as response:
        text = response.read(4096).decode("ascii", "ignore")
    match = re.search(r"\b([0-9a-fA-F]{64})\b", text)
    return match.group(1).lower() if match else None


def download(extension_id):
    namespace, name = ident(extension_id).split(".", 1)
    metadata_url = (
        "https://open-vsx.org/api/"
        + urllib.parse.quote(namespace, safe="")
        + "/"
        + urllib.parse.quote(name, safe="")
        + "/latest"
    )
    metadata = read_json_url(metadata_url)
    url = validate_open_vsx_url(metadata["files"]["download"])
    expected = expected_sha256(metadata)

    BASE.mkdir(parents=True, exist_ok=True, mode=0o700)
    digest = hashlib.sha256()
    with tempfile.NamedTemporaryFile(dir=BASE) as file, open_validated(
        url, 60, DOWNLOAD_HOSTS
    ) as response:
        total = 0
        while True:
            chunk = response.read(65536)
            if not chunk:
                break
            total += len(chunk)
            if total > LIMIT:
                raise ValueError("download too large")
            digest.update(chunk)
            file.write(chunk)
        file.flush()
        if expected and digest.hexdigest() != expected:
            raise ValueError("download checksum mismatch; not installed")
        install(file.name)


# ---------------------------------------------------------------------------
# Machine-readable output for the Folio UI.  Each record is one line of
# tab-separated fields led by a one-letter tag; anything else is a message.

def clean(value, limit=200):
    text = " ".join(str("" if value is None else value).split())
    return text[:limit]


def record(tag, *fields):
    print(tag + "\t" + "\t".join(clean(f, 400) for f in fields))


def read_jsonc(path):
    """Read JSON with comments and trailing commas (VS Code's JSONC)."""
    text = path.read_text(encoding="utf-8-sig")
    out, i, n, in_str = [], 0, len(text), False
    while i < n:
        c = text[i]
        if in_str:
            out.append(c)
            if c == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 1
            elif c == '"':
                in_str = False
        elif c == '"':
            in_str = True
            out.append(c)
        elif text.startswith("//", i):
            while i < n and text[i] != "\n":
                i += 1
            continue
        elif text.startswith("/*", i):
            end = text.find("*/", i + 2)
            i = n if end < 0 else end + 2
            continue
        else:
            out.append(c)
        i += 1
    return json.loads(re.sub(r",(\s*[}\]])", r"\1", "".join(out)))


def manifest_of(extension_id):
    directory = BASE / ident(extension_id)
    return directory, read(directory / "package.json")


def display_name(manifest, fallback):
    name = manifest.get("displayName") or fallback
    return name if not str(name).startswith("%") else fallback


def cache_name(extension_id, version, suffix):
    safe = re.sub(r"[^A-Za-z0-9_.-]", "-", extension_id.lower() + "-" + str(version))
    return CACHE / (safe[:150] + suffix)


def fetch_cached(url, path, limit, image=False):
    """Download one Open VSX file (icon, README, CHANGELOG) into the cache.

    Returns the cached path, or "" when there is none or it is not usable.
    Images must be PNG or JPEG (what Folio can decode); anything larger
    than the limit is dropped.  Failures are not errors: the UI falls back
    to a placeholder or the description."""
    if not url:
        return ""
    if path.is_file():
        return str(path)
    try:
        CACHE.mkdir(parents=True, exist_ok=True, mode=0o700)
        with open_validated(url, 10, DOWNLOAD_HOSTS) as response:
            data = response.read(limit + 1)
    except (OSError, ValueError):
        return ""
    if len(data) > limit or not data:
        return ""
    if image and not (data.startswith(b"\x89PNG\r\n\x1a\n") or data.startswith(b"\xff\xd8\xff")):
        return ""
    tmp = path.with_name(path.name + ".part%d" % os.getpid())
    tmp.write_bytes(data)
    os.replace(tmp, path)
    return str(path)


def prune_cache(keep=400):
    """Bound the icon/README cache: drop the oldest files past `keep`."""
    try:
        files = sorted((f for f in CACHE.iterdir() if f.is_file()),
                       key=lambda f: f.stat().st_mtime)
    except OSError:
        return
    for stale in files[:-keep] if len(files) > keep else []:
        try:
            stale.unlink()
        except OSError:
            pass


def iso_day(value):
    match = re.search(r"\d{4}-\d{2}-\d{2}", str(value or ""))
    return match.group(0) if match else ""


def market_records(params):
    """Search Open VSX and print one R record per extension.

    Fields: id, version, name, description, downloads, installed,
    publisher, rating, icon path, last updated.  Icons are fetched in
    parallel into the cache before the records are printed."""
    url = "https://open-vsx.org/api/-/search?" + urllib.parse.urlencode(params)
    value = read_json_url(url)
    extensions = [e for e in value.get("extensions", []) if isinstance(e, dict)]

    def icon_of(extension):
        ext_id = extension.get("namespace", "") + "." + extension.get("name", "")
        return fetch_cached(
            (extension.get("files") or {}).get("icon"),
            cache_name(ext_id, extension.get("version", ""), ".icon"),
            ICON_LIMIT,
            image=True,
        )

    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        icons = list(pool.map(icon_of, extensions))
    prune_cache()
    found = 0
    for extension, icon in zip(extensions, icons):
        ext_id = extension.get("namespace", "") + "." + extension.get("name", "")
        rating = extension.get("averageRating")
        record(
            "R",
            ext_id,
            extension.get("version", ""),
            extension.get("displayName") or extension.get("name", ""),
            extension.get("description", ""),
            extension.get("downloadCount", 0),
            "installed" if (BASE / ext_id.lower()).is_dir() else "",
            extension.get("namespaceDisplayName") or extension.get("namespace", ""),
            "%.1f" % rating if isinstance(rating, (int, float)) and rating > 0 else "",
            icon,
            iso_day(extension.get("timestamp")),
        )
        found += 1
    return found


def search_records(query):
    if len(query) > 256:
        raise ValueError("search query too long")
    params = {"size": 30}
    category = re.match(r'\s*@category:"?([^"]+)"?\s*(.*)$', query)
    if category:
        params["category"] = category.group(1).strip()
        query = category.group(2)
    if query.strip():
        params["query"] = query.strip()
    else:
        params.update({"sortBy": "downloadCount", "sortOrder": "desc"})
    if not market_records(params):
        print("No extensions match", repr(query))


def popular_records():
    market_records({"size": 20, "sortBy": "downloadCount", "sortOrder": "desc"})


def market_details(extension_id):
    """Marketplace view of one extension (also when it is not installed).

    M: id, version, name, description, publisher, downloads, rating,
       reviews, last updated, license, categories, repository
    F: icon / readme / changelog paths in the cache"""
    namespace, name = ident(extension_id).split(".", 1)
    metadata = read_json_url(
        "https://open-vsx.org/api/"
        + urllib.parse.quote(namespace, safe="")
        + "/"
        + urllib.parse.quote(name, safe="")
        + "/latest"
    )
    ext_id = metadata.get("namespace", namespace) + "." + metadata.get("name", name)
    rating = metadata.get("averageRating")
    record(
        "M",
        ext_id,
        metadata.get("version", ""),
        metadata.get("displayName") or metadata.get("name", ""),
        metadata.get("description", ""),
        metadata.get("namespaceDisplayName") or metadata.get("namespace", ""),
        metadata.get("downloadCount", 0),
        "%.1f" % rating if isinstance(rating, (int, float)) and rating > 0 else "",
        metadata.get("reviewCount", 0) or "",
        iso_day(metadata.get("timestamp")),
        metadata.get("license", ""),
        ", ".join(c for c in metadata.get("categories", []) if isinstance(c, str)),
        metadata.get("repository", "") or metadata.get("homepage", ""),
    )
    files = metadata.get("files") or {}
    version = metadata.get("version", "")
    record("F", "icon", fetch_cached(files.get("icon"), cache_name(ext_id, version, ".icon"), ICON_LIMIT, image=True))
    record("F", "readme", fetch_cached(files.get("readme"), cache_name(ext_id, version, ".readme.md"), TEXT_LIMIT))
    record("F", "changelog", fetch_cached(files.get("changelog"), cache_name(ext_id, version, ".changelog.md"), TEXT_LIMIT))


def local_file(directory, names):
    """A top-level file of an installed extension, matched case-insensitively."""
    try:
        children = {child.name.lower(): child for child in directory.iterdir() if child.is_file()}
    except OSError:
        return ""
    for name in names:
        child = children.get(name)
        if child is not None:
            try:
                return str(entry(directory, child.name))
            except ValueError:
                return ""
    return ""


def local_icon(directory, manifest):
    icon = manifest.get("icon")
    if not isinstance(icon, str) or not icon.lower().endswith((".png", ".jpg", ".jpeg")):
        return ""
    try:
        path = entry(directory, icon)
    except ValueError:
        return ""
    return str(path) if path.stat().st_size <= ICON_LIMIT else ""


def categories_of(manifest):
    values = manifest.get("categories") or []
    return ", ".join(v for v in values if isinstance(v, str))


def list_records():
    if not BASE.exists():
        return
    for directory in sorted(BASE.iterdir()):
        if directory.is_dir() and (directory / "package.json").is_file():
            try:
                manifest = read(directory / "package.json")
            except (OSError, ValueError):
                continue
            contributes = manifest.get("contributes", {}) or {}
            kinds = []
            if contributes.get("themes"):
                kinds.append("Themes")
            if contributes.get("languages"):
                kinds.append("Languages")
            if contributes.get("commands"):
                kinds.append("Commands")
            record(
                "I",
                directory.name,
                manifest.get("version", ""),
                display_name(manifest, manifest.get("name", directory.name)),
                manifest.get("description", ""),
                ", ".join(kinds) or ("JS" if manifest.get("main") else "Declarative"),
                manifest.get("publisher", ""),
                local_icon(directory, manifest),
            )


def inspect_records(extension_id):
    directory, manifest = manifest_of(extension_id)
    contributes = manifest.get("contributes", {}) or {}
    record(
        "D",
        directory.name,
        manifest.get("version", ""),
        display_name(manifest, manifest.get("name", directory.name)),
        manifest.get("description", ""),
        manifest.get("publisher", ""),
        "Node.js (partial API)" if manifest.get("main") else "Declarative",
        manifest.get("license", ""),
        local_icon(directory, manifest),
        categories_of(manifest),
        local_file(directory, ("readme.md", "readme.markdown", "readme.txt", "readme")),
        local_file(directory, ("changelog.md", "changelog.markdown", "changelog.txt", "changelog")),
    )
    for index, entry_value in enumerate(contributes.get("themes", [])[:16]):
        record("T", index, entry_value.get("label") or entry_value.get("id") or
               "Theme %d" % (index + 1),
               "Light" if entry_value.get("uiTheme") in ("vs", "hc-light") else "Dark")
    for language in contributes.get("languages", [])[:16]:
        aliases = language.get("aliases") or []
        exts = " ".join(e for e in language.get("extensions", []) if isinstance(e, str))
        record("L", language.get("id", ""), aliases[0] if aliases else
               language.get("id", ""), exts)
    for command in contributes.get("commands", [])[:24]:
        title = command.get("title", "")
        if isinstance(title, dict):
            title = title.get("value", "")
        record("C", command.get("command", ""), title)


def search(query):
    """Human-readable search, kept for the documented CLI."""
    if len(query) > 256:
        raise ValueError("search query too long")
    url = "https://open-vsx.org/api/-/search?" + urllib.parse.urlencode(
        {"query": query, "size": 15}
    )
    for extension in read_json_url(url).get("extensions", []):
        print(extension["namespace"] + "." + extension["name"],
              extension.get("version", ""), extension.get("displayName", ""))


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="cmd", required=True)
    for command, argument in [
        ("install", "file"),
        ("search", "query"),
        ("download", "id"),
        ("remove", "id"),
        ("inspect", "id"),
    ]:
        sub.add_parser(command).add_argument(argument)
    sub.add_parser("list")
    sub.add_parser("ls")
    sub.add_parser("records-popular")
    for command, argument in [("records-search", "query"), ("details", "id"),
                              ("market-details", "id")]:
        sub.add_parser(command).add_argument(argument)
    languages_parser = sub.add_parser("languages")
    languages_parser.add_argument("id")
    languages_parser.add_argument("output_dir")
    languages_parser.add_argument("--known", default="")
    theme_parser = sub.add_parser("theme")
    theme_parser.add_argument("id")
    theme_parser.add_argument("index", type=int)
    theme_parser.add_argument("output")
    run_parser = sub.add_parser("run")
    run_parser.add_argument("id")
    run_parser.add_argument("command")
    run_parser.add_argument("--trust", action="store_true")
    args = parser.parse_args()

    if args.cmd == "install":
        install(args.file)
    elif args.cmd == "search":
        search(args.query)
    elif args.cmd == "download":
        download(args.id)
    elif args.cmd == "remove":
        shutil.rmtree(BASE / ident(args.id))
    elif args.cmd == "inspect":
        directory = BASE / ident(args.id)
        manifest = read(directory / "package.json")
        print(directory.name, manifest.get("version", ""))
        print(manifest.get("description", ""))
        print(
            "Runtime:",
            "Node.js (partial API)" if manifest.get("main") else "Declarative",
        )
        contributes = manifest.get("contributes", {})
        print("Themes:", len(contributes.get("themes", [])))
        for command in contributes.get("commands", []):
            print("Command:", command.get("command", ""), command.get("title", ""))
    elif args.cmd == "ls":
        list_records()
    elif args.cmd == "records-search":
        search_records(args.query)
    elif args.cmd == "records-popular":
        popular_records()
    elif args.cmd == "details":
        inspect_records(args.id)
    elif args.cmd == "market-details":
        market_details(args.id)
    elif args.cmd == "languages":
        languages(args.id, args.output_dir, args.known)
    elif args.cmd == "theme":
        theme(args.id, args.index, args.output)
    elif args.cmd == "list":
        if not BASE.exists() or not any(BASE.iterdir()):
            print("No installed extensions. Search Open VSX or install a VSIX.")
        if BASE.exists():
            for directory in sorted(BASE.iterdir()):
                if directory.is_dir() and (directory / "package.json").is_file():
                    manifest = read(directory / "package.json")
                    print(
                        directory.name,
                        manifest.get("version", ""),
                        "JS" if manifest.get("main") else "declarative",
                    )
    elif args.cmd == "run":
        if not args.trust:
            raise ValueError(
                "Only run trusted extensions: explicit --trust required; "
                "code has your user privileges"
            )
        directory = BASE / ident(args.id)
        manifest = read(directory / "package.json")
        subprocess.run(
            [
                "node",
                str(pathlib.Path(__file__).with_name("ext_host.cjs")),
                str(entry(directory, manifest["main"])),
                args.command,
                str(directory),
            ],
            check=True,
        )


if __name__ == "__main__":
    try:
        main()
    except (
        OSError,
        ValueError,
        KeyError,
        IndexError,
        TypeError,
        zipfile.BadZipFile,
        subprocess.CalledProcessError,
    ) as error:
        raise SystemExit(str(error))
