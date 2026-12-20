import importlib.util
import json
import pathlib
import tempfile
import unittest
import urllib.request
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "folio_ext", ROOT / "extensions" / "folio-ext.py"
)
folio_ext = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(folio_ext)


def make_vsix(path, extra=(), manifest=None):
    manifest = manifest or {"publisher": "pub", "name": "ext", "version": "1"}
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("extension/package.json", json.dumps(manifest))
        for name, data in extra:
            archive.writestr(name, data)


class ExtensionTrustTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.old_base = folio_ext.BASE
        folio_ext.BASE = self.root / "extensions"

    def tearDown(self):
        folio_ext.BASE = self.old_base
        self.temp.cleanup()

    def test_redirect_and_url_validation(self):
        folio_ext.validate_open_vsx_url("https://open-vsx.org/api/x")
        for url in (
            "http://open-vsx.org/api/x",
            "https://evil.example/api/x",
            "https://user@open-vsx.org/api/x",
            "https://open-vsx.org:444/api/x",
        ):
            with self.assertRaises(ValueError):
                folio_ext.validate_open_vsx_url(url)

        # Downloads may follow Open VSX's redirect to its CDN, metadata may not.
        folio_ext.validate_open_vsx_url(
            "https://openvsx.eclipsecontent.org/p/e/1/p.e-1.vsix",
            folio_ext.DOWNLOAD_HOSTS,
        )
        with self.assertRaises(ValueError):
            folio_ext.validate_open_vsx_url(
                "https://openvsx.eclipsecontent.org/p/e/1/p.e-1.vsix"
            )

        handler = folio_ext.ValidatingRedirectHandler()
        request = urllib.request.Request("https://open-vsx.org/api/x")
        with self.assertRaises(ValueError):
            handler.redirect_request(
                request, None, 302, "Found", {}, "https://evil.example/x"
            )

    def records_of(self, fn, *args):
        import contextlib
        import io
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            fn(*args)
        return [line.split("\t") for line in out.getvalue().splitlines() if "\t" in line]

    def test_market_records_for_the_side_bar(self):
        calls = []
        old_read, old_fetch, old_cache = folio_ext.read_json_url, folio_ext.fetch_cached, folio_ext.CACHE
        folio_ext.CACHE = self.root / "cache"

        def fake_read(url, timeout=20):
            calls.append(url)
            return {"extensions": [{
                "namespace": "pub", "name": "dark", "version": "2.0.0",
                "displayName": "Dark Theme", "description": "A dark\ttheme",
                "downloadCount": 1234567, "averageRating": 4.25,
                "timestamp": "2026-11-05T12:24:00.0Z",
                "files": {"icon": "https://open-vsx.org/api/pub/dark/2.0.0/file/icon.png"},
            }]}

        def fake_fetch(url, path, limit, image=False):
            self.assertTrue(image)
            self.assertTrue(str(path).startswith(str(folio_ext.CACHE)))
            return str(path)

        folio_ext.read_json_url, folio_ext.fetch_cached = fake_read, fake_fetch
        try:
            rows = self.records_of(folio_ext.search_records, '@category:"Themes" dark')
            self.assertIn("category=Themes", calls[-1])
            self.assertIn("query=dark", calls[-1])
            self.assertEqual(rows[0][0:4], ["R", "pub.dark", "2.0.0", "Dark Theme"])
            self.assertEqual(rows[0][4], "A dark theme")  # tabs never split a record
            self.assertEqual(rows[0][5], "1234567")
            self.assertEqual(rows[0][7:9], ["pub", "4.2"])
            self.assertTrue(rows[0][9].endswith(".icon"))
            self.assertEqual(rows[0][10], "2026-11-05")
            self.records_of(folio_ext.popular_records)
            self.assertIn("sortBy=downloadCount", calls[-1])
        finally:
            folio_ext.read_json_url, folio_ext.fetch_cached = old_read, old_fetch
            folio_ext.CACHE = old_cache

    def test_installed_icon_readme_and_unsafe_icon(self):
        folio_ext.BASE.mkdir(parents=True)
        ext = folio_ext.BASE / "pub.ext"
        (ext / "images").mkdir(parents=True)
        (ext / "images" / "icon.png").write_bytes(b"\x89PNG\r\n\x1a\n")
        (ext / "README.md").write_text("# Hello")
        manifest = {"publisher": "pub", "name": "ext", "version": "1",
                    "icon": "images/icon.png", "categories": ["Themes"]}
        (ext / "package.json").write_text(json.dumps(manifest))
        detail = self.records_of(folio_ext.inspect_records, "pub.ext")[0]
        self.assertEqual(detail[0], "D")
        self.assertTrue(detail[8].endswith("icon.png"))
        self.assertEqual(detail[9], "Themes")
        self.assertTrue(detail[10].endswith("README.md"))
        self.assertEqual(detail[11], "")
        listed = self.records_of(folio_ext.list_records)[0]
        self.assertEqual(listed[6], "pub")
        self.assertTrue(listed[7].endswith("icon.png"))
        manifest["icon"] = "../../outside.png"
        (ext / "package.json").write_text(json.dumps(manifest))
        self.assertEqual(self.records_of(folio_ext.inspect_records, "pub.ext")[0][8], "")

    def test_install_and_no_replace(self):
        vsix = self.root / "ext.vsix"
        make_vsix(vsix, [("extension/readme.txt", "hello")])
        folio_ext.install(str(vsix))
        installed = folio_ext.BASE / "pub.ext"
        self.assertEqual((installed / "readme.txt").read_text(), "hello")
        with self.assertRaises(ValueError):
            folio_ext.install(str(vsix))
        self.assertEqual((installed / "readme.txt").read_text(), "hello")

    def test_unsafe_entries_and_actual_budget(self):
        cases = [
            [("extension/../escape", "x")],
            [("extension/duplicate", "x"), ("extension/duplicate", "y")],
        ]
        for index, extra in enumerate(cases):
            vsix = self.root / f"bad{index}.vsix"
            make_vsix(vsix, extra)
            with self.assertRaises(ValueError):
                folio_ext.install(str(vsix))

        vsix = self.root / "symlink.vsix"
        with zipfile.ZipFile(vsix, "w") as archive:
            archive.writestr(
                "extension/package.json",
                json.dumps({"publisher": "pub", "name": "link"}),
            )
            info = zipfile.ZipInfo("extension/link")
            info.external_attr = 0o120777 << 16
            archive.writestr(info, "/etc/passwd")
        with self.assertRaises(ValueError):
            folio_ext.install(str(vsix))

        vsix = self.root / "large.vsix"
        make_vsix(vsix, [("extension/big.bin", b"x" * 4096)])
        old_limit = folio_ext.LIMIT
        folio_ext.LIMIT = 1024
        try:
            with self.assertRaises(ValueError):
                folio_ext.install(str(vsix))
        finally:
            folio_ext.LIMIT = old_limit


    def test_theme_and_language_conversion(self):
        manifest = {
            "publisher": "pub", "name": "lang", "version": "1",
            "contributes": {
                "themes": [{"label": "Night", "uiTheme": "vs-dark",
                            "path": "./themes/night.json"}],
                "languages": [
                    {"id": "zed", "aliases": ["Zed"], "extensions": [".zed"],
                     "configuration": "./lang.json"},
                    {"id": "c", "extensions": [".c"]},
                ],
                "grammars": [{"language": "zed", "path": "./zed.tmLanguage.json"}],
            },
        }
        theme = (
            '{ // JSONC\n "include": "./base.json",\n'
            ' "colors": {"editor.background": "#101010",},\n'
            ' "tokenColors": [{"scope": "keyword.control",'
            ' "settings": {"foreground": "#ff0000"}}] }'
        )
        grammar = json.dumps({"patterns": [
            {"name": "keyword.control.zed", "match": "\\b(if|else|loop)\\b"},
            {"name": "constant.language.zed", "match": "\\b(yes|no)\\b"},
        ]})
        vsix = self.root / "lang.vsix"
        make_vsix(vsix, [
            ("extension/themes/night.json", theme),
            ("extension/themes/base.json",
             '{"colors": {"editor.foreground": "#eeeeee"}}'),
            ("extension/lang.json",
             '{"comments": {"lineComment": "--"}, // c\n "autoClosingPairs": [{"open": "\\""}]}'),
            ("extension/zed.tmLanguage.json", grammar),
        ], manifest)
        folio_ext.install(str(vsix))
        out = self.root / "theme.json"
        folio_ext.theme("pub.lang", 0, str(out))
        value = json.loads(out.read_text())
        self.assertEqual(value["colors"]["editor.background"], "#101010")
        self.assertEqual(value["colors"]["editor.foreground"], "#eeeeee")
        self.assertEqual(value["syntax"]["keyword"], "#ff0000")

        langs = self.root / "languages"
        folio_ext.languages("pub.lang", str(langs), known="c h py")
        files = sorted(p.name for p in langs.iterdir())
        self.assertEqual(files, ["ext-pub.lang--zed.json"])
        definition = json.loads((langs / files[0]).read_text())
        self.assertEqual(definition["extensions"], ["zed"])
        self.assertEqual(definition["lineComments"], ["--"])
        self.assertEqual(definition["keywords"], ["else", "if", "loop"])
        self.assertEqual(definition["constants"], ["no", "yes"])


if __name__ == "__main__":
    unittest.main()
