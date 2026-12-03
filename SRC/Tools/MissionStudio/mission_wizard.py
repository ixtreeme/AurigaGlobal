"""One-page wizard using the same target pickers as the graph editor."""
import tkinter as tk
from tkinter import messagebox, ttk

from authoring import TEMPLATES, create_from_template
from campaign import empty_board
from mission_source import new_package
from target_names import display
from map_view import DungeonMapPicker
from nexoria_theme import Dialog


class MissionWizard(Dialog):
    accept_text = "Küldetés létrehozása"

    def __init__(self, parent, pick, studio):
        self.pick, self.studio = pick, studio
        super().__init__(parent, "Gyors küldetéskészítés")

    def body(self, frame):
        frame.columnconfigure(0, weight=1)
        details = ttk.LabelFrame(frame, text="Megbízás", padding=(10, 5))
        details.grid(row=0, column=0, sticky="ew")
        details.columnconfigure(1, weight=1)
        self.values, self.targets = {}, {}
        self.target_buttons, self.target_labels = {}, {}
        ttk.Label(details, text="Sablon").grid(row=0, column=0, sticky="w", padx=(0, 10))
        self.template = ttk.Combobox(details, state="readonly", width=32,
                                     values=[name for name, _ in TEMPLATES.values()])
        self.template.grid(row=0, column=1, sticky="ew")
        self.template.current(0)
        self.hint = ttk.Label(details, wraplength=485, style="Muted.TLabel")
        self.hint.grid(row=1, column=0, columnspan=2, sticky="w", pady=(3, 7))
        ttk.Label(details, text="Küldetés neve").grid(row=2, column=0, sticky="w", padx=(0, 10))
        self.values["name"] = tk.StringVar()
        self.name_entry = ttk.Entry(details, textvariable=self.values["name"])
        self.name_entry.grid(row=2, column=1, sticky="ew")
        ttk.Label(details, text="Megbízás szövege").grid(row=3, column=0, sticky="nw", padx=(0, 10), pady=(6, 0))
        self.summary = tk.Text(details, height=3, width=38, wrap="word", undo=True)
        self.summary.grid(row=3, column=1, sticky="ew", pady=(5, 0))
        targets = ttk.LabelFrame(frame, text="Célpontok", padding=(10, 5))
        targets.grid(row=1, column=0, sticky="ew", pady=6)
        targets.columnconfigure(1, weight=1)
        for row, (key, caption) in enumerate((("npc", "Küldetésadó"), ("enemy", "Vadászat célpontja"),
                                             ("boss", "Kazamata főellensége"), ("item", "Tárgy"),
                                             ("target_npc", "Hírvivő célpontja"))):
            self.target_labels[key] = ttk.Label(targets, text=caption)
            self.target_labels[key].grid(row=row, column=0, sticky="w", padx=(0, 10), pady=2)
            self.targets[key] = ""
            self.target_buttons[key] = ttk.Button(targets, text="Kiválasztás…", command=lambda k=key: self.choose(k))
            self.target_buttons[key].grid(row=row, column=1, sticky="ew", pady=2)
        self.map_picker = DungeonMapPicker(targets, self.studio)
        self.map_picker.grid(row=5, column=0, columnspan=2, sticky="ew", pady=(5, 0))
        amounts = ttk.LabelFrame(frame, text="Feltételek és jutalmak", padding=(10, 5))
        amounts.grid(row=2, column=0, sticky="ew")
        for col in (1, 3):
            amounts.columnconfigure(col, weight=1, uniform="amount")
        for index, (key, caption, default, maximum) in enumerate((
                ("level", "Karakterszint", 1, 255), ("count", "Darabszám", 1, 50000),
                ("experience", "Tapasztalat (XP)", 100, 2**63 - 1), ("gold", "Yang", 1000, 2**63 - 1))):
            row, pair = divmod(index, 2)
            ttk.Label(amounts, text=caption).grid(row=row, column=pair*2, sticky="w",
                                                   padx=(9 if pair else 0, 5), pady=3)
            self.values[key] = tk.StringVar(value=str(default))
            ttk.Spinbox(amounts, from_=int(key == "count"), to=maximum,
                        textvariable=self.values[key], width=9).grid(row=row, column=pair*2 + 1, sticky="ew", pady=3)
        self.template.bind("<<ComboboxSelected>>", self.update_template)
        self.update_template()
        return self.name_entry

    def kind(self):
        return list(TEMPLATES)[self.template.current()]

    def update_template(self, _=None):
        kind = self.kind()
        if kind == "dungeon":
            self.map_picker.grid()
        else:
            self.map_picker.grid_remove()
        self.hint.config(text=TEMPLATES[kind][1] + (
            "\nA választás egyik ága XP-t, a másik Yangot ad. Mindkettő leadja a gyűjtött tárgyakat."
            if kind == "choice" else ""))
        active = {"npc"}
        if kind in ("hunt", "choice", "dungeon"):
            active.add("enemy")
        if kind == "dungeon":
            active.add("boss")
        if kind in ("delivery", "craft", "choice"):
            active.add("item")
        if kind == "talk":
            active.add("target_npc")
        for key, button in self.target_buttons.items():
            if key in active:
                button.grid()
                self.target_labels[key].grid()
            else:
                button.grid_remove()
                self.target_labels[key].grid_remove()

    def choose(self, key):
        event = {"npc": "npc_interacted", "target_npc": "npc_interacted",
                 "boss":"boss_defeated",
                 "enemy": "mob_killed", "item": "item_crafted" if self.kind() == "craft" else "item_collected"}[key]
        result = self.pick(self, event, self.targets[key])
        if result:
            self.targets[key] = result
            self.target_buttons[key].config(text=display(result))

    def validate(self):
        try:
            settings = {key: value.get().strip() for key, value in self.values.items()}
            for key in ("level", "count", "experience", "gold"):
                if not settings[key].isascii() or not settings[key].isdecimal():
                    raise ValueError("A szint, darabszám és jutalom mezőibe egész számot írj.")
                settings[key] = int(settings[key])
            settings.update(self.targets, template=self.kind(), summary=self.summary.get("1.0", "end-1c").strip())
            if self.kind() == "dungeon":
                settings["dungeon_map"] = self.map_picker.resolve()
            settings["speaker"] = display(settings["npc"])
            create_from_template(new_package(), empty_board(), {}, settings)
            self.result = settings
            return True
        except (ValueError, KeyError, TypeError) as error:
            messagebox.showerror("Küldetésvarázsló", str(error), parent=self)
            return False
