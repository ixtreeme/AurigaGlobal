"""A named map picker; entry coordinates always come from map files."""
import tkinter as tk
from tkinter import ttk

from map_catalog import MapCatalog


class DungeonMapPicker(ttk.Frame):
    def __init__(self, parent, studio, initial=1):
        super().__init__(parent)
        self.studio, self.initial, self.changed = studio, initial, None
        self.indices = []
        ttk.Label(self, text="Kazamata alaptérképe", style="Section.TLabel").pack(anchor="w")
        self.choice = ttk.Combobox(self, state="readonly", width=34)
        self.choice.pack(fill="x", pady=3)
        self.choice.bind("<<ComboboxSelected>>", self.describe)
        self.description = tk.StringVar()
        buttons = ttk.Frame(self)
        buttons.pack(fill="x", pady=(3, 5))
        ttk.Button(buttons, text="Térképmappa…", command=self.browse).pack(side="left")
        ttk.Button(buttons, text="Újraolvasás", style="Quiet.TButton",
                   command=self.refresh).pack(side="left", padx=4)
        summary = ttk.Label(self, textvariable=self.description, wraplength=330, justify="left",
                            style="Muted.TLabel")
        summary.pack(fill="x", pady=(0, 4))
        summary.bind("<Configure>", lambda event: summary.configure(wraplength=max(120, event.width - 6)))
        self.refresh()

    def browse(self):
        if self.studio.choose_maps(self):
            self.refresh()

    def refresh(self):
        selected = self.indices[self.choice.current()] if self.choice.current() >= 0 else self.initial
        self.indices = []
        self.choice.set("")
        self.choice["values"] = ()
        try:
            if not self.studio.map_root:
                raise ValueError("Válaszd ki a szerver data/map mappáját. A belépési pontot a town.json adja.")
            catalog = MapCatalog(self.studio.map_root)
            self.indices = sorted(catalog.names)
            self.choice["values"] = [f"{catalog.names[i]} · {i}" for i in self.indices]
            if selected in self.indices:
                self.choice.current(self.indices.index(selected))
            else:
                raise ValueError("A mentett térkép nincs a kiválasztott indexben. Válassz alaptérképet.")
            self.describe()
        except (ValueError, OSError) as error:
            self.description.set(str(error))

    def resolve(self):
        selected = self.choice.current()
        if not self.studio.map_root or selected < 0:
            raise ValueError("Válaszd ki a térképfájlok mappáját és a kazamata alaptérképét.")
        return MapCatalog(self.studio.map_root).get(self.indices[selected])

    def describe(self, _=None):
        try:
            info = self.resolve()
            if self.changed:
                self.changed(info)
            self.description.set(f"Automatikus belépés: {info.entry_x}/{info.entry_y} · town.json → spawn\n"
                                 f"Térkép: {info.width / 100:g} × {info.height / 100:g} csempe\nForrás: {self.studio.map_root}")
        except (ValueError, OSError) as error:
            self.description.set(str(error))
