"""Mission Studio text IDs and the language tables consumed by the Unity client."""
from hashlib import sha256
import re

from mission_source import read_json, save_draft
from quest_flow import answer_ids, ports, title


LANGUAGES = "hu en de fr it es pt pl ro cz dk nl tr ru gr".split()


def digest(*parts):
    return sha256("\0".join(parts).encode("utf-8")).hexdigest()[:24]


def filename(package):
    return "mission_" + digest(package) + ".json"


def read_tables(folder, package):
    tables = {}
    for path in sorted(folder.glob("*/" + filename(package))):
        lang = path.parent.name
        if not re.fullmatch(r"[a-zA-Z0-9_-]{1,32}", lang):
            raise ValueError(f"Érvénytelen nyelvkód: {lang}")
        document = read_json(path)
        rows = document.get("entries") if isinstance(document, dict) else None
        if not isinstance(rows, list):
            raise ValueError(f"Hiányzó szöveglista: {path}")
        table = tables[lang] = {}
        for row in rows:
            key, text = (row.get("key"), row.get("text")) if isinstance(row, dict) else (None, None)
            if not isinstance(key, str) or not key.startswith("ms.") or key in table or not isinstance(text, str):
                raise ValueError(f"Hibás vagy ismétlődő szövegazonosító: {path} · {key}")
            table[key] = text
    return tables


def dialogue_parts(caption, tokens):
    """Read the previous Studio's 'Speaker · line\nA. answer' presentation."""
    speaker, separator, body = caption.partition(" · ")
    if not separator:
        return {}
    fields = {"speaker": speaker}
    for token in reversed(tokens):
        body, separator, answer = body.rpartition("\n" + token + ". ")
        if not separator:
            return {}
        fields[token] = answer
    fields["line"] = body
    return fields


def localize(source, board=None, translations=None):
    """Return an ID-only compiler source and separate text tables, also for unwired drafts."""
    translations = translations or {}
    presentation = source["presentation"]
    original = presentation["locales"]
    base = source["default_locale"]
    tables = {lang: {} for lang in dict.fromkeys([*LANGUAGES, *original, *translations])}
    missions = {}
    graphs = {graph["mission"]: graph for graph in source["missions"]}
    for mission, binding in presentation["missions"].items():
        prefix = "ms." + digest(source["package"], mission)

        def put(key, value, previous=None, legacy=None):
            for lang, table in tables.items():
                text = (legacy or {}).get(lang, original.get(lang, {}).get(previous, ""))
                if lang == base:
                    text = value
                elif lang == "hu" and not text:
                    text = value   # Legacy imports may only have a foreign source language.
                elif lang != "hu" and text == value:
                    text = ""
                if lang != base:
                    text = translations.get(lang, {}).get(key, text)
                if not isinstance(text, str) or len(text.encode("utf-8")) > 4096 or "\0" in text:
                    raise ValueError(f"Érvénytelen vagy túl hosszú küldetésszöveg: {lang} · {key}")
                table[key] = text
            return key

        result = missions[mission] = {}
        for role in ("title", "summary"):
            old = binding[role]
            result[role] = put(prefix + "." + role, original[base][old], old)
        rows = {r["node"]: r["title"] for r in binding["objectives"]}
        flow = (board or {}).get("cards", {}).get(mission, {}).get("flow", {})
        if flow and not flow.get("readonly"):
            from quest_modules import expand_flow
            flow, _ = expand_flow(flow)
        nodes = {} if flow.get("readonly") else flow.get("nodes", {})
        graph = graphs[mission]
        dialogue_choices = {n["id"]: graph.get("choices", {}).get(n["objective"]["subject"], [])
                            for n in graph["nodes"] if n.get("objective", {}).get("event") == "dialogue_choice"}
        for ident, node in nodes.items():
            if node["kind"] in ("dialogue", "text", "task", "timer", "reward"):
                rows.setdefault(ident, None)
        result["objectives"] = []
        for ident, old in rows.items():
            node = nodes.get(ident, {})
            stem = prefix + "." + digest(ident)
            row = {"node": ident}
            # A compiled authoring source may be reopened without its layout sidecar.
            tokens = dialogue_choices.get(ident, [])
            if not node and tokens and old:
                parts = dialogue_parts(original[base][old], [] if tokens == ["OK"] else tokens)
                if parts and (tokens == ["OK"] or tokens == list("ABCDEFGH"[:len(tokens)])):
                    node = {"kind": "text" if tokens == ["OK"] else "dialogue", **parts,
                            "answers": [parts[t] for t in tokens if t != "OK"]}
            if node.get("kind") in ("dialogue", "text"):
                labels = ports(node) if node["kind"] == "dialogue" else []
                parts = {lang: dialogue_parts(texts.get(old, ""), labels) for lang, texts in original.items()}
                def translated(field):
                    return {lang: fields[field] for lang, fields in parts.items() if field in fields}

                row["title"] = put(stem + ".line", node["line"], legacy=translated("line"))
                row["speaker"] = put(stem + ".speaker", node["speaker"], legacy=translated("speaker"))
                if node["kind"] == "text":
                    row["answers"] = {"OK": put(stem + ".continue", node.get("continue_text", "Tovább"))}
                else:
                    row["answers"] = {
                        port: put(stem + ".answer." + digest(identity), answer, legacy=translated(port))
                        for port, identity, answer in zip(ports(node), answer_ids(node), node["answers"])
                    }
            else:
                value = title(node) if node else original[base][old]
                row["title"] = put(stem + ".title", value, old)
            result["objectives"].append(row)
    return {**source, "schema": 2, "presentation": {"missions": missions}}, tables


def write_tables(folder, package, tables, preserve_unused=False):
    for lang, table in tables.items():
        if not re.fullmatch(r"[a-zA-Z0-9_-]{1,32}", lang):
            raise ValueError(f"Érvénytelen nyelvkód: {lang}")
        path = folder / lang / filename(package)
        old = read_json(path) if path.exists() else None
        if old and preserve_unused:
            # An unconnected or temporarily removed node can still be restored in the editor.
            saved = {r["key"]: r["text"] for r in old["entries"]}
            table = {**saved, **table} if lang == "hu" else {**table, **saved}
        rows = []
        for key, value in sorted(table.items()):
            row = {"key": key, "text": value}
            if lang != "hu" and key in tables["hu"]:
                row["hu"] = tables["hu"][key]
            rows.append(row)
        document = {"entries": rows}
        if document != old:
            save_draft(path, document)


def export_unity_locales(bundle, project, package):
    """Install this reviewed bundle's language files into a chosen Unity project."""
    resources = project / "Assets/Metin2/Resources/Metin2/Locales"
    if not (project / "ProjectSettings/ProjectVersion.txt").is_file() or not (resources / "hu.json").is_file():
        raise ValueError("Az Auriga Unity-projekt gyökérmappáját válaszd.")
    source = bundle / "locale"
    tables = read_tables(source, package)
    if "hu" not in tables or not tables["hu"]:
        raise ValueError("A csomagból hiányzik a magyar nyelvi fájl.")
    folder = resources / "Missions"
    # Read all inputs before publishing any files. Replace only this package's tables.
    write_tables(folder, package, tables)
    return folder
