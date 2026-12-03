import os
from copy import deepcopy
from pathlib import Path
import shutil
import subprocess
import tempfile
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk
from uuid import uuid4

from dungeon_objectives import DUNGEONS, MODES, dungeon_title, parse_dungeon_subject
from authoring import History, compiler_diagnostics, create_from_template, diagnostics
from mission_wizard import MissionWizard
from mission_locales import export_unity_locales, localize, read_tables, write_tables
from mission_source import EVENTS, check_counter, add_objective, build_draft, check_source, compile_source, new_mission, new_package
from mission_source import completion_reward, objective_subject, read_json, save_draft, set_completion_reward
from mission_source import edit_translation, source_digest
from target_names import display, folded, target_names
from campaign import check_board, crown_example, empty_board, place_missing, remove_mission
from campaign_view import CampaignView
import nexoria_theme as nx
from quest_flow import example_flow, validate
from quest_flow_view import QuestFlowView, details, native_title, title


class TargetPicker(nx.Dialog):
    def __init__(self, parent, event, current="", wildcard=True):
        self.event, self.current, self.wildcard = event, current, wildcard
        super().__init__(parent, "Célpont kiválasztása")

    def body(self, frame):
        self.prefix = EVENTS[self.event][1]
        is_item = self.prefix == "item."
        index = target_names()
        group = "item" if is_item else "npc" if self.event == "npc_interacted" else "enemy"
        choices = index.get(group, index.get("mob", {}))
        self.choices = sorted(((key, name, folded(name)) for key, name in choices.items()), key=lambda row: row[2])
        ttk.Label(frame, text="Keresés név szerint").pack(anchor="w")
        self.query = tk.StringVar()
        entry = ttk.Entry(frame, textvariable=self.query, width=44)
        entry.pack(fill="x", pady=4)
        box = ttk.Frame(frame)
        box.pack(fill="both", expand=True)
        self.list = tk.Listbox(box, width=48, height=13, exportselection=False)
        bar = ttk.Scrollbar(box, command=self.list.yview)
        self.list.configure(yscrollcommand=bar.set)
        self.list.pack(side="left", fill="both", expand=True)
        bar.pack(side="right", fill="y")
        self.level = tk.StringVar(value=self.current.rsplit(".", 1)[-1] if is_item and self.current.startswith("item.") else "0")
        if is_item:
            ttk.Label(frame, text="Fejlesztési szint").pack(anchor="w")
            ttk.Spinbox(frame, from_=0, to=255, textvariable=self.level).pack(anchor="w")
        self.result_count = ttk.Label(frame, style="Muted.TLabel")
        self.result_count.pack(anchor="w", pady=(4, 0))
        self.query.trace_add("write", self.filter)
        self.list.bind("<Double-1>", lambda _: self.ok())
        self.filter()
        return entry

    def filter(self, *_):
        query = folded(self.query.get().strip())
        self.matches = [(key, name) for key, name, text in self.choices if query in text or key == query]
        if self.wildcard and (not query or query == "*" or query in "barmelyik"):
            self.matches.insert(0, ("*", "Bármelyik"))
        self.result_count.configure(text=f"{len(self.matches)} találat" if self.matches else "Nincs találat. Próbálj más nevet vagy azonosítót.")
        self.list.delete(0, "end")
        if self.matches:
            self.list.insert("end", *(name for _, name in self.matches))
            selected = self.current.removeprefix(self.prefix)
            if self.prefix == "item.":
                selected = selected.rpartition(".")[0]
            index = next((i for i, (key, _) in enumerate(self.matches) if key == selected), 0)
            self.list.selection_set(index)
            self.list.see(index)

    def validate(self):
        if not self.list.curselection():
            return False
        key, _ = self.matches[self.list.curselection()[0]]
        try:
            target = key if key == "*" or self.prefix != "item." else key + "." + self.level.get()
            self.result = objective_subject(self.event, target)
            return True
        except ValueError as error:
            messagebox.showerror("Célpont", str(error), parent=self)
            return False


class ObjectiveDialog(nx.Dialog):
    def __init__(self, parent, values):
        self.values = values
        super().__init__(parent, "Küldetéscél")

    def body(self, frame):
        title, event, subject, goal = self.values[:4]
        self.distinct = tk.BooleanVar(value=self.values[4] if len(self.values) > 4 else False)
        self.name = tk.StringVar(value=title)
        self.event = tk.StringVar(value=EVENTS[event][0])
        self.target = tk.StringVar(value=subject)
        self.count = tk.StringVar(value=str(goal))
        frame.columnconfigure(1, weight=1)
        for row, label_ in enumerate(("Cél neve", "Esemény", "Célpont", "Darabszám")):
            caption = ttk.Label(frame, text=label_)
            caption.grid(row=row, column=0, padx=(0, 12), pady=6, sticky="w")
            if row == 2:
                self.target_caption = caption
        first = ttk.Entry(frame, textvariable=self.name, width=42)
        first.grid(row=0, column=1, sticky="ew")
        combo = ttk.Combobox(frame, textvariable=self.event, values=[e[0] for e in EVENTS.values()],
                             state="readonly", width=39)
        combo.grid(row=1, column=1, sticky="ew")
        self.pick = ttk.Button(frame, text=display(subject) or "Kiválasztás…", command=self.choose)
        self.pick.grid(row=2, column=1, sticky="ew")
        self.dungeon_fields = ttk.Frame(frame)
        self.dungeon_fields.grid(row=2, column=1, sticky="ew")
        self.templates = sorted(DUNGEONS, key=lambda key: folded(DUNGEONS[key]))
        self.dungeon = ttk.Combobox(self.dungeon_fields, state="readonly", width=39,
                                    values=[DUNGEONS[key] for key in self.templates])
        self.dungeon.pack(fill="x")
        modes = ttk.Frame(self.dungeon_fields)
        modes.pack(anchor="w", pady=4)
        ttk.Label(modes, text="Teljesítési mód").pack(side="left", padx=(0, 8))
        self.mode = tk.StringVar()
        for key, label in MODES.items():
            ttk.Radiobutton(modes, text=label, variable=self.mode, value=key).pack(side="left")
        if event == "dungeon_completed" and subject:
            template, mode = parse_dungeon_subject(subject)
            self.dungeon.current(self.templates.index(template))
            self.mode.set(mode)
        self.show_target()
        combo.bind("<<ComboboxSelected>>", self.show_target)
        ttk.Entry(frame, textvariable=self.count, width=42).grid(row=3, column=1)
        ttk.Checkbutton(frame, text="Minden célponttípus csak egyszer számít",
                        variable=self.distinct).grid(row=4, column=0, columnspan=2, sticky="w", pady=4)
        return first

    def show_target(self, changed=None):
        if changed:
            self.target.set("")
            self.pick.config(text="Kiválasztás…")
        if self.event.get() == EVENTS["dungeon_completed"][0]:
            self.target_caption.configure(text="Kazamata")
            self.pick.grid_remove()
            self.dungeon_fields.grid()
        else:
            self.target_caption.configure(text="Célpont")
            self.dungeon_fields.grid_remove()
            self.pick.grid()

    def choose(self):
        event = next(key for key, (label, _) in EVENTS.items() if label == self.event.get())
        result = TargetPicker(self, event, self.target.get()).result
        if result:
            self.target.set(result)
            self.pick.config(text=display(result))

    def validate(self):
        try:
            event = next(key for key, (label, _) in EVENTS.items() if label == self.event.get())
            target = self.target.get().strip()
            name = self.name.get().strip()
            if event == "dungeon_completed":
                index = self.dungeon.current()
                if index < 0 or self.mode.get() not in MODES:
                    raise ValueError("Válassz kazamatát és teljesítési módot.")
                target = f"dungeon.{self.templates[index]}.{self.mode.get()}"
                if not name or name == "Feladat" or (self.values[1] == event and name == display(self.values[2])):
                    name = dungeon_title(target)
            subject = objective_subject(event, target)
            count = int(self.count.get())
            if not name or not 1 <= count <= 1_000_000_000:
                raise ValueError("Adj meg célnevet és pozitív, legfeljebb egymilliárdos darabszámot.")
            check_counter(subject, count, self.distinct.get())
            self.result = (name, event, subject, count, self.distinct.get())
            return True
        except ValueError as error:
            messagebox.showerror(self.title(), str(error), parent=self)
            return False


class Studio:
    def __init__(self, root, drafts):
        self.root, self.drafts = root, drafts
        self.drafts.mkdir(parents=True, exist_ok=True)
        from map_catalog import discover_maps
        self.map_settings = self.drafts / ".settings/maps.json"
        self.map_root = discover_maps()
        if self.map_settings.is_file():
            try:
                saved = read_json(self.map_settings).get("map_root")
                if isinstance(saved, str) and saved:
                    self.map_root = Path(saved)
            except (OSError, ValueError, AttributeError):
                pass
        adjacent = Path(__file__).resolve().with_name("MissionCompiler.exe")
        self.compiler = os.environ.get("AURIGA_MISSION_COMPILER") or (
            str(adjacent) if adjacent.is_file() else shutil.which("MissionCompiler"))
        self.ecs_compiler = Path(os.environ.get("AURIGA_MAP_ECS_MISSION_COMPILER") or adjacent.parent / "map-ecs" / "MissionCompiler.exe")
        self.export_target = tk.StringVar(value="Map-ECS")
        self.root.title("Nexoria · Mission Studio")
        width = min(1440, root.winfo_screenwidth() - 32)
        height = min(920, root.winfo_screenheight() - 88)
        self.root.geometry(f"{width}x{height}")
        self.root.minsize(min(width, 760), min(height, 510))
        nx.install(root)
        self.status = tk.StringVar()
        self.mission_count = tk.StringVar()
        self.root.columnconfigure(0, weight=1)
        self.root.rowconfigure(2, weight=1)
        self.build_header()

        workspace = tk.Frame(root, bg=nx.BG)
        workspace.grid(row=2, column=0, sticky="nsew", padx=8, pady=(0, 6))
        workspace.rowconfigure(0, weight=1)
        workspace.columnconfigure(1, weight=1)
        self.dock = tk.Frame(workspace, bg=nx.PANEL, width=230)
        self.dock.grid(row=0, column=0, sticky="ns", padx=(0, 6))
        self.dock.pack_propagate(False)
        self.library_preferences = {}
        # Navigation shares a row with editing actions; use the notebook for
        # page ownership, selection events and keyboard traversal.
        style = ttk.Style(root)
        style.layout("Workspace.TNotebook.Tab", [])
        style.configure("Workspace.TNotebook", padding=0, borderwidth=0, tabmargins=0)
        self.tabs = ttk.Notebook(workspace, style="Workspace.TNotebook", takefocus=False)
        self.tabs.grid(row=0, column=1, sticky="nsew")
        self.campaign = CampaignView(self.tabs, self)
        self.flow_view = QuestFlowView(self.tabs, self)
        self.editor = ttk.Frame(self.tabs)
        self.pages = ((self.flow_view, "Küldetésgráf"), (self.campaign, "Kampánygráf"), (self.editor, "Részletek"))
        for page, title_ in self.pages:
            self.tabs.add(page, text=title_)
        self.build_navigation()
        self.build_details()

        footer = tk.Frame(root, bg=nx.PANEL, padx=14, pady=4)
        footer.grid(row=3, column=0, sticky="ew")
        footer.columnconfigure(0, weight=1)
        tk.Label(footer, textvariable=self.status, width=1, anchor="w", bg=nx.PANEL,
                 fg=nx.MUTED).grid(row=0, column=0, sticky="ew")
        tk.Label(footer, textvariable=self.mission_count, anchor="e", bg=nx.PANEL,
                 fg=nx.ACCENT).grid(row=0, column=1, padx=(12, 0))

        for key, command in (("<Control-o>", self.open_source), ("<Control-s>", self.save_layout),
                             ("<Control-n>", self.blank), ("<Control-Shift-N>", self.quick_mission),
                             ("<F4>", self.toggle_library), ("<F7>", self.check_errors)):
            root.bind(key, lambda event, fn=command: self.shortcut(event, fn))
        for index, (page, _) in enumerate(self.pages, 1):
            root.bind(f"<Alt-Key-{index}>", lambda event, tab=page: self.shortcut(event, lambda: self.tabs.select(tab)))
        for key, direction in (("<Control-z>", -1), ("<Control-y>", 1), ("<Control-Shift-Z>", 1)):
            root.bind(key, lambda event, d=direction: self.history_key(event, d))
        self.tabs.bind("<<NotebookTabChanged>>", self.update_navigation)
        self.root.bind("<Configure>", self.resize_shell, add=True)
        self.error_window = None
        self.history = None
        self.blank()

    def build_header(self):
        bar = tk.Frame(self.root, bg=nx.PANEL, padx=14, pady=7)
        bar.grid(row=0, column=0, sticky="ew")
        bar.columnconfigure(5, weight=1)
        self.brand_image = nx.brand_logo(bar)
        self.brand = tk.Label(bar, image=self.brand_image, bg=nx.PANEL)
        self.brand.grid(row=0, column=0, padx=(0, 12))
        self.brand_title = tk.Label(bar, text="Mission Studio", fg=nx.TITLE, bg=nx.PANEL,
                                    font=(nx.FONT, 16, "bold"), anchor="w")
        self.brand_title.grid(row=0, column=1, padx=(0, 16))

        self.file_menu = ttk.Menubutton(bar, text="Fájl", width=-1, takefocus=True)
        file_commands = tk.Menu(self.file_menu, tearoff=False)
        self.file_menu.configure(menu=file_commands)
        file_commands.add_command(label="Új csomag", accelerator="Ctrl+N", command=self.blank)
        file_commands.add_command(label="Megnyitás…", accelerator="Ctrl+O", command=self.open_source)
        file_commands.add_command(label="Mentés", accelerator="Ctrl+S", command=self.save_layout)
        file_commands.add_separator()
        file_commands.add_command(label="Új küldetés sablonból…", accelerator="Ctrl+Shift+N", command=self.quick_mission)
        samples = tk.Menu(file_commands, tearoff=False)
        samples.add_command(label="Mintaküldetés", command=self.flow_example)
        samples.add_command(label="Korona mintaterv", command=self.example)
        file_commands.add_cascade(label="Mintatervek", menu=samples)
        self.file_menu.grid(row=0, column=2, padx=(0, 4))
        self.open_button = ttk.Button(bar, text="Megnyitás…", width=-1, style="Quiet.TButton", command=self.open_source)
        self.open_button.grid(row=0, column=3, padx=(0, 4))
        self.new_button = ttk.Button(bar, text="Új küldetés…", width=-1, command=self.quick_mission)
        self.new_button.grid(row=0, column=4)

        self.export_label = tk.Label(bar, text="Exportcél", fg=nx.MUTED, bg=nx.PANEL)
        self.export_label.grid(row=0, column=6, padx=(8, 6))
        self.export_selector = ttk.Combobox(bar, width=15, state="readonly", textvariable=self.export_target,
                                            values=("Map-ECS", "Studio · MapEntry"))
        self.export_selector.grid(row=0, column=7, padx=(0, 6))
        self.export_button = ttk.Button(bar, text="Ellenőrzés és csomagolás…", width=-1, style="Primary.TButton", command=self.build)
        self.export_button.grid(row=0, column=8)
        self.header = bar

    def build_navigation(self):
        bar = tk.Frame(self.root, bg=nx.BG, padx=8, pady=5)
        bar.grid(row=1, column=0, sticky="ew")
        bar.columnconfigure(2, weight=1)
        self.library_button = ttk.Button(bar, text="Könyvtár", width=-1, style="Quiet.TButton", command=self.toggle_library)
        self.library_button.grid(row=0, column=0, padx=(0, 8))
        tabs = tk.Frame(bar, bg=nx.BG)
        tabs.grid(row=0, column=1, sticky="w")
        self.page_controls = []
        for index, (page, caption) in enumerate(self.pages):
            tab = tk.Frame(tabs, bg=nx.BG)
            tab.grid(row=0, column=index, padx=(0, 2))
            control = tk.Button(tab, text=caption, anchor="center", padx=9, pady=4,
                                font=(nx.FONT, 10), borderwidth=0, relief="flat", fg=nx.MUTED, bg=nx.BG,
                                highlightthickness=1, highlightbackground=nx.BG, highlightcolor=nx.ACCENT,
                                activebackground=nx.SELECT, activeforeground=nx.TITLE, cursor="hand2",
                                command=lambda p=page: self.tabs.select(p))
            control.pack(fill="x")
            line = tk.Frame(tab, bg=nx.BG, height=2)
            line.pack(fill="x")
            self.page_controls.append((control, line))
        self.undo_button = ttk.Button(bar, text="Visszavonás", width=-1, style="Quiet.TButton", command=lambda: self.history_step(-1))
        self.undo_button.grid(row=0, column=3, padx=(0, 3))
        self.redo_button = ttk.Button(bar, text="Újra", width=-1, style="Quiet.TButton", command=lambda: self.history_step(1))
        self.redo_button.grid(row=0, column=4, padx=(0, 6))
        self.issues_button = ttk.Button(bar, text="Hibalista…", width=-1, style="Quiet.TButton", command=self.check_errors)
        self.issues_button.grid(row=0, column=5, padx=(0, 4))
        tools = ttk.Menubutton(bar, text="Eszközök", width=-1, takefocus=True)
        menu = tk.Menu(tools, tearoff=False)
        self.edit_menu = menu
        tools.configure(menu=menu)
        menu.add_command(label="Visszavonás", accelerator="Ctrl+Z", command=lambda: self.history_step(-1))
        menu.add_command(label="Újra", accelerator="Ctrl+Y", command=lambda: self.history_step(1))
        menu.add_separator()
        menu.add_command(label="Hibalista…", accelerator="F7", command=self.check_errors)
        menu.add_command(label="Nyelvi fájlok…", command=self.open_locales)
        menu.add_command(label="Térképfájlok…", command=self.choose_maps)
        tools.grid(row=0, column=6)
        self.navbar = bar

    def shortcut(self, event, command):
        if event.widget.winfo_toplevel() == self.root:
            command()
            return "break"

    def update_navigation(self, _=None):
        selected = self.tabs.select()
        for (page, _), (control, line) in zip(self.pages, self.page_controls):
            current = selected == str(page)
            control.configure(fg=nx.TITLE if current else nx.MUTED, bg=nx.CARD if current else nx.BG,
                              highlightbackground=nx.CARD if current else nx.BG)
            line.configure(bg=nx.ACCENT if current else nx.BG)
        self.layout_library()

    def toggle_library(self):
        self.library_preferences[self.tabs.select()] = not bool(self.dock.winfo_manager())
        self.layout_library()

    def layout_library(self):
        page = self.tabs.select()
        scaled_width = self.root.winfo_width() / self.root.tk.call("tk", "scaling") * (96 / 72)
        show = self.library_preferences.get(page, page == str(self.flow_view) and scaled_width >= 990)
        self.dock.configure(width=230 if scaled_width >= 1180 else 204)
        if show:
            self.dock.grid()
        else:
            self.dock.grid_remove()
        self.library_button.state(["pressed"] if show else ["!pressed"])

    def resize_shell(self, event):
        if event.widget is not self.root:
            return
        scale = float(self.root.tk.call("tk", "scaling")) / (96 / 72)
        logical = event.width / scale
        for widget, visible in ((self.open_button, logical >= 1100), (self.export_label, logical >= 880),
                                (self.brand_title, logical >= 780), (self.issues_button, logical >= 690),
                                (self.undo_button, logical >= 950), (self.redo_button, logical >= 950)):
            if visible:
                widget.grid()
            else:
                widget.grid_remove()
        self.brand_title.configure(font=(nx.FONT, 16 if logical >= 950 else 13, "bold"))
        self.export_button.configure(text="Ellenőrzés és csomagolás…" if logical >= 950 else "Csomagolás…")
        self.layout_library()

    def build_details(self):
        panels = ttk.Panedwindow(self.editor, orient="horizontal")
        panels.pack(fill="both", expand=True)
        left = ttk.Labelframe(panels, text="Küldetések", padding=8)
        right = ttk.Frame(panels, padding=(12, 6))
        panels.add(left, weight=1)
        panels.add(right, weight=4)
        left.columnconfigure(0, weight=1)
        left.rowconfigure(0, weight=1)
        self.missions = tk.Listbox(left, exportselection=False, width=20, height=5)
        self.missions.grid(row=0, column=0, sticky="nsew")
        scroll = ttk.Scrollbar(left, command=self.missions.yview)
        scroll.grid(row=0, column=1, sticky="ns")
        self.missions.configure(yscrollcommand=scroll.set)
        self.missions.bind("<<ListboxSelect>>", self.list_selected)
        right.columnconfigure(0, weight=1)
        right.rowconfigure(4, weight=1)
        self.heading = ttk.Label(right, style="Heading.TLabel", anchor="w")
        self.heading.grid(row=0, column=0, sticky="ew")
        self.description = ttk.Label(right, style="Muted.TLabel", wraplength=500, anchor="w", justify="left")
        self.description.grid(row=1, column=0, sticky="ew", pady=(2, 8))
        properties = ttk.Frame(right)
        properties.grid(row=2, column=0, sticky="w", pady=(0, 12))
        self.detail_actions = []
        for label_, command in (("Név és leírás…", self.edit_text), ("Küldetésadó…", self.admission),
                                ("Zárójutalom…", self.reward)):
            btn = ttk.Button(properties, text=label_, width=-1, command=command, style="Quiet.TButton")
            btn.pack(side="left", padx=(0, 4))
            self.detail_actions.append(btn)
        actionbar = ttk.Frame(right)
        actionbar.grid(row=3, column=0, sticky="ew", pady=(0, 5))
        ttk.Label(actionbar, text="Lépések", style="Section.TLabel").pack(side="left")
        self.edit_button = ttk.Button(actionbar, text="Szerkesztés…", width=-1, command=self.edit_step)
        self.edit_button.pack(side="right")
        add = ttk.Button(actionbar, text="Új cél…", width=-1, command=self.add_step)
        add.pack(side="right", padx=(0, 4))
        self.detail_actions.append(add)
        table = ttk.Frame(right)
        table.grid(row=4, column=0, sticky="nsew")
        table.rowconfigure(0, weight=1)
        table.columnconfigure(0, weight=1)
        self.steps = ttk.Treeview(table, columns=("event", "target", "count"), height=4, selectmode="browse")
        for key, label_, width in (("#0", "Lépés", 170), ("event", "Esemény", 190),
                                   ("target", "Célpont", 135), ("count", "Darab", 65)):
            self.steps.heading(key, text=label_)
            self.steps.column(key, width=width, minwidth=width // 2, anchor="e" if key == "count" else "w")
        self.steps.grid(row=0, column=0, sticky="nsew")
        for orient, row, col, setter, view in (("vertical", 0, 1, "yscrollcommand", self.steps.yview),
                                               ("horizontal", 1, 0, "xscrollcommand", self.steps.xview)):
            scroll = ttk.Scrollbar(table, orient=orient, command=view)
            scroll.grid(row=row, column=col, sticky="ns" if col else "ew")
            self.steps.configure(**{setter: scroll.set})
        self.steps.bind("<Double-1>", lambda _: self.edit_step())
        self.steps.bind("<Return>", lambda _: self.edit_step())
        self.steps.bind("<<TreeviewSelect>>", lambda _: self.edit_button.state(
            ["!disabled"] if self.steps.selection() else ["disabled"]))
        right.bind("<Configure>", lambda e: self.description.configure(wraplength=max(140, e.width - 28)))

    def load(self, source, rules, imported=False, board=None, translations=None, draft_path=None):
        # A damaged local draft must leave the currently open work available.
        locales = source["presentation"]["locales"]
        if source["default_locale"] != "hu":
            locales["hu"] = {**locales[source["default_locale"]], **locales.get("hu", {})}
            source["default_locale"] = "hu"
        texts = locales["hu"]
        for graph in source["missions"]:
            binding = source["presentation"]["missions"][graph["mission"]]
            nodes = {n["id"]: n for n in graph["nodes"]}
            root = nodes[graph["root"]]
            for child in root.get("children", []):
                if child not in nodes:
                    raise ValueError("A tervezet hiányzó küldetéslépésre hivatkozik.")
            for key in (binding["title"], binding["summary"], *(o["title"] for o in binding["objectives"])):
                if key not in texts:
                    raise ValueError("A tervezetből hiányzik egy megjelenítendő szöveg.")
            if graph["mission"] in rules and len(rules[graph["mission"]]) != 2:
                raise ValueError("Érvénytelen küldetésadó a tervezetben.")
        versions = {g["mission"]: g["version"] for g in source["missions"]} if imported else {}
        version = source["version"] if imported else None
        verified_board = check_board(board if board is not None else empty_board(), source)
        for card in verified_board["cards"].values():
            if "flow" in card:
                validate(card["flow"])
        self.imported_translations = translations or {}
        self.source, self.rules, self.board = source, rules, verified_board
        self.path = draft_path or self.drafts / uuid4().hex / "tervezet.json"
        self.original_versions, self.original_package = versions, version
        self.campaign.reset()
        if source["missions"]:
            self.campaign.selected = source["missions"][0]["mission"]
            self.campaign.act = self.board["cards"].get(self.campaign.selected, {}).get("act", 0)
        self.flow_view.code = None
        self.refresh()
        self.tabs.select(self.flow_view)
        self.history = History(self.document())
        self.update_history_buttons()
        self.refresh_errors()

    def document(self):
        return {"source": self.source, "admissions": self.rules, "campaign": self.board}

    def update_history_buttons(self):
        for button_, enabled in ((self.undo_button, self.history and self.history.can_undo),
                                 (self.redo_button, self.history and self.history.can_redo)):
            button_.config(state="normal" if enabled else "disabled")
        self.edit_menu.entryconfigure(0, state=self.undo_button.cget("state"))
        self.edit_menu.entryconfigure(1, state=self.redo_button.cget("state"))

    def history_key(self, event, direction):
        if event.widget.winfo_class() not in ("Text", "Entry", "TEntry", "TSpinbox", "TCombobox", "Spinbox"):
            self.history_step(direction)
            return "break"

    def history_step(self, direction):
        self.flow_view.cancel()
        self.flow_view.dragger.cancel()
        self.campaign.cancel_gesture()
        state = self.history.step(direction) if self.history else None
        if state is None:
            return
        current = self.current()
        code = current["mission"] if current else None
        self.source, self.rules, self.board = state["source"], state["admissions"], state["campaign"]
        self.campaign.act = min(self.campaign.act, len(self.board["acts"]) - 1)
        self.campaign.edge = None
        self.campaign.selected = code if code in self.board["cards"] else next(iter(self.board["cards"]), None)
        self.flow_view.code = None
        index = next((i for i, g in enumerate(self.source["missions"]) if g["mission"] == code), 0)
        self.refresh(index)
        self.save_layout()

    def quick_mission(self):
        settings = MissionWizard(self.root, lambda parent, event, current:
                                 TargetPicker(parent, event, current, wildcard=False).result, self).result
        if not settings:
            return
        try:
            settings["act"] = self.campaign.act
            self.source, self.board, self.rules, code = create_from_template(self.source, self.board, self.rules, settings)
            graph = next(g for g in self.source["missions"] if g["mission"] == code)
            self.campaign.selected = code
            self.changed(graph)
            self.open_details(code)
        except (ValueError, KeyError, TypeError) as error:
            messagebox.showerror("Küldetésvarázsló", str(error), parent=self.root)

    def pick_module_target(self, parent, event, current):
        return TargetPicker(parent, event, current, wildcard=False).result

    def choose_maps(self, parent=None):
        path = filedialog.askdirectory(parent=parent or self.root, title="A szerver data/map mappája",
                                       initialdir=str(self.map_root) if self.map_root else None)
        if not path:
            return False
        try:
            from map_catalog import MapCatalog
            catalog = MapCatalog(path)
            save_draft(self.map_settings, {"map_root": str(catalog.root)})
            self.map_root = catalog.root
            self.status.set(f"Térképfájlok: {catalog.root} · {len(catalog.names)} térkép")
            return True
        except (OSError, ValueError) as error:
            messagebox.showerror("Térképfájlok", str(error), parent=parent or self.root)
            return False

    def refresh_errors(self, issues=None):
        if self.error_window is None or not self.error_window.winfo_exists():
            return
        self.error_issues = diagnostics(self.source, self.board, self.rules) if issues is None else issues
        self.error_list.delete(*self.error_list.get_children())
        for i, issue in enumerate(self.error_issues):
            graph = next((g for g in self.source["missions"] if g["mission"] == issue.mission), None)
            name = self.presentation(graph)[1][self.presentation(graph)[0]["title"]] if graph else "Csomag"
            flow = self.board["cards"].get(issue.mission, {}).get("flow", {})
            n = flow.get("nodes", {}).get(issue.node)
            self.error_list.insert("", "end", iid=str(i), values=(name, title(n) if n else "", issue.message))
        self.error_status.config(text=f"{len(self.error_issues)} hiba · Kattints egy sorra a javítandó lépéshez."
                                 if self.error_issues else "A szerkesztő nem talált hibát. A csomagolás a C++ fordítóval is ellenőriz.")

    def show_errors(self, issues=None):
        if self.error_window is None or not self.error_window.winfo_exists():
            self.error_window = tk.Toplevel(self.root)
            self.error_window.title("Küldetések hibalistája")
            self.error_window.geometry(f"{min(950, self.root.winfo_screenwidth()-60)}x330")
            self.error_window.transient(self.root)
            self.error_window.bind("<Escape>", lambda _: self.error_window.destroy())
            self.error_status = ttk.Label(self.error_window, padding=8, wraplength=900)
            self.error_status.pack(fill="x")
            table = ttk.Frame(self.error_window, padding=(8, 0, 8, 8))
            table.pack(fill="both", expand=True)
            table.rowconfigure(0, weight=1)
            table.columnconfigure(0, weight=1)
            self.error_list = ttk.Treeview(table, columns=("mission", "node", "message"), show="headings")
            for key, caption, width in (("mission", "Küldetés", 210), ("node", "Lépés", 170), ("message", "Hiba", 530)):
                self.error_list.heading(key, text=caption)
                self.error_list.column(key, width=width)
            bar = ttk.Scrollbar(table, command=self.error_list.yview)
            bar.grid(row=0, column=1, sticky="ns")
            hbar = ttk.Scrollbar(table, orient="horizontal", command=self.error_list.xview)
            hbar.grid(row=1, column=0, sticky="ew")
            self.error_list.configure(yscrollcommand=bar.set, xscrollcommand=hbar.set)
            self.error_list.grid(row=0, column=0, sticky="nsew")
            self.error_list.bind("<Return>", self.focus_issue)
            self.error_list.bind("<<TreeviewSelect>>", self.focus_issue)
        self.refresh_errors(issues)
        self.error_window.deiconify()
        self.error_window.lift()

    def focus_issue(self, _=None):
        selected = self.error_list.selection()
        if not selected:
            return
        issue = self.error_issues[int(selected[0])]
        if issue.mission in self.board["cards"]:
            self.open_details(issue.mission)
            self.flow_view.focus_node(issue.node)

    def check_errors(self):
        self.show_errors()

    def flow_example(self):
        source, board = new_package(), empty_board("A határvidék")
        board["acts"][0]["name"] = "A határvidék"
        g = new_mission(source, "A határőr próbája", "Vadászd le az alfa farkasokat, vagy vigyél hírt az őrnek.")
        place_missing(board, source)
        board["cards"][g["mission"]]["flow"] = example_flow()
        self.load(source, {g["mission"]: [20355, 1]}, board=board)
        self.status.set("A kimeneti pontot húzd egy bemenetre. Dupla kattintással szerkesztheted a lépést.")

    def example(self):
        source, board = crown_example()
        self.load(source, {}, board=board)
        self.tabs.select(self.campaign)
        self.status.set("Mintaterv · A játékbeli csomagoláshoz add meg a küldetésadókat és a teljesítési célokat.")

    def select_mission(self, code):
        index = next(i for i,g in enumerate(self.source["missions"]) if g["mission"] == code)
        self.missions.selection_clear(0, "end")
        self.missions.selection_set(index)
        self.missions.see(index)
        self.show_mission()

    def open_details(self, code):
        self.select_mission(code)
        self.campaign.selected = code
        self.campaign.act = self.board["cards"][code]["act"]
        self.campaign.refresh()
        self.flow_view.refresh()
        self.tabs.select(self.flow_view)

    def edit_flow_task(self, values):
        return ObjectiveDialog(self.root, values).result

    def remove_card(self, code):
        candidate = deepcopy(self.source)
        affected = remove_mission(candidate, code)
        self.source = candidate
        self.rules.pop(code, None)
        self.board["cards"].pop(code)
        if self.original_package is not None:
            self.source["version"] = self.original_package + 1
        for graph in self.source["missions"]:
            key = graph["mission"]
            if key in affected and key in self.original_versions:
                graph["version"] = self.original_versions[key] + 1
        self.campaign.selected = next(iter(self.campaign.shown()), None)
        self.campaign.edge = None
        self.refresh()
        self.save_layout()

    def list_selected(self, _):
        self.show_mission()
        graph = self.current()
        if graph and self.tabs.select() == str(self.editor):
            code = graph["mission"]
            self.campaign.act = self.board["cards"][code]["act"]
            self.campaign.selected = code
            self.campaign.edge = None
            self.campaign.refresh()
            self.flow_view.refresh()

    def blank(self):
        self.load(new_package(), {})
        self.status.set("Új tervezet. Adj hozzá egy küldetést.")

    def get_compiler(self):
        if not self.compiler:
            self.compiler = filedialog.askopenfilename(title="A C++ MissionCompiler kiválasztása",
                                                      filetypes=[("MissionCompiler", "MissionCompiler*")])
        return self.compiler

    def open_source(self):
        name = filedialog.askopenfilename(initialdir=self.drafts, title="Küldetéscsomag forrása",
                                          filetypes=[("Küldetésforrás", "*.json")])
        if not name:
            return
        try:
            path = Path(name).resolve()
            document = read_json(path)
            own = isinstance(document, dict) and document.get("mission_studio") == 1
            source = check_source(document["source"] if own else document)
            rules = dict(document["admissions"]) if own else {}
            # Drafts can be incomplete. Imported packages must pass the same
            # structural validation as the server before becoming editable.
            if not own:
                has_dungeon = any(n.get("objective", {}).get("event") == "dungeon_completed"
                                  for graph in source["missions"] for n in graph["nodes"])
                use_ecs = has_dungeon and self.export_target.get() == "Map-ECS" and self.ecs_compiler.is_file()
                compiler = self.ecs_compiler if use_ecs else self.get_compiler()
                if not compiler:
                    return
                with tempfile.TemporaryDirectory() as temp:
                    compile_source(compiler, source, Path(temp))
                config = path.with_name("typed_mission_runtime.json")
                if config.is_file():
                    for row in read_json(config)["missions"]:
                        if any(g["mission"] == row["code"] and g["version"] == row["version"] for g in source["missions"]):
                            rules[row["code"]] = [row["npc_race"], row["min_level"]]
            board = document.get("campaign") if own else None
            stale_layout = False
            sidecar = path.with_name("kampanyterv.json")
            if not own and sidecar.is_file():
                layout = read_json(sidecar)
                if layout["package"] == source["package"] and layout["version"] == source["version"]:
                    candidate = layout["campaign"]
                    if layout.get("source_digest") == source_digest(source) or not any(
                            "flow" in c for c in candidate["cards"].values()):
                        board = candidate
                    else:
                        stale_layout = True
            translations = read_tables(path.parent / "locale", source["package"])
            self.load(source, rules, True, board, translations, path if own else None)
            self.status.set("A forrás megváltozott. A gráf az aktuális natív forrásból épült fel."
                            if stale_layout else "Megnyitva · " + str(path))
        except (ValueError, OSError, KeyError, TypeError, subprocess.SubprocessError) as error:
            messagebox.showerror("A forrás megnyitása sikertelen", str(error), parent=self.root)

    def refresh(self, index=0):
        self.mission_count.set(f"{len(self.source['missions'])} küldetés")
        self.missions.delete(0, "end")
        for graph in self.source["missions"]:
            binding, texts = self.presentation(graph)
            self.missions.insert("end", texts.get(binding["title"], graph["mission"]))
        if self.source["missions"]:
            self.missions.selection_set(index)
            self.missions.see(index)
        self.show_mission()
        self.campaign.refresh()
        self.flow_view.refresh()

    def current(self):
        selected = self.missions.curselection()
        return self.source["missions"][selected[0]] if selected else None

    def presentation(self, graph):
        presentation = self.source["presentation"]
        return presentation["missions"][graph["mission"]], presentation["locales"][self.source["default_locale"]]

    def show_mission(self):
        self.steps.delete(*self.steps.get_children())
        graph = self.current()
        for control in self.detail_actions:
            control.state(["!disabled"] if graph else ["disabled"])
        self.edit_button.state(["disabled"])
        if not graph:
            self.heading.config(text="Nincs kiválasztott küldetés")
            self.description.config(text="Az Új küldetés gombbal készíthetsz küldetést.")
            return
        binding, texts = self.presentation(graph)
        self.heading.config(text=texts[binding["title"]])
        npc, level = self.rules.get(graph["mission"], (None, 1))
        giver = display(f"npc.{npc}") if npc else "nincs megadva"
        self.description.config(text=texts[binding["summary"]] + f"\nKüldetésadó: {giver} · Szint: {level}")
        flow = self.board["cards"].get(graph["mission"], {}).get("flow")
        if flow:
            for key, n in flow["nodes"].items():
                self.steps.insert("", "end", iid=key, text=title(n),
                                  values=(details(n, flow).replace("\n", " · "), "", ""))
            return
        labels = {b["node"]: texts[b["title"]] for b in binding["objectives"]}
        nodes = {n["id"]: n for n in graph["nodes"]}
        root = nodes[graph["root"]]
        order = root.get("children", []) if root["kind"] == "sequence" else []
        for key in dict.fromkeys([*order, *nodes]):
            n = nodes[key]
            if key == graph["root"] and order:
                continue
            obj = n.get("objective", {})
            event = obj.get("event", "")
            self.steps.insert("", "end", iid=key, text=labels.get(key, native_title(n["kind"])),
                              values=(EVENTS.get(event, (event, ""))[0], display(obj.get("subject", "")), obj.get("goal", "")))

    def changed(self, graph, affected=None):
        if self.original_package is not None:
            self.source["version"] = self.original_package + 1
        for changed_graph in affected or [graph]:
            if changed_graph["mission"] in self.original_versions:
                changed_graph["version"] = self.original_versions[changed_graph["mission"]] + 1
        index = self.source["missions"].index(graph)
        self.refresh(index)
        self.save_layout()

    def save_layout(self):
        if self.history:
            self.history.record(self.document())
        self.update_history_buttons()
        self.refresh_errors()
        try:
            self.save()
        except (ValueError, OSError, KeyError, TypeError) as error:
            self.status.set("A helyi mentés sikertelen.")
            messagebox.showerror("Tervezet mentése",str(error),parent=self.root)
            return
        self.status.set(f"Tervezet mentve · {self.path}")

    def save(self):
        save_draft(self.path, {"mission_studio": 1, "source": self.source, "admissions": self.rules, "campaign": self.board})

        folder = self.path.parent / "locale"
        translations = {**self.imported_translations, **read_tables(folder, self.source["package"])}
        _, tables = localize(self.source, self.board, translations)
        write_tables(folder, self.source["package"], tables, preserve_unused=True)

    def open_locales(self):
        try:
            self.save()
            os.startfile(self.path.parent / "locale")
        except (ValueError, OSError, KeyError, TypeError) as error:
            messagebox.showerror("Nyelvi fájlok", str(error), parent=self.root)

    def admission(self):
        graph = self.current()
        if not graph:
            return
        npc, level = self.rules.get(graph["mission"], (None, 1))
        target = TargetPicker(self.root, "npc_interacted", f"npc.{npc}" if npc else "", wildcard=False).result
        if not target:
            return
        race = int(target.removeprefix("npc."))
        minimum = simpledialog.askinteger("Küldetésadó", "Szükséges karakterszint", initialvalue=level,
                                          minvalue=0, maxvalue=255, parent=self.root)
        if minimum is not None:
            self.rules[graph["mission"]] = [race, minimum]
            self.changed(graph)

    def add_mission(self):
        name = simpledialog.askstring("Új küldetés", "A játékosnak megjelenő név", parent=self.root)
        if not name or not name.strip():
            return
        summary = simpledialog.askstring("Új küldetés", "Leírás a missziónaplóhoz", parent=self.root)
        if summary and summary.strip():
            graph = new_mission(self.source, name.strip(), summary.strip())
            self.campaign.selected = graph["mission"]
            self.changed(graph)

    def edit_text(self):
        graph = self.current()
        if not graph:
            return
        b, texts = self.presentation(graph)
        title = simpledialog.askstring("Név és leírás", "Név", initialvalue=texts[b["title"]], parent=self.root)
        if not title or not title.strip():
            return
        info = simpledialog.askstring("Név és leírás", "Leírás", initialvalue=texts[b["summary"]], parent=self.root)
        if info and info.strip() and (title.strip(), info.strip()) != (texts[b["title"]], texts[b["summary"]]):
            edit_translation(self.source, b, "title", title.strip())
            edit_translation(self.source, b, "summary", info.strip())
            self.changed(graph)

    def add_step(self):
        graph = self.current()
        if not graph:
            return
        if "flow" in self.board["cards"][graph["mission"]]:
            self.open_details(graph["mission"])
            self.flow_view.add("task")
            return
        result = ObjectiveDialog(self.root, ("", "mob_killed", "", 1)).result
        if result:
            try:
                add_objective(self.source, graph, *result)
                self.changed(graph)
            except ValueError as error:
                messagebox.showerror("Új cél", str(error), parent=self.root)

    def edit_step(self):
        graph = self.current()
        selected = self.steps.selection()
        if not graph or not selected:
            return
        if "flow" in self.board["cards"][graph["mission"]]:
            self.open_details(graph["mission"])
            self.flow_view.selected = selected[0]
            self.flow_view.draw()
            self.flow_view.panels()
            self.flow_view.edit(selected[0])
            return
        node = next(n for n in graph["nodes"] if n["id"] == selected[0])
        obj = node.get("objective", {})
        binding, texts = self.presentation(graph)
        label = next((b for b in binding["objectives"] if b["node"] == node["id"]), None)
        if not label or obj.get("event") not in EVENTS:
            messagebox.showinfo("Küldetéscél", "Ez a lépéstípus a szerkesztőben csak megtekinthető.", parent=self.root)
            return
        current = (texts[label["title"]], obj["event"], obj["subject"], obj["goal"], obj.get("distinct", False))
        result = ObjectiveDialog(self.root, current).result
        if result and result != current:
            edit_translation(self.source, label, "title", result[0])
            obj["event"], obj["subject"], obj["goal"], obj["distinct"] = result[1:]
            self.changed(graph)

    def reward(self):
        graph = self.current()
        if not graph:
            return
        if "flow" in self.board["cards"][graph["mission"]]:
            self.open_details(graph["mission"])
            self.flow_view.add("reward")
            return
        try:
            _, bundle = completion_reward(graph)
            values = []
            for key, label in (("experience", "Tapasztalati pont"), ("gold", "Yang")):
                value = simpledialog.askstring("Zárójutalom", label, parent=self.root,
                                               initialvalue=str((bundle or {}).get(key, 0)))
                if value is None:
                    return
                if not value.isascii() or not value.isdecimal():
                    raise ValueError("Egész darabszámot adj meg.")
                values.append(int(value))
            set_completion_reward(self.source, graph, *values)
            self.changed(graph)
        except ValueError as error:
            messagebox.showerror("Zárójutalom", str(error), parent=self.root)

    def build(self):
        issues = diagnostics(self.source, self.board, self.rules)
        if issues:
            self.show_errors(issues)
            return
        map_ecs = self.export_target.get() == "Map-ECS"
        compiler = self.ecs_compiler if map_ecs and self.ecs_compiler.is_file() else self.get_compiler()
        if not compiler:
            return
        try:
            from map_catalog import MapCatalog
            from quest_dungeons import runtime_binding
            needs_maps = any("flow" in card and runtime_binding(card["flow"]) for card in self.board["cards"].values())
            if needs_maps and not self.map_root:
                raise ValueError("Válaszd ki a szerver térképmappáját az Eszközök menü Térképfájlok pontjában.")
            maps = MapCatalog(self.map_root) if needs_maps else None
            self.save()
            folder = self.path.parent / ("map-ecs-csomagok" if map_ecs else "csomagok")
            output = build_draft(compiler, self.source, self.rules, folder, self.board,
                                 self.path.parent / "locale", maps=maps, map_ecs=map_ecs)
            self.status.set(f"Ellenőrzött helyi csomag · {output}")
            dialog = tk.Toplevel(self.root)
            dialog.title("Elkészült a csomag · " + self.export_target.get())
            dialog.transient(self.root)
            dialog.bind("<Escape>", lambda _: dialog.destroy())
            frame = ttk.Frame(dialog, padding=14)
            frame.pack(fill="both", expand=True)
            ttk.Label(frame, text="Küldetéscsomag és nyelvi fájlok", style="Section.TLabel").pack(anchor="w")
            ttk.Label(frame, text=str(output), wraplength=520).pack(anchor="w", pady=(4, 12))
            ttk.Button(frame, text="Csomagmappa megnyitása", command=lambda: os.startfile(output)).pack(fill="x")
            def export():
                project = filedialog.askdirectory(title="Az Auriga Unity-projekt kiválasztása", parent=dialog)
                if project:
                    try:
                        folder = export_unity_locales(output, Path(project), package)
                        self.status.set(f"Unity nyelvi fájlok mentve · {folder}")
                        dialog.destroy()
                    except (OSError, ValueError, KeyError, TypeError) as error:
                        messagebox.showerror("Unity nyelvi fájlok", str(error), parent=dialog)
            package = self.source["package"]
            ttk.Button(frame, text="Nyelvi fájlok exportálása Unitybe…", command=export).pack(fill="x", pady=4)
            ttk.Button(frame, text="Bezárás", command=dialog.destroy).pack(anchor="e")
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            self.show_errors(compiler_diagnostics(str(error), self.source, self.board))


if __name__ == "__main__":
    window = tk.Tk()
    Studio(window, Path(os.environ.get("LOCALAPPDATA", Path.home())) / "Auriga" / "MissionStudio" / "Tervezetek")
    window.mainloop()
