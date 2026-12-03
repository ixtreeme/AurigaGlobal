"""Dungeon template IDs with a server-side completion event."""

# Names match the Hungarian dungeon window. The seasonal maps and underwater
# dungeon are also completed by the native or quest dungeon controllers.
DUNGEONS = {
    18: "Bagolykazamata",
    25: "Karácsonyi kazamata (extrém)",
    26: "Karácsonyi kazamata (közepes)",
    27: "Nyálkakazamata",
    66: "Démontorony",
    67: "Víz alatti kazamata",
    161: "Véres katedrális",
    179: "Fagyos kazamata",
    208: "Sárkány barlang",
    209: "Ochao temploma",
    210: "Elvarázsolt erdő",
    212: "Meley fészke",
    216: "Ördög katakombája",
    217: "Pókbarlang",
    218: "Rúna kazamata",
    351: "Razador erődje",
    352: "Nemere őrtornya",
    355: "Ork erőd",
    357: "Piramis",
    366: "Húsvéti kazamata",
    367: "Majomtorony",
    369: "Triton temploma",
    373: "Rémálom kazamata",
    377: "Valentin-napi kazamata",
    380: "Elveszett kastély",
}

MODES = {"solo": "Szóló", "group": "Csoportos"}


def parse_dungeon_subject(subject):
    parts = subject.split(".")
    if len(parts) != 3 or parts[0] != "dungeon" or parts[2] not in MODES:
        raise ValueError("Válassz kazamatát és teljesítési módot.")
    for template in DUNGEONS:
        if parts[1] == str(template):
            return template, parts[2]
    raise ValueError("Válassz a teljesíthető kazamaták listájából.")


def dungeon_title(subject):
    template, mode = parse_dungeon_subject(subject)
    return f"{DUNGEONS[template]} ({MODES[mode].lower()})"
