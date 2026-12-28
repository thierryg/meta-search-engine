"""Tests of the rules that protect the interface from a wrong translation."""
import importlib.util
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


translations = load("translations")
catalogs = load("update-catalogs")


class TranslationRules(unittest.TestCase):
    def test_a_correct_translation_is_accepted(self):
        self.assertEqual(translations.problems("Delete %1?", "Supprimer %1 ?"), "")

    def test_the_arguments_must_be_the_same(self):
        self.assertTrue(translations.problems("%1 of %2", "%1"))

    def test_the_final_ellipsis_must_be_kept(self):
        self.assertTrue(translations.problems("Testing…", "Test"))

    def test_an_empty_text_is_refused(self):
        self.assertTrue(translations.problems("Open", " "))

    def test_every_language_has_a_file(self):
        for language in translations.LANGUAGES:
            self.assertTrue(translations.path(language).is_file(), language)


class CatalogTool(unittest.TestCase):
    def test_identifiers_are_portable(self):
        self.assertEqual(catalogs.identifier("web", "Écosia & Co."), "web-ecosia-co")
        self.assertEqual(catalogs.identifier("web", "百度"), "")

    def test_the_host_has_no_www(self):
        self.assertEqual(catalogs.host("https://www.example.org/a"), "example.org")

    def test_local_onion_and_private_sources_are_not_requested(self):
        requested = []
        original, catalogs.answers = catalogs.answers, lambda url: requested.append(url) or "down"
        self.addCleanup(setattr, catalogs, "answers", original)
        problems = catalogs.verify([
            {"id": "site", "url": "https://example.org/?q={query}&n={limit}"},
            {"id": "local", "url": "http://127.0.0.1/", "options": {"local": True}},
            {"id": "onion", "url": "http://" + "a" * 56 + ".onion/"},
            {"id": "account", "url": "https://example.org/", "auth": "bearer"}])
        self.assertEqual(problems, {"site": "down"})
        self.assertEqual(set(requested), {"https://example.org/?q=water&n=10"})

    def test_the_lists_of_engines_are_correct(self):
        source = (ROOT / "src" / "core" / "Source.cpp").read_text(encoding="utf-8")
        topics = set(re.findall(r'QStringLiteral\("([a-z]+)"\)', source[source.index("allTopics()"):source.index("return topics")]))
        for name in ("engines.txt", "onions.txt"):
            known = set()
            for topic, fields in catalogs.lines(name):
                self.assertIn(topic, topics)
                self.assertIn(len(fields), (2, 3), fields)
                self.assertRegex(fields[1], r"^(https?://\S+|searxng)$")
                self.assertNotIn(fields[0], known)
                known.add(fields[0])


if __name__ == "__main__":
    unittest.main()
