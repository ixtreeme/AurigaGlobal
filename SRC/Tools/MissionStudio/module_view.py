"""Module library and typed instance parameters for the Tk authoring surface."""
import json
import re
import tkinter as tk
from copy import deepcopy
from pathlib import Path
from tkinter import filedialog, messagebox, simpledialog, ttk

from quest_modules import builtins, capture, configured_flow, instance, validate_definition, value_at
from quest_flow import fresh_id, title, validate
from quest_assets import insertion, reward_subject
from map_catalog import apply_map, validate_module_map
from map_view import DungeonMapPicker
from nexoria_theme import Dialog


class ModuleParameters(Dialog):
    accept_text = "Mentés"

    def __init__(self, view, key):
        self.view, self.key = view, key
        self.n = deepcopy(view.flow["nodes"][key])
        self.fields = {}
        super().__init__(view, self.n["definition"]["name"] + " · Paraméterek")

    def body(self, parent):
        definition = self.n["definition"]
        ttk.Label(parent, text=f"Rögzített verzió: {definition['version']} · {definition.get('description', '')}",
                  wraplength=580).pack(anchor="w", pady=5)
        body = ttk.Frame(parent)
        body.pack(fill="both", expand=True)
        flow = configured_flow(self.n)
        self.name = tk.StringVar(value=title(self.n))
        ttk.Label(body, text="Példány neve").pack(anchor="w")
        first = ttk.Entry(body, textvariable=self.name)
        first.pack(fill="x", pady=(0, 8))
        ttk.Label(body, text="Időkeret (másodperc, 0 = korlátlan)").pack(anchor="w")
        seconds,ms=divmod(self.n.get("timeout_ms",definition.get("timeout_ms",0)),1000)
        self.timeout = tk.StringVar(value=(f"{seconds}.{ms:03}".rstrip("0").rstrip(".")))
        ttk.Entry(body,textvariable=self.timeout).pack(fill="x")
        self.map_picker = None
        dungeon = self.n.get("dungeon", definition.get("dungeon"))
        if dungeon:
            self.map_picker = DungeonMapPicker(body, self.view.studio, dungeon["map"])
            self.map_picker.pack(fill="x", pady=8)
        for p in definition["parameters"]:
            ttk.Label(body, text=p["label"], wraplength=570).pack(anchor="w", pady=(6, 0))
            row = ttk.Frame(body)
            row.pack(fill="x")
            value = value_at(flow, p["path"])
            if p["kind"] == "item":
                value = reward_subject(value)
            var = tk.StringVar(value=str(value))
            self.fields[p["id"]] = var
            ttk.Entry(row, textvariable=var).pack(side="left", fill="x", expand=True)
            if p["kind"] in ("target", "item"):
                def choose(param=p, field=var):
                    # Use the same catalog dialog as the working quick-mission wizard.
                    picked = self.view.studio.pick_module_target(self, param["event"], field.get())
                    if picked:
                        field.set(picked)
                ttk.Button(row, text="Kiválasztás…", command=choose).pack(side="right", padx=4)
        if self.map_picker:
            self.map_picker.changed = self.map_changed
            self.map_picker.describe()
        return first

    def map_changed(self, info):
        previous = self.n.get("dungeon", self.n["definition"]["dungeon"])
        changes = {}
        for parameter in self.n["definition"]["parameters"]:
            coordinate = parameter["path"][-1]
            if coordinate in ("spawn_x", "spawn_y"):
                text = self.fields[parameter["id"]].get().strip()
                if not text.isascii() or not text.isdecimal() or len(text) > 5:
                    raise ValueError("Az ellenfelek megjelenési pontjához egész szám szükséges.")
                axis = "entry_x" if coordinate == "spawn_x" else "entry_y"
                changes[parameter["id"]] = int(text) + info.binding[axis] - previous[axis]
        for key, value in changes.items():
            self.fields[key].set(str(value))
        self.n["dungeon"] = info.binding

    def validate(self):
        try:
            n = deepcopy(self.n)
            n["name"] = self.name.get().strip()
            if not n["name"]:
                raise ValueError("Adj nevet a modulpéldánynak.")
            seconds=self.timeout.get().strip().replace(",",".")
            if not re.fullmatch(r"[0-9]{1,6}(\.[0-9]{1,3})?",seconds):
                raise ValueError("Az időkeret 0–604800 másodperc lehet.")
            whole,_,fraction=seconds.partition(".")
            n["timeout_ms"]=int(whole)*1000+int((fraction+"000")[:3])
            if n["timeout_ms"]>604800000:
                raise ValueError("Az időkeret legfeljebb hét nap lehet.")
            if self.map_picker and not n["timeout_ms"]:
                raise ValueError("A kazamatához pozitív időkeret szükséges.")
            for p in n["definition"]["parameters"]:
                value = self.fields[p["id"]].get().strip()
                if p["kind"] not in ("text", "target", "item"):
                    if not value.isascii() or not value.isdecimal() or len(value) > 19:
                        raise ValueError(p["label"] + " · Egész számot adj meg.")
                    value = int(value)
                n.setdefault("values", {})[p["id"]] = value
            if self.map_picker:
                info = self.map_picker.resolve()
                n = apply_map(n, info)
                validate_module_map(n, info)
            validate(configured_flow(n))
            self.result = n
            return True
        except (ValueError, KeyError, TypeError) as error:
            messagebox.showerror("Modulparaméter", str(error), parent=self)
            return False


class ModuleLibrary(Dialog):
    accept_text = "Beillesztés a küldetésbe"

    def __init__(self, view):
        self.view = view
        super().__init__(view, "Újrafelhasználható modulok")

    def body(self, parent):
        ttk.Label(parent, text="Elérhető modulok", style="Section.TLabel").pack(anchor="w", pady=(0, 5))
        catalog = ttk.Frame(parent)
        catalog.pack(fill="both", expand=True)
        self.list = tk.Listbox(catalog, width=48, height=8, exportselection=False)
        scrollbar = ttk.Scrollbar(catalog, orient="vertical", command=self.list.yview)
        self.list.configure(yscrollcommand=scrollbar.set)
        scrollbar.pack(side="right", fill="y")
        self.list.pack(fill="both", expand=True)
        self.list.bind("<<ListboxSelect>>", self.describe)
        self.list.bind("<Double-Button-1>", lambda _: self.ok())
        self.description = tk.StringVar()
        description = ttk.Label(parent, textvariable=self.description, wraplength=410,
                                style="Muted.TLabel", justify="left")
        description.pack(fill="x", pady=8)
        self.map_picker = DungeonMapPicker(parent, self.view.studio)
        tools = ttk.LabelFrame(parent, text="Modulkönyvtár kezelése", padding=(6, 5))
        tools.pack(fill="x", pady=(1, 6))
        for index, (text, command) in enumerate((
                ("Kijelölés mentése…", self.save_selection), ("Új verzió kijelölésből", self.new_version),
                ("Importálás…", self.import_module), ("Exportálás…", self.export_module))):
            row, col = divmod(index, 2)
            tools.columnconfigure(col, weight=1)
            ttk.Button(tools, text=text, command=command, style="Quiet.TButton").grid(
                row=row, column=col, sticky="ew", padx=2, pady=2)
        self.refresh()
        return self.list

    def refresh(self):
        self.rows = list({(d["id"],d["version"]): d for d in
                          [*builtins(), *self.view.studio.board.get("module_library", [])]}.values())
        self.list.delete(0, "end")
        for d in self.rows:
            self.list.insert("end", f"{d['name']} · v{d['version']} · {len(d['parameters'])} paraméter")
        if self.rows:
            self.list.selection_set(len(self.rows)-1 if self.view.studio.board.get("module_library") else 0)
        self.describe()

    def selected(self):
        selection = self.list.curselection()
        if not selection:
            raise ValueError("Válassz modult a könyvtárból.")
        return self.rows[selection[0]]

    def describe(self, _=None):
        if self.list.curselection():
            definition = self.selected()
            self.description.set(definition.get("description", ""))
            if definition.get("dungeon"):
                self.map_picker.pack(fill="x", pady=5)
            else:
                self.map_picker.pack_forget()

    def add(self, definition):
        validate_definition(definition)
        library = self.view.studio.board.get("module_library", [])
        match = next((d for d in [*builtins(), *library] if (d["id"], d["version"]) == (definition["id"], definition["version"])), None)
        if match:
            if match != definition:
                raise ValueError("Ez a modulverzió már más tartalommal létezik. Ments új verziót.")
            return
        if len(library) >= 128:
            raise ValueError("A modulkönyvtár legfeljebb 128 verziót tartalmazhat.")
        self.view.studio.board.setdefault("module_library", []).append(deepcopy(definition))
        self.view.studio.save_layout()
        self.refresh()

    def save_selection(self, previous=None):
        try:
            name = simpledialog.askstring("Modul mentése", "Modul neve", initialvalue=(previous or {}).get("name", "Új modul"), parent=self)
            if not name:
                return
            version = max((d["version"] for d in self.rows if previous and d["id"] == previous["id"]), default=0) + 1
            definition = capture(self.view.flow, self.view.selected_keys(), name,
                                 (previous or {}).get("description", "Saját újrafelhasználható részfolyamat."),
                                 (previous or {}).get("id"), version)
            self.add(definition)
        except (ValueError, KeyError, TypeError) as error:
            messagebox.showerror("Modul mentése", str(error), parent=self)

    def new_version(self):
        try:
            self.save_selection(self.selected())
        except ValueError as error:
            messagebox.showerror("Modulverzió", str(error), parent=self)

    def import_module(self):
        path = filedialog.askopenfilename(parent=self, filetypes=[("Mission modul", "*.aurmodule.json"), ("JSON", "*.json")])
        if path:
            try:
                from mission_source import read_json
                self.add(read_json(Path(path)))
            except (ValueError, KeyError, TypeError, OSError) as error:
                messagebox.showerror("Modul importálása", str(error), parent=self)

    def export_module(self):
        try:
            d = self.selected()
            path = filedialog.asksaveasfilename(parent=self, defaultextension=".aurmodule.json",
                                              initialfile="modul.aurmodule.json")
            if path:
                Path(path).write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        except (ValueError, OSError) as error:
            messagebox.showerror("Modul exportálása", str(error), parent=self)

    def validate(self):
        view = self.view
        try:
            d = self.selected()
            if not view.flow or view.flow.get("readonly"):
                raise ValueError("Nyiss meg egy szerkeszthető küldetést.")
            candidate = deepcopy(view.flow)
            key = fresh_id()
            pos = view.free_position(candidate, (250, 160))
            pin = instance(d, *pos)
            if d.get("dungeon"):
                info = self.map_picker.resolve()
                pin = apply_map(pin, info)
                validate_module_map(pin, info)
            candidate["nodes"][key] = pin
            insertion(candidate, key, view.selected, view.edge)
            validate(candidate)
            view.flow = candidate
            view.selected, view.selection, view.edge = key, {key}, None
            view.commit()
            self.result = key
            return True
        except (ValueError, KeyError, TypeError) as error:
            messagebox.showerror("Modul beillesztése", str(error), parent=self)
            return False
