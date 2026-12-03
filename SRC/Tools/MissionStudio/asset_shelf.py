"""Shared catalog and internal pointer drags across the Studio work surfaces."""

import tkinter as tk
from dataclasses import replace
from functools import lru_cache
from tkinter import ttk

from nexoria_theme import ACCENT, BORDER, DANGER, Dialog, FIELD, FONT, MUTED, PANEL, SELECT, TEXT, TITLE

from quest_assets import Asset
from quest_flow import TYPES
from target_names import folded, target_names

GROUPS = {"Lépések": "step", "NPC-k": "npc", "Tárgyak": "item", "Szörnyek": "enemy", "Szövegek": "phrase"}
STEPS = ("text", "dialogue", "task", "condition", "parallel", "reward", "timer", "state")


@lru_cache(maxsize=3)
def catalog_rows(kind):
    index = target_names()
    table = index.get(kind)
    if table is None:
        table = index.get("mob", {}) if kind in ("npc", "enemy") else {}
    prefix = "mob" if kind == "enemy" else kind
    return sorted(
        (
            (folded(name) + " " + k, Asset(kind, name, prefix + "." + k + (".0" if kind == "item" else "")))
            for k, name in table.items()
        ),
        key=lambda pair: (pair[0], pair[1].subject),
    )


class TextDialog(Dialog):
    accept_text = "Szöveg hozzáadása"

    def body(self, frame):
        ttk.Label(frame, text="Név a könyvtárban").pack(anchor="w")
        self.name_field = ttk.Entry(frame, width=48)
        self.name_field.pack(fill="x")
        ttk.Label(frame, text="Beszélő").pack(anchor="w")
        self.speaker = ttk.Entry(frame)
        self.speaker.insert(0, "Mesélő")
        self.speaker.pack(fill="x")
        ttk.Label(frame, text="A játékosnak megjelenő szöveg").pack(anchor="w")
        self.line = tk.Text(frame, width=48, height=5, wrap="word")
        self.line.pack(fill="x")
        self.problem = ttk.Label(frame, foreground=DANGER)
        return self.name_field

    def validate(self):
        name, speaker, line = (
            self.name_field.get().strip(),
            self.speaker.get().strip(),
            self.line.get("1.0", "end-1c").strip(),
        )
        for value, field, message in ((name, self.name_field, "Adj nevet a könyvtárbejegyzésnek."),
                                      (speaker, self.speaker, "Add meg a beszélőt."),
                                      (line, self.line, "Írd be a játékosnak megjelenő szöveget.")):
            if not value:
                self.problem.configure(text=message)
                self.problem.pack(anchor="w", pady=(5, 0))
                self.initial_focus = field
                return False
        self.result = {"name": name, "speaker": speaker, "line": line}
        return True


class PointerDrag:
    def __init__(self, root, route, hint, finish):
        self.root, self.route, self.hint, self.finish = root, route, hint, finish
        self.pending = self.ghost = None
        self.root.bind("<Escape>", lambda _: self.cancel(), add=True)
        self.root.bind("<ButtonPress-3>", lambda _: self.cancel(), add=True)

    def bind(self, widget, resolve):
        def press(e):
            self.cancel()
            try:
                asset = resolve(e)
            except ValueError as error:
                self.hint(str(error))
                return "break"
            if asset is not None:
                self.pending = (asset, e.x_root, e.y_root)
                widget.focus_set()

        def move(e):
            if not self.pending:
                return None
            asset, x, y = self.pending
            if self.ghost is None:
                if max(abs(x - e.x_root), abs(y - e.y_root)) < 5:
                    return None
                self.ghost = tk.Label(
                    self.root,
                    text=asset.name,
                    padx=7,
                    pady=3,
                    fg=TITLE,
                    bg=SELECT,
                    borderwidth=1,
                    relief="solid",
                )
            self.ghost.place(
                x=e.x_root - self.root.winfo_rootx() + 15, y=e.y_root - self.root.winfo_rooty() + 16
            )
            self.ghost.lift()
            self.route(asset, e.x_root, e.y_root, False)
            return "break"

        def release(e):
            if not self.pending:
                return None
            asset = self.pending[0]
            dragged = self.ghost is not None
            self.cancel()
            if dragged:
                self.route(asset, e.x_root, e.y_root, True)
                return "break"

        widget.bind("<ButtonPress-1>", press, add=True)
        widget.bind("<B1-Motion>", move, add=True)
        widget.bind("<ButtonRelease-1>", release, add=True)

    def cancel(self):
        self.pending = None
        if self.ghost is not None:
            self.ghost.destroy()
            self.ghost = None
            self.finish()


class AssetShelf(tk.Frame):
    def __init__(self, parent, view):
        super().__init__(parent, bg=PANEL)
        self.view = view
        self.group = tk.StringVar(value="Lépések")
        self.query = tk.StringVar()
        self.count = tk.StringVar(value="1")
        self.level = tk.StringVar(value="0")
        self.matches = []
        self.columnconfigure(0, weight=1)
        self.rowconfigure(3, weight=1)
        ttk.Label(self, text="Tartalomkönyvtár", style="Section.TLabel").grid(row=0, sticky="w", pady=(3, 5))
        groups = ttk.Combobox(self, textvariable=self.group, values=list(GROUPS), state="readonly")
        groups.grid(row=1, sticky="ew")
        groups.bind("<<ComboboxSelected>>", lambda _: self.refresh())
        searchbar = ttk.Frame(self)
        searchbar.grid(row=2, sticky="ew", pady=(5, 5))
        ttk.Label(searchbar, text="Keresés", style="Muted.TLabel").pack(side="left", padx=(0, 5))
        self.search = ttk.Entry(searchbar, textvariable=self.query, width=8)
        self.search.pack(side="left", fill="x", expand=True)
        self.query.trace_add("write", lambda *_: self.refresh())
        area = ttk.Frame(self)
        area.grid(row=3, sticky="nsew")
        self.list = tk.Listbox(
            area,
            bg=FIELD,
            fg=TEXT,
            selectbackground=SELECT,
            selectforeground=TITLE,
            activestyle="dotbox",
            highlightthickness=1,
            highlightbackground=BORDER,
            highlightcolor=ACCENT,
            exportselection=False,
            height=8,
            borderwidth=0,
            font=(FONT, 10),
        )
        scroll = ttk.Scrollbar(area, command=self.list.yview)
        self.list.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.list.pack(fill="both", expand=True)
        self.empty = tk.Label(area, bg=FIELD, fg=MUTED, wraplength=140)
        self.list.bind("<<ListboxSelect>>", self.identify_unnamed)
        self.options = ttk.Frame(self)
        for col, (caption, var, high) in enumerate((("Darab", self.count, 50000), ("Szint", self.level, 255))):
            self.options.columnconfigure(col, weight=1, uniform="amount")
            ttk.Label(self.options, text=caption, style="Muted.TLabel").grid(row=0, column=col, sticky="w")
            ttk.Spinbox(self.options, from_=1 if var is self.count else 0, to=high, textvariable=var,
                        width=4).grid(row=1, column=col, sticky="ew", padx=(0, 4) if not col else 0)
        self.new = ttk.Button(self, text="Új szöveg…", style="Quiet.TButton", command=self.new_text)
        self.add = ttk.Button(self, text="Hozzáadás a gráfhoz", command=self.use_selected)
        self.add.grid(row=5, sticky="ew", pady=(4, 0))
        self.bin = tk.Label(
            self, text="Húzd ide a törléshez", wraplength=150, pady=3, fg=DANGER, bg="#312333",
            highlightthickness=1, highlightbackground="#694454"
        )
        self.bin.grid(row=6, sticky="ew", pady=(5, 0))
        view.dragger.bind(self.list, self.grab_row)
        self.list.bind("<Return>", self.use_selected)
        self.list.bind("<Double-Button-1>", self.use_selected)
        self.refresh()

    def identify_unnamed(self, _):
        selected = self.list.curselection()
        self.add.state(["!disabled"] if selected else ["disabled"])
        if selected and selected[0] < len(self.matches):
            asset = self.matches[selected[0]]
            if asset.kind == "item" and asset.name == "Névtelen tárgy":
                self.view.studio.status.set(
                    "Fordítás nélküli tárgy · " + asset.subject.removeprefix("item.").rsplit(".", 1)[0]
                )

    def new_text(self):
        row = TextDialog(self, title="Új szövegdoboz").result
        if row:
            self.view.studio.board.setdefault("texts", []).append(row)
            self.query.set("")
            self.refresh()
            self.view.studio.save_layout()

    def refresh(self):
        self.options.grid_remove()
        self.new.grid_remove()
        self.add.state(["disabled"])
        kind = GROUPS[self.group.get()]
        if kind == "step":
            rows = [(folded(TYPES[k]), Asset("step", TYPES[k], k)) for k in STEPS]
        elif kind == "phrase":
            self.new.grid(row=4, sticky="ew", pady=(4, 0))
            entries = {}
            board = getattr(self.view.studio, "board", {})

            def include(name, speaker, line):
                if line:
                    entries[(name, speaker, line)] = Asset("phrase", name, line=line, speaker=speaker)

            for t in board.get("texts", []):
                include(t["name"], t["speaker"], t["line"])
            for card in board.get("cards", {}).values():
                include(card.get("speaker") or "Történeti jegyzet", card.get("speaker"), card.get("line"))
                for n in card.get("flow", {}).get("nodes", {}).values():
                    if n["kind"] in ("text", "dialogue"):
                        include(n.get("name") or n["speaker"], n["speaker"], n["line"])
            rows = [(folded(a.name + " " + (a.speaker or "") + " " + a.line), a) for a in entries.values()]
        else:
            rows = catalog_rows(kind)
            if kind == "item":
                self.options.grid(row=4, sticky="ew", pady=3)
        query = folded(self.query.get().strip())
        self.matches = [asset for match, asset in rows if query in match]
        self.list.delete(0, "end")
        if self.matches:
            self.empty.place_forget()
            self.list.insert("end", *(a.name for a in self.matches))
        else:
            self.empty.configure(text="Nincs találat." if query else "A könyvtár üres.")
            self.empty.place(in_=self.list, relx=.5, y=8, anchor="n", relwidth=.92)

    def grab_row(self, e):
        row = self.list.nearest(e.y)
        bbox = self.list.bbox(row) if row >= 0 else None
        if not bbox or not bbox[1] <= e.y < bbox[1] + bbox[3] + 1:
            return None
        return self.row_asset(row)

    def row_asset(self, row):
        asset = self.matches[row]
        if asset.kind == "item":
            try:
                amount, level = int(self.count.get()), int(self.level.get())
                if not (1 <= amount <= 50000 and 0 <= level <= 255):
                    raise ValueError
            except ValueError as error:
                raise ValueError("A darabszám 1–50 000, a fejlesztési szint 0–255 lehet.") from error
            index = target_names()
            base = asset.subject.removeprefix("item.").rsplit(".", 1)[0]
            profile = index.get("item_profiles", {}).get(base)
            if profile is not None and level not in index["levels"].get(profile, []):
                raise ValueError("Ehhez a tárgyhoz nem tartozik ilyen fejlesztési szint.")
            asset = replace(asset, count=amount, subject=asset.subject.rsplit(".", 1)[0] + "." + str(level))
        return asset

    def use_selected(self, _event=None):
        try:
            selected = self.list.curselection()
            if not selected:
                return
            asset = self.row_asset(selected[0])
            if self.view.code:
                self.view.drop_on(self.view.code, asset, self.view.selected if asset.kind != "step" else None)
            else:
                self.view.studio.status.set("Először válassz vagy hozz létre egy küldetést.")
        except ValueError as error:
            self.view.studio.status.set(str(error))
        return "break"
