"""Offline lint after installing the parser versions pinned in lint.yml."""
import json
import re
import subprocess
from collections import Counter
from pathlib import Path
from urllib.parse import unquote, urlsplit

import yaml
from markdown_it import MarkdownIt


def tracked_files():
    paths = subprocess.check_output(["git", "ls-files", "-z"]).decode().split("\0")
    return [Path(path) for path in paths if path]


def report(path, line, reason):
    # Never print source lines, extracted token values, URLs, or parser excerpts.
    problems.append((path, line or 1, reason))


def strict_constant(value):
    raise ValueError("Nonstandard JSON constant")


def inline_text(token):
    return "".join(t.content for t in (token.children or [])
                   if t.type in {"text", "code_inline", "image"})


def markdown_anchors(tokens, source):
    anchors = set(re.findall(r"""<(?:a|h[1-6])\b[^>]*(?:id|name)=["']([^"']+)["']""", source))
    counts = Counter()
    for index, token in enumerate(tokens[:-1]):
        if token.type == "heading_open":
            slug = re.sub(r"[^\w -]", "", inline_text(tokens[index + 1]).lower()).replace(" ", "-")
            anchor = slug if not counts[slug] else f"{slug}-{counts[slug]}"
            counts[slug] += 1
            anchors.add(anchor)
    return anchors


def local_reference(path, line, value):
    try:
        ref = urlsplit(value)
    except ValueError:
        report(path, line, "Invalid link syntax")
        return
    if ref.scheme or ref.netloc:
        return
    route = unquote(ref.path)
    target = (root / route.lstrip("/") if route.startswith("/") else
              path.parent / route if route else path).resolve()
    if not target.is_relative_to(root):
        report(path, line, "Relative link escapes repository")
        return
    relative = target.relative_to(root)
    if relative not in file_set and relative not in tracked_dirs:
        report(path, line, "Broken local link or image")
    elif ref.fragment and relative in documents:
        if unquote(ref.fragment) not in documents[relative][1]:
            report(path, line, "Missing Markdown heading or explicit anchor")


md = MarkdownIt().enable('table')
root = Path.cwd().resolve()
files = tracked_files()
file_set = set(files)
tracked_dirs = {folder for file in files for folder in file.parents}
documents = {}
problems = []

# Known provider-token shapes, PEM keys, quoted credential assignments, and
# ESPHome encryption keys. This is a heuristic guard, not a secret scanner for history.
token_patterns = (
    r"\bsk-(?:proj-|ant-api\d+-|or-v\d+-)?[A-Za-z0-9_-]{20,}",
    r"\bAIza[A-Za-z0-9_-]{35}\b",
    r"\b(?:gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{30,})\b",
    r"\b(?:AKIA|ASIA)[A-Z0-9]{16}\b",
    r"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----",
)
known_token = re.compile("|".join(token_patterns))
assignment = re.compile(
    r"""(?i)\b(?:[\w.-]*(?:api[_-]?(?:noise[_-]?)?key|access[_-]?token|secret[_-]?key|auth[_-]?token|password|token))\b["']?\s*(?:\[[^\]\r\n]*\])?\s*[:=]\s*["']([^"'\r\n]{8,})["']"""
)
encryption_key = re.compile(r"""(?i)^\s*key\s*:\s*["']?([A-Za-z0-9+/]{43}=)["']?\s*$""")
affiliate = re.compile(r"""(?i)\b(?:https?:)?//(?:www\.)?(?:amzn\.to|amzn\.eu)/|\btag\s*=\s*bobashoptools(?:-|%2d)20\b""")
amazon_url = re.compile(r"""(?i)\b(?:https?:)?//(?:[\w-]+\.)*amazon\.[a-z.]+/[^\s<>"')]+""")
affiliate_query = re.compile(r"(?i)[?&](?:tag|ascsubtag|linkcode|camp|creative)=")
placeholders = re.compile(
    r"(?i)^(?:\$\{|\{\{|!secret\b|<|replace\b|replace[_-]|change[_-]?me\b|"
    r"your[_ -]|insert[_ -]|example(?:[_ -]|$)|placeholder(?:[_ -]|$)|dummy(?:[_ -]|$)|"
    r"redacted(?:[_ -]|$)|test(?:[_ -]|$)|wifi(?:[_ -]|$))"
)

for path in files:
    if path.is_symlink():
        continue
    if path.name in {".env", "secrets.yaml", "secrets.yml", "secrets.h"}:
        report(path, 1, "Local credential filename must not be tracked")
    try:
        raw = path.read_bytes()
    except OSError:
        report(path, 1, "Tracked file is unreadable")
        continue
    suffix = path.suffix.lower()
    if b"\0" in raw and suffix not in {".json", ".yaml", ".yml", ".md", ".markdown"}:
        continue
    try:
        source = raw.decode("utf-8-sig")
    except UnicodeError:
        if suffix in {".json", ".yaml", ".yml", ".md", ".markdown"}:
            report(path, 1, "Expected UTF-8 text")
        continue
    for line_no, line in enumerate(source.splitlines(), 1):
        decoded = unquote(line).replace("&amp;", "&")
        if affiliate.search(decoded) or any(affiliate_query.search(url) for url in amazon_url.findall(decoded)):
            report(path, line_no, "Disallowed Amazon affiliate URL or tracking parameter")
        if known_token.search(line) or encryption_key.search(line) or any(
            not placeholders.match(value.strip()) for value in assignment.findall(line)
        ):
            report(path, line_no, "Potential hard-coded credential")
    try:
        if suffix == ".json":
            json.loads(source, parse_constant=strict_constant)
        elif suffix in {".yml", ".yaml"}:
            # Compose checks YAML syntax without resolving tags such as !secret.
            list(yaml.compose_all(source))
        elif suffix in {".md", ".markdown"}:
            tokens = md.parse(source)
            lines = source.splitlines()
            for token in tokens:
                if token.type == "fence":
                    first, end = token.map
                    body_size = len(token.content.splitlines())
                    if end - first <= body_size + 1:
                        report(path, first + 1, "Unclosed Markdown code fence")
            if source and not source.endswith("\n"):
                report(path, len(lines), "Missing final newline")
            documents[path] = (tokens, markdown_anchors(tokens, source))
    except (ValueError, yaml.YAMLError) as exc:
        line = getattr(exc, "lineno", None)
        mark = getattr(exc, "problem_mark", None)
        report(path, line or (1 + mark.line if mark else 1), f"Invalid {suffix.lstrip('.').upper()} syntax")

for path, (tokens, _) in documents.items():
    for token in tokens:
        for child in token.children or ():
            attr = {"link_open": "href", "image": "src"}.get(child.type)
            if attr:
                local_reference(path, (token.map or [0])[0] + 1, child.attrGet(attr) or "")

for path, line, reason in sorted(set(problems)):
    print(f"{str(path)!r}:{line}: {reason}")
if problems:
    raise SystemExit(1)
print(f"Static checks passed: {len(files)} tracked files; {len(documents)} Markdown documents.")
