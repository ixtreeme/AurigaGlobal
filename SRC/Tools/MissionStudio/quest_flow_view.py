"""Tk canvas editor for the steps and branches of a single Mission Studio quest."""

import tkinter as tk
from copy import deepcopy
from tkinter import messagebox, simpledialog, ttk

from authoring import arrange, copy_fragment, paste_fragment
from asset_shelf import STEPS, AssetShelf, PointerDrag
from campaign_view import ScrollPane, button
from nexoria_theme import ACCENT, BG, BORDER, CARD, Dialog, DANGER, FIELD, FONT, MUTED, PANEL, SELECT, SUCCESS, TEXT, TITLE, TOOLBAR, WARNING
from mission_source import EVENTS
from quest_preview import FlowPreview
from module_view import ModuleLibrary, ModuleParameters
from quest_modules import unpack
from quest_assets import (
    Asset,
    ITEM_ROLES,
    apply_drop,
    change_stack,
    drop_action,
    reorder_answer,
    reward_subject,
    parallel_asset,
)
from quest_flow import (
    CONDITION_MODES,
    TYPES,
    condition_result,
    condition_tasks,
    duration_parts,
    answer_ids,
    add_parallel_branch,
    connect,
    drop_node,
    edit_answers,
    import_flow,
    group_parallel,
    materialize,
    ports,
    set_parallel_branch_count,
    title as flow_title,
    validate,
)
from target_names import display, folded

GRID = "#152b42"
GOLD = ACCENT
COLORS = {
    "start": "#6ece95",
    "dialogue": "#7cc3ea",
    "text": "#a5ceda",
    "task": "#c2a0e6",
    "condition": "#edbb72",
    "parallel": "#72c9ed",
    "join": "#72c9ed",
    "reward": "#84cfac",
    "timer": "#dfaa85",
    "module": "#78d5ca",
    "state": "#d9c787",
    "deadline": "#e99478", "deadline_end":"#e99478", "fail":"#ef9191", "dungeon_entry":"#78d5ca",
    "end": "#79d1c2",
    "native": "#aebbc5",
}
SYMBOL = {
    "start": "▶",
    "dialogue": "◇",
    "text": "▤",
    "task": "◆",
    "condition": "⑂",
    "parallel": "⑃",
    "join": "⋈",
    "reward": "✦",
    "timer": "◷",
    "module": "▣",
    "state": "⚑",
    "deadline":"◷", "deadline_end":"⋈", "fail":"×", "dungeon_entry":"↪",
    "end": "⚑",
    "native": "▣",
}
REWARD_FIELDS = {"experience": "Tapasztalati pont", "gold": "Kiosztott Yang", "gold_cost": "Leadandó Yang",
                 "account_coins": "Fiókpénztárca (DC)", "levels": "Közvetlen szintemelés"}
EDITABLE = (*STEPS, "module", "deadline")
W = 174


def label(parent, value, size=10, color=TEXT, **opts):
    return tk.Label(
        parent,
        text=value,
        fg=color,
        bg=parent["bg"],
        font=(FONT, size),
        anchor="w",
        justify="left",
        **opts,
    )


def clear(parent):
    for child in parent.winfo_children():
        child.destroy()


def outlet(p):
    if p.startswith("branch."):
        return "Ág " + p[7:]
    return {"next": "Tovább", "yes": "Igen", "no": "Nem", "body":"Feladatok", "timeout":"Lejárt"}.get(p, p)


def whole_number(text, label, maximum):
    if not text.isascii() or not text.isdecimal() or len(text) > 19 or int(text) > maximum:
        raise ValueError(f"{label} · 0 és {maximum} közötti egész számot adj meg.")
    return int(text)


NATIVE_TYPES = {
    "objective": "Feladat", "condition": "Feltétel", "branch": "Elágazás",
    "sequence": "Lépéssor", "parallel": "Párhuzamos feladatok", "timer": "Várakozás",
    "reward": "Jutalom", "sub_mission": "Alküldetés", "success": "Sikeres lezárás",
    "failure": "Sikertelen lezárás", "recovery": "Helyreállítás",
}


def native_title(kind):
    return NATIVE_TYPES.get(kind, kind)


def title(node):
    name = flow_title(node)
    if node["kind"] == "native" and name == node["original"]["kind"]:
        return native_title(name)
    return name


def details(n, flow):
    kind = n["kind"]
    if kind == "task":
        count = f"{n['goal']} különböző típus" if n.get("distinct") else f"× {n['goal']}"
        return f"{EVENTS[n['event']][0]}\n{display(n['subject'])} {count}"
    if kind == "dialogue":
        return f"{n['speaker']} · {len(n['answers'])} válasz"
    if kind == "text":
        return n["speaker"] + " · " + n["line"]
    if kind == "reward":
        b = n["bundle"]
        lines = [f"{caption} · {b[key]:,}".replace(",", " ") for key, caption in REWARD_FIELDS.items() if b.get(key)]
        for role, caption in ITEM_ROLES.items():
            lines.extend(f"{caption} · {display(reward_subject(r))} × {r['count']}" for r in b.get(role, []))
        return "\n".join(lines) or "Üres jutalom"
    if kind == "condition":
        mode = n.get("mode", "all_of")
        names = [title(flow["nodes"][k]) if k in flow["nodes"] else "Hiányzó feladat" for k in condition_tasks(n)]
        suffix = f" ({n['required']})" if mode in ("at_least_n", "exactly_n") else ""
        return CONDITION_MODES[mode] + suffix + "\n" + (", ".join(names) or "Válassz feladatot")
    if kind == "timer":
        return " ".join(f"{v} {u}" for v, u in zip(duration_parts(n["duration"]), ("óra", "perc", "mp", "ms")) if v)
    if kind == "module":
        limit=n.get("timeout_ms",0)
        return f"{n['definition']['name']} · v{n['definition']['version']}\n"+(f"Időkeret: {limit//1000} mp" if limit else f"{len(n['definition']['parameters'])} paraméter · saját példány")
    if kind == "deadline":
        return f"{n['duration']//1000} mp a belső lépésekre"
    if kind in ("deadline_end","fail","dungeon_entry"):
        return TYPES[kind]
    if kind == "state":
        return "Karakteren tartós · " + n.get("flag", "") if n.get("scope") == "character" else "Teljesült jelző · ebben a küldetésfutásban"
    if kind == "parallel":
        return f"{len(n['branches'])} ág egyszerre\nFolytatás: mindegyik teljesült"
    if kind == "join":
        return "Várakozás minden ágra\nAz aktuális küldetésfutásban"
    if kind == "native":
        return native_title(n["original"]["kind"])
    return "Küldetés felvétele" if kind == "start" else "Küldetés teljesítve"


class NodeDialog(Dialog):
    accept_text = "Mentés"

    def __init__(self, view, key):
        self.view, self.key = view, key
        self.n = deepcopy(view.flow["nodes"][key])
        self.fields = {}
        super().__init__(view, TYPES[self.n["kind"]] + " szerkesztése")

    def field(self, frame, name, caption, value, lines=0):
        ttk.Label(frame, text=caption).pack(anchor="w", pady=(6, 2))
        if lines:
            widget = tk.Text(frame, width=55, height=lines, wrap="word", font=(FONT, 10))
            widget.insert("1.0", value)
            self.fields[name] = lambda: widget.get("1.0", "end-1c").strip()
        else:
            widget = ttk.Entry(frame, width=55)
            widget.insert(0, str(value))
            self.fields[name] = lambda: widget.get().strip()
        widget.pack(fill="x")
        return widget

    def body(self, frame):
        n = self.n
        first = self.field(frame, "name", "Csomópont neve", title(n))
        if n["kind"] in ("text", "dialogue"):
            self.field(frame, "speaker", "Beszélő", n["speaker"])
            self.field(frame, "line", "Szöveg", n["line"], 3)
        if n["kind"] == "dialogue":
            self.field(
                frame, "answers", "Válaszok sorrendben (soronként egy, A–H)", "\n".join(n["answers"]), 5
            )
        elif n["kind"] == "text":
            self.field(frame, "continue_text", "Továbblépés gombfelirata", n.get("continue_text", "Tovább"))
        elif n["kind"] == "condition":
            self.tasks = [k for k, v in self.view.flow["nodes"].items() if v["kind"] in ("task", "state", "module", "deadline_end")]
            ttk.Label(frame, text="Vizsgált feladatok · kattintással jelölhetők").pack(anchor="w", pady=(6, 2))
            box = ttk.Frame(frame)
            box.pack(fill="x")
            self.task_list = tk.Listbox(box, selectmode="multiple", exportselection=False, height=6)
            bar = ttk.Scrollbar(box, command=self.task_list.yview)
            self.task_list.configure(yscrollcommand=bar.set)
            bar.pack(side="right", fill="y")
            self.task_list.pack(fill="x", expand=True)
            for index, key in enumerate(self.tasks):
                task = self.view.flow["nodes"][key]
                self.task_list.insert("end", f"{title(task)} · {TYPES[task['kind']]}")
                if key in condition_tasks(n):
                    self.task_list.selection_set(index)
            ttk.Label(frame, text="Az Igen ág feltétele").pack(anchor="w", pady=(6, 2))
            self.mode = ttk.Combobox(frame, values=list(CONDITION_MODES.values()), state="readonly")
            self.mode.pack(fill="x")
            self.mode.current(list(CONDITION_MODES).index(n.get("mode", "all_of")))
            threshold = self.field(frame, "required", "Szükséges feladatok száma", n.get("required", 1))
            def update_threshold(_=None):
                mode = list(CONDITION_MODES)[self.mode.current()]
                threshold.configure(state="normal" if mode in ("at_least_n", "exactly_n") else "disabled")
            self.mode.bind("<<ComboboxSelected>>", update_threshold)
            update_threshold()
        elif n["kind"] == "state":
            ttk.Label(frame, text="Hatókör").pack(anchor="w", pady=6)
            self.scope = ttk.Combobox(frame, values=["Aktuális küldetésfutás", "Tartós karakterjelző"], state="readonly")
            self.scope.pack(fill="x")
            self.scope.current(int(n.get("scope") == "character"))
            self.field(frame, "flag", "Tartós jelző neve (csak karakterhatókörnél)", n.get("flag", "story.service_unlocked"))
            ttk.Label(frame, text="A lépés teljesültre állítja a jelzőt. Futásjelző ismétléskor újra üres; a karakterjelző megmarad.",
                      wraplength=440).pack(anchor="w", pady=8)
        elif n["kind"] in ("timer","deadline"):
            row = ttk.Frame(frame)
            row.pack(fill="x", pady=5)
            for key, caption, value in zip(("hours", "minutes", "seconds", "ms"),
                                           ("Óra", "Perc", "Másodperc", "Ezredmásodperc"),
                                           duration_parts(n["duration"])):
                group = ttk.Frame(row)
                group.pack(side="left", padx=3)
                self.field(group, key, caption, value).configure(width=12)
        elif n["kind"] == "reward":
            for key, caption in REWARD_FIELDS.items():
                self.field(frame, key, caption, n["bundle"].get(key, 0))
        elif n["kind"] == "parallel":
            self.field(frame, "branch_count", "Párhuzamos ágak száma (2–16)", len(n["branches"]))
            ttk.Label(frame, text="Minden ág egyszerre aktív. A folytatás minden ág teljesítésére vár.",
                      wraplength=440).pack(anchor="w", pady=8)
        return first

    def validate(self):
        try:
            data = {k: get() for k, get in self.fields.items()}
            if not data["name"]:
                raise ValueError("Adj nevet a csomópontnak.")
            n = deepcopy(self.n)
            wires = dict(self.view.flow["wires"].get(self.key, {}))
            n["name"] = data["name"]
            if n["kind"] in ("text", "dialogue"):
                if n["speaker"] != data["speaker"]:
                    n.pop("speaker_target", None)
                    n.pop("portrait", None)
                n.update(speaker=data["speaker"], line=data["line"])
            if n["kind"] == "dialogue":
                edit_answers(n, data["answers"].splitlines())
                destinations = dict(zip(ports(n), answer_ids(n)))
                previous = dict(zip(ports(self.n), answer_ids(self.n)))
                by_answer = {previous[p]: target for p, target in wires.items()}
                if by_answer.keys() - set(destinations.values()):
                    raise ValueError("A törlendő válasz vezetékét előbb bontsd a gráfon.")
                wires = {p: by_answer[i] for p, i in destinations.items() if i in by_answer}
            elif n["kind"] == "text":
                n["continue_text"] = data["continue_text"]
            elif n["kind"] == "state":
                n["scope"] = "character" if self.scope.current() else "run"
                if n["scope"] == "character":
                    n["flag"] = data["flag"]
                else:
                    n.pop("flag", None)
            elif n["kind"] in ("timer","deadline"):
                h = whole_number(data["hours"], "Óra", (2**63 - 1) // 3_600_000)
                m = whole_number(data["minutes"], "Perc", 59)
                sec = whole_number(data["seconds"], "Másodperc", 59)
                ms = whole_number(data["ms"], "Ezredmásodperc", 999)
                n["duration"] = ((h * 60 + m) * 60 + sec) * 1000 + ms
            elif n["kind"] == "condition":
                n["tasks"] = [self.tasks[i] for i in self.task_list.curselection()]
                n["mode"] = list(CONDITION_MODES)[self.mode.current()]
                n.pop("test", None)
                if n["mode"] in ("at_least_n", "exactly_n"):
                    n["required"] = whole_number(data["required"], "Szükséges feladatok száma", len(n["tasks"]))
                else:
                    n.pop("required", None)
            elif n["kind"] == "reward":
                for key, caption in REWARD_FIELDS.items():
                    limit = 254 if key == "levels" else 2**63 - 1
                    value = whole_number(data[key], caption, limit)
                    if value or key in n["bundle"]:
                        n["bundle"][key] = value
            candidate = {**self.view.flow, "nodes": {**self.view.flow["nodes"], self.key: n}}
            candidate["wires"] = {**candidate["wires"], self.key: wires}
            if n["kind"] == "parallel":
                set_parallel_branch_count(candidate, self.key, whole_number(data["branch_count"], "Ágak száma", 16))
            validate(candidate)
            self.result = n, wires
            return True
        except (ValueError, KeyError) as error:
            messagebox.showerror("Csomópont", str(error), parent=self)
            return False


class AnswerDialog(Dialog):
    accept_text = "Mentés"

    def __init__(self, view, key, port):
        self.view, self.key, self.port = view, key, port
        super().__init__(view, "Válasz beállításai")

    def body(self, frame):
        flow = self.view.flow
        node = flow["nodes"][self.key]
        self.index = ports(node).index(self.port)
        ttk.Label(frame, text="A játékosnak megjelenő válasz").pack(anchor="w")
        self.answer = tk.StringVar(value=node["answers"][self.index])
        first = ttk.Entry(frame, textvariable=self.answer, width=58)
        first.pack(fill="x", pady=4)
        ttk.Label(frame, text="A válasz után következő lépés").pack(anchor="w")
        self.targets = [None] + [k for k in flow["nodes"] if k not in ("start", self.key)]
        names = ["Nincs bekötve"] + [f"{title(flow['nodes'][k])} · {TYPES[flow['nodes'][k]['kind']]}"
                                    for k in self.targets[1:]]
        self.target = ttk.Combobox(frame, values=names, state="readonly")
        self.target.pack(fill="x", pady=4)
        self.target.current(self.targets.index(flow["wires"].get(self.key, {}).get(self.port)))
        return first

    def validate(self):
        text = self.answer.get().strip()
        if not text or len(text.encode("utf-8")) > 4096:
            messagebox.showerror("Válasz", "A válasz 1–4096 UTF-8 bájt lehet.", parent=self)
            return False
        candidate = deepcopy(self.view.flow)
        target = self.targets[self.target.current()]
        try:
            if target:
                connect(candidate, self.key, self.port, target)
            else:
                candidate["wires"].setdefault(self.key, {}).pop(self.port, None)
            candidate["nodes"][self.key]["answers"][self.index] = text
            validate(candidate)
        except ValueError as error:
            messagebox.showerror("Válasz", str(error), parent=self)
            return False
        self.result = candidate
        return True


class QuestFlowView(tk.Frame):
    def __init__(self, parent, studio):
        super().__init__(parent, bg=BG)
        self.studio = studio
        self.flow, self.code, self.selected = None, None, None
        self.zoom, self.dx, self.dy = 1, 20, 40
        self.gesture = self.edge = self.playing = None
        self.completed = set()
        self.selection = set()
        self.fragment = None
        self.move_origins = {}
        self.item_role = "typed_items"
        self.role_targets = {}
        self.columnconfigure(1, weight=1)
        self.rowconfigure(2, weight=1)
        sidebar = studio.dock
        self.dragger = PointerDrag(
            studio.root, self.route_drop, lambda s: studio.status.set(s), self.clear_drop_hint
        )
        label(sidebar, "Küldetések", 13, TITLE).pack(fill="x", padx=12, pady=(10, 4))
        self.query = tk.StringVar()
        label(sidebar, "Keresés név szerint", 9, MUTED).pack(anchor="w", padx=12)
        self.search = ttk.Entry(sidebar, textvariable=self.query)
        self.search.pack(fill="x", padx=10, pady=(2, 5))
        self.query.trace_add("write", lambda *_: self.tree_refresh())
        index_frame = ttk.Frame(sidebar)
        index_frame.pack(fill="x", padx=9)
        self.tree = ttk.Treeview(index_frame, show="tree", height=5, selectmode="browse", style="Quest.Treeview")
        self.tree.column("#0", width=132, minwidth=40)
        index_scroll = ttk.Scrollbar(index_frame, command=self.tree.yview)
        index_scroll.pack(side="right", fill="y")
        self.tree.configure(yscrollcommand=index_scroll.set)
        self.tree.pack(side="left", fill="both", expand=True)

        def mission_asset(e):
            code = self.tree.identify_row(e.y)
            if code and not code.startswith("act:"):
                return Asset("mission", self.tree.item(code, "text"), subject=code)
            return None

        self.dragger.bind(self.tree, mission_asset)
        self.tree.bind("<ButtonRelease-1>", self.pick_mission, add=True)
        self.tree.bind("<KeyRelease>", self.pick_mission, add=True)
        createbar = tk.Frame(sidebar, bg=PANEL)
        createbar.pack(fill="x", padx=8)
        button(createbar, "+ Sablonból…", studio.quick_mission).pack(side="left")
        button(createbar, "Üres", studio.add_mission).pack(side="left")
        self.shelf = AssetShelf(sidebar, self)
        self.shelf.pack(fill="both", expand=True, padx=8, pady=6)
        middle = tk.Frame(self, bg=BG)
        middle.grid(row=2, column=1, sticky="nsew")
        bar = tk.Frame(self, bg=PANEL, pady=3)
        bar.grid(row=0, column=1, columnspan=2, sticky="ew")
        self.head = label(bar, "Küldetésgráf", 13, TITLE)
        self.head.configure(width=1)
        self.head.pack(side="left", fill="x", expand=True, padx=(10, 4))
        for text, cmd in (("Illesztés", self.fit), ("−", lambda: self.scale(1 / 1.2)),
                          ("+", lambda: self.scale(1.2))):
            button(bar, text, cmd).pack(side="left", padx=1)
        self.pct = label(bar, "100%", 9, MUTED)
        self.pct.pack(side="left", padx=4)
        self.tools = tk.Frame(self, bg=PANEL, pady=3)
        self.tools.grid(row=1, column=1, columnspan=2, sticky="ew")
        self.insert_menu = ttk.Menubutton(self.tools, text="Lépés hozzáadása")
        steps = tk.Menu(self.insert_menu, tearoff=False)
        for kind in STEPS:
            steps.add_command(label=TYPES[kind], command=lambda k=kind: self.add(k))
        self.insert_menu.configure(menu=steps)
        self.insert_menu.pack(side="left", padx=(7, 3))
        self.edit_menu = ttk.Menubutton(self.tools, text="Műveletek")
        actions = tk.Menu(self.edit_menu, tearoff=False)
        for caption, shortcut, command in (("Másolás", "Ctrl+C", self.copy), ("Beillesztés", "Ctrl+V", self.paste),
                                          ("Duplikálás", "Ctrl+D", self.duplicate), ("Törlés", "Del", self.remove)):
            actions.add_command(label=caption, accelerator=shortcut, command=command)
        actions.add_separator()
        actions.add_command(label="Lépések elrendezése", command=self.arrange)
        actions.add_command(label="Modulkönyvtár…", command=self.modules)
        self.edit_menu.configure(menu=actions)
        self.edit_menu.pack(side="left", padx=2)
        self.panel_button = ttk.Button(self.tools, text="Panelek", style="Quiet.TButton", command=self.toggle_panels)
        self.panel_button.pack(side="right", padx=(2, 6))
        self.canvas = tk.Canvas(middle, bg=BG, highlightthickness=1,
                                highlightbackground=BORDER, highlightcolor=ACCENT, takefocus=True)
        self.canvas.pack(fill="both", expand=True)
        self.empty_state = tk.Frame(self.canvas, bg=PANEL, padx=22, pady=18, highlightthickness=1, highlightbackground=BORDER)
        label(self.empty_state, "Készítsd el az első küldetést", 15, TITLE).pack(anchor="w")
        label(self.empty_state, "Válassz egy sablont, vagy nyiss meg egy mentett tervezetet.", 10, MUTED,
              wraplength=286).pack(anchor="w", pady=(5, 12))
        empty_actions = tk.Frame(self.empty_state, bg=PANEL)
        empty_actions.pack(anchor="w")
        ttk.Button(empty_actions, text="Új küldetés…", style="Primary.TButton", command=studio.quick_mission).pack(side="left")
        ttk.Button(empty_actions, text="Megnyitás…", command=studio.open_source).pack(side="left", padx=(5, 0))
        for ev, handler in (
            ("<Configure>", self.resize),
            ("<ButtonPress-1>", self.press),
            ("<B1-Motion>", self.motion),
            ("<ButtonRelease-1>", self.release),
            ("<Double-Button-1>", self.double_click),
            ("<Button-3>", self.context),
            ("<MouseWheel>", lambda e: self.scale(1.15 if e.delta > 0 else 1 / 1.15, e.x, e.y)),
            ("<Delete>", lambda _: self.remove()),
            ("<Return>", lambda _: self.shortcut(self.edit) if self.selected in self.selected_keys() else None),
            ("<Right>", lambda _: self.navigate_node(1)),
            ("<Left>", lambda _: self.navigate_node(-1)),
            ("<Escape>", lambda _: self.cancel()),
            ("<Control-c>", lambda _: self.shortcut(self.copy)),
            ("<Control-v>", lambda _: self.shortcut(self.paste)),
            ("<Control-d>", lambda _: self.shortcut(self.duplicate)),
            ("<Control-a>", lambda _: self.shortcut(self.select_all)),
        ):
            self.canvas.bind(ev, handler)
        self.panel_host = tk.Frame(self, bg=PANEL, width=285, highlightthickness=1, highlightbackground=BORDER)
        self.panel_host.grid(row=2, column=2, sticky="nsew", padx=(5, 0))
        self.panel_host.pack_propagate(False)
        self.panel_tabs = ttk.Notebook(self.panel_host)
        self.panel_tabs.pack(fill="both", expand=True, padx=4, pady=5)
        self.panel_pages = []
        for caption in ("Lépés", "Tartalom", "Próbajáték"):
            page = ScrollPane(self.panel_tabs, bg=PANEL)
            self.panel_tabs.add(page, text=caption)
            self.panel_pages.append(page)
        self.inspector, self.script, self.preview = [page.body for page in self.panel_pages]
        self.panel_preference = None
        self.bind("<Configure>", lambda _: self.place_panels(), add=True)
        self.tree_busy = False
        self.auto_fit = True

    def toggle_panels(self):
        self.panel_preference = not self.panel_host.winfo_manager()
        self.place_panels()

    def place_panels(self):
        scale = self.tk.call("tk", "scaling") / (96 / 72)
        self.panel_host.configure(width=round(285 * scale))
        show = bool(self.flow) and (self.winfo_width() >= 694 * scale if self.panel_preference is None else self.panel_preference)
        if show and not self.panel_host.winfo_manager():
            self.panel_host.grid()
        elif not show and self.panel_host.winfo_manager():
            self.panel_host.grid_remove()
        self.panel_button.configure(text="Panelek ◂" if show else "Panelek ▸")

    def navigate_node(self, direction):
        if self.flow:
            keys = sorted(self.flow["nodes"], key=lambda k: (self.flow["nodes"][k]["x"], self.flow["nodes"][k]["y"], k))
            current = keys.index(self.selected) if self.selected in keys else 0
            self.focus_node(keys[(current + direction) % len(keys)])
        return "break"

    def tree_refresh(self):
        if not hasattr(self.studio, "board"):
            return
        self.tree_busy = True
        self.tree.delete(*self.tree.get_children())
        query = folded(self.query.get().strip())
        if not query:
            for i, act in enumerate(self.studio.board["acts"]):
                self.tree.insert("", "end", iid=f"act:{i}", text=act["name"], open=True)
        for g in self.studio.source["missions"]:
            name = self.mission_name(g)
            if query not in folded(name):
                continue
            code = g["mission"]
            act = self.studio.board["cards"].get(code, {}).get("act", 0)
            parent = "act:" + str(act)
            if not self.tree.exists(parent):
                self.tree.insert(
                    "", "end", iid=parent, text=self.studio.board["acts"][act]["name"], open=True
                )
            self.tree.insert(parent, "end", iid=code, text=name)
        if self.code and self.tree.exists(self.code):
            self.tree.selection_set(self.code)
            self.tree.see(self.code)
        self.tree_busy = False

    def mission_name(self, g):
        b, t = self.studio.presentation(g)
        return t[b["title"]]

    def pick_mission(self, _):
        sel = self.tree.selection()
        if not self.tree_busy and sel and not sel[0].startswith("act:") and sel[0] != self.code:
            self.studio.open_details(sel[0])

    def refresh(self, reset=False):
        g = self.studio.current()
        code = g["mission"] if g else None
        switched = reset or self.code != code
        self.code = code
        self.flow = None
        if g:
            card = self.studio.board["cards"][code]
            self.flow = card.get("flow")
            if self.flow is None:
                self.flow = import_flow(self.studio.source, g)
                for k, (x, y) in card.get("node_positions", {}).items():
                    if k in self.flow["nodes"]:
                        self.flow["nodes"][k].update(x=x, y=y)
        if switched:
            self.gesture = self.edge = self.playing = None
            self.selected = (
                next(
                    (k for k, v in (self.flow or {}).get("nodes", {}).items() if v["kind"] == "dialogue"),
                    "start",
                )
                if g
                else None
            )
            self.auto_fit = True
            self.selection = {self.selected} if self.selected else set()
        elif self.flow:
            self.selection.intersection_update(self.flow["nodes"])
        if self.flow and self.selected not in self.flow["nodes"]:
            self.selected = "start"
        self.head.config(text=self.mission_name(g) if g else "Küldetésgráf")
        self.tree_refresh()
        self.place_panels()
        state = "normal" if self.flow and not self.flow.get("readonly") else "disabled"
        for control in (self.insert_menu, self.edit_menu):
            control.configure(state=state)
        if self.flow:
            self.empty_state.place_forget()
            self.panel_button.configure(state="normal")
        else:
            self.empty_state.place(relx=.5, rely=.5, anchor="center", relwidth=.85, width=0)
            self.panel_button.configure(state="disabled")
        if self.shelf.group.get() == "Szövegek":
            self.shelf.refresh()
        self.fit() if self.auto_fit else self.draw()
        self.panels()

    def commit(self, layout=False):
        card = self.studio.board["cards"][self.code]
        if layout and "flow" not in card:
            card["node_positions"] = {k: [n["x"], n["y"]] for k, n in self.flow["nodes"].items()}
        else:
            card["flow"] = self.flow
            card.pop("node_positions", None)
        self.playing = None
        if layout:
            self.studio.save_layout()
        else:
            self.studio.changed(self.studio.current())

    def xy(self, x, y):
        return self.dx + x * self.zoom, self.dy + y * self.zoom

    def world(self, x, y):
        return (x - self.dx) / self.zoom, (y - self.dy) / self.zoom

    def height(self, n):
        if n["kind"] == "parallel":
            return 108 + len(ports(n)) * 18
        return max(75, 59 + len(ports(n)) * 16) if n["kind"] not in ("start", "end") else 56

    def width(self, n):
        return 121 if n["kind"] in ("start", "end") else W

    def socket(self, k, port=None):
        n = self.flow["nodes"][k]
        if port is None:
            return self.xy(n["x"], n["y"] + 26)
        outputs = ports(n)
        oy = (100 + outputs.index(port) * 18 if n["kind"] == "parallel" else
              26 if len(outputs) == 1 else 59 + outputs.index(port) * 16)
        return self.xy(n["x"] + self.width(n), n["y"] + oy)

    def resize(self, _=None):
        self.fit() if self.auto_fit else self.draw()

    def fit(self):
        c = self.canvas
        self.auto_fit = True
        if self.flow and c.winfo_width() > 10:
            ns = list(self.flow["nodes"].values())
            x, y = min(n["x"] for n in ns), min(n["y"] for n in ns)
            w = max(n["x"] + self.width(n) for n in ns) - x
            h = max(n["y"] + self.height(n) for n in ns) - y
            self.zoom = max(0.18, min(1.25, (c.winfo_width() - 44) / w, (c.winfo_height() - 50) / h))
            self.dx = (c.winfo_width() - w * self.zoom) / 2 - x * self.zoom
            self.dy = (c.winfo_height() - h * self.zoom) / 2 - y * self.zoom
        self.draw()

    def scale(self, factor, x=None, y=None):
        if x is None:
            x, y = self.canvas.winfo_width() / 2, self.canvas.winfo_height() / 2
        a, b = self.world(x, y)
        self.zoom = max(0.18, min(2.6, self.zoom * factor))
        self.dx, self.dy = x - a * self.zoom, y - b * self.zoom
        self.auto_fit = False
        self.draw()

    def wire(self, x, y, ex, ey, color, width, tags=()):
        bend = max(abs(ex - x) * 0.48, 28 * self.zoom)
        return self.canvas.create_line(
            x,
            y,
            x + bend,
            y,
            ex - bend,
            ey,
            ex,
            ey,
            smooth="raw",
            splinesteps=36,
            fill=color,
            width=width,
            tags=tags,
        )

    def card_text(self, x, y, value, color, size, bold=False):
        # Pixel fonts let text and geometry scale together at any display DPI.
        return self.canvas.create_text(
            x,
            y,
            text=value,
            fill=color,
            anchor="nw",
            font=(FONT, -max(5, round(size * self.zoom)), "bold" if bold else "normal"),
        )

    def draw(self):
        c = self.canvas
        c.delete("all")
        self.hits = {}
        self.pct.config(text=f"{self.zoom:.0%}")
        step = max(12, int(26 * self.zoom))
        width, height = c.winfo_width(), c.winfo_height()
        for x in range(int(self.dx) % step, width, step):
            c.create_line(x, 0, x, height, fill=GRID)
        for y in range(int(self.dy) % step, height, step):
            c.create_line(0, y, width, y, fill=GRID)
        if not self.flow:
            self.empty_state.place_configure(relwidth=0, width=min(390, max(120, width - 18)))
            return
        ns = self.flow["nodes"]
        pair = set()
        selected_node = ns.get(self.selected, {})
        if selected_node.get("kind") in ("parallel", "join"):
            fork = self.selected if selected_node["kind"] == "parallel" else selected_node["parallel"]
            pair = {fork, ns[fork]["join"]} if fork in ns else set()
            pending = list(self.flow["wires"].get(fork, {}).values())
            while pending:
                current = pending.pop()
                if current not in pair:
                    pair.add(current)
                    pending.extend(self.flow["wires"].get(current, {}).values())
        for k, edges in self.flow["wires"].items():
            for p, d in edges.items():
                selected = self.edge == (k, p)
                i = self.wire(
                    *self.socket(k, p),
                    *self.socket(d),
                    TEXT if selected else GOLD if k in pair and d in pair else COLORS[ns[k]["kind"]],
                    4 if selected else 2,
                )
                self.hits[i] = ("edge", k, p)
        for k, n in ns.items():
            x, y = self.xy(n["x"], n["y"])
            z = self.zoom
            w, h = self.width(n) * z, self.height(n) * z
            color = COLORS[n["kind"]]
            chosen = k in self.selected_keys()
            active = bool(self.playing and k in {self.preview_run.owners.get(i, i) for i in self.preview_run.active})
            ids = [
                c.create_rectangle(
                    x,
                    y,
                    x + w,
                    y + h,
                    fill=CARD if chosen else PANEL,
                    outline=SUCCESS if active else color if chosen or k in pair else BORDER,
                    width=2 if chosen or k in pair or active else 1,
                ),
                c.create_rectangle(x, y, x + 3 * z, y + h, fill=color, outline=""),
            ]

            ids.append(
                self.card_text(
                    x + 9 * z, y + 5 * z, SYMBOL[n["kind"]] + "  " + TYPES[n["kind"]], color, 13, True
                )
            )
            name = title(n) if n["kind"] not in ("start", "end") else details(n, self.flow)
            if n["kind"] == "parallel":
                name = (f"{len(n['branches'])} párhuzamos ág" if title(n) == TYPES["parallel"] else
                        f"{len(n['branches'])} ág · {title(n)}")
            ids.append(
                self.card_text(
                    x + 9 * z, y + 25 * z, name[:24] + ("…" if len(name) > 24 else ""), TEXT, 13, True
                )
            )
            if n["kind"] not in ("start", "end"):
                info = details(n, self.flow).split("\n")[-1]
                ids.append(
                    self.card_text(
                        x + 9 * z, y + 44 * z, info[:26] + ("…" if len(info) > 26 else ""), MUTED, 11
                    )
                )
            for i in ids:
                self.hits[i] = ("node", k)
            for p in ([None] if k != "start" else []) + ports(n):
                sx, sy = self.socket(k, p)
                if p is not None and len(ports(n)) > 1:
                    ab = c.create_text(
                        sx - 10 * z,
                        sy,
                        text=outlet(p),
                        fill=color,
                        anchor="e",
                        font=(FONT, -max(6, int(11 * z)), "bold"),
                    )
                    self.hits[ab] = ("out", k, p)
                r = max(3, 4.3 * z)
                dot = c.create_oval(
                    sx - r, sy - r, sx + r, sy + r, fill=color if p else BG, outline=color, width=2
                )
                self.hits[dot] = ("out", k, p) if p else ("in", k)
            if n["kind"] == "parallel" and not self.flow.get("readonly"):
                empty = any(self.flow["wires"].get(k, {}).get(p) in (None, n["join"]) for p in ports(n))
                for offset, caption, action, enabled in (
                    (8, "+ Feladat", "parallel_task", len(ns) < 512 and (empty or len(ports(n)) < 16)),
                    (92, "+ Ág", "parallel_port", len(ports(n)) < 16),
                ):
                    bx, by = x + offset * z, y + 64 * z
                    rect = c.create_rectangle(bx, by, bx + 74 * z, by + 21 * z,
                                              fill=SELECT if enabled else PANEL, outline=color if enabled else MUTED)
                    text_id = self.card_text(bx + 5 * z, by + 3 * z, caption, TEXT if enabled else MUTED, 12, True)
                    if enabled:
                        self.hits[rect] = self.hits[text_id] = (action, k)

    def hit(self, x, y, exclude=()):
        for i in reversed(self.canvas.find_overlapping(x - 4, y - 4, x + 4, y + 4)):
            if i in self.hits and self.hits[i][1] not in exclude:
                return self.hits[i]
        return ()

    def press(self, e):
        self.canvas.focus_set()
        if not self.flow:
            return
        hit = self.hit(e.x, e.y)
        self.edge = None
        if hit and hit[0] in ("parallel_task", "parallel_port"):
            self.gesture = None
            self.auto_fit = False
            self.selected, self.selection = hit[1], {hit[1]}
            if hit[0] == "parallel_task":
                self.parallel_task()
            else:
                self.parallel_branch()
            return
        if not hit:
            self.gesture = ("box", e.x, e.y) if e.state & 1 else ("pan", e.x, e.y, self.dx, self.dy)
        elif hit[0] == "edge":
            self.edge = hit[1:]
            if not self.flow.get("readonly"):
                self.gesture = ("edge", *self.edge)
            self.draw()
        else:
            _, k, *p = hit
            if hit[0] == "node" and e.state & 4:
                self.selection = self.selected_keys() ^ {k}
                self.selected = k if k in self.selection else next(iter(self.selection), None)
                self.gesture = None
                self.draw()
                self.panels()
                return
            self.selection = self.selected_keys() if k in self.selected_keys() and hit[0] == "node" else {k}
            self.selected = k
            n = self.flow["nodes"][k]
            if not self.flow.get("readonly"):
                self.gesture = ("wire", k, p[0]) if hit[0] == "out" else ("move", k, e.x, e.y, n["x"], n["y"])
                self.move_origins = {key: (self.flow["nodes"][key]["x"], self.flow["nodes"][key]["y"])
                                     for key in self.selected_keys()}
            self.draw()
            self.panels()

    def motion(self, e):
        if not self.gesture:
            return
        mode, *g = self.gesture
        if mode == "box":
            self.canvas.delete("selection_box")
            self.canvas.create_rectangle(*g, e.x, e.y, outline=GOLD, dash=(4, 3), tags="selection_box")
            return
        if mode in ("move", "wire", "edge") and self.local_point(self.shelf.bin, e.x_root, e.y_root):
            self.studio.status.set(
                "A kezdés és a befejezés rögzített."
                if mode == "move" and g[0] in ("start", "end")
                else "Az egér elengedésével eltávolítod a kijelölt elemet."
            )
            return
        if mode == "edge":
            return
        if mode == "wire":
            self.canvas.delete("loose")
            self.wire(*self.socket(*g), e.x, e.y, GOLD, 3, "loose")
        elif mode == "pan":
            x, y, dx, dy = g
            self.dx, self.dy = dx + e.x - x, dy + e.y - y
            self.auto_fit = False
            self.draw()
        else:
            k, x, y, ox, oy = g
            mx, my = (e.x - x) / self.zoom, (e.y - y) / self.zoom
            for key, (nx, ny) in self.move_origins.items():
                self.flow["nodes"][key].update(x=max(-100000, min(100000, nx + mx)),
                                               y=max(-100000, min(100000, ny + my)))
            self.auto_fit = False
            self.draw()

    def release(self, e):
        if not self.gesture:
            return
        mode, *g = self.gesture
        self.gesture = None
        if mode == "box":
            ax, ay = self.world(*g)
            bx, by = self.world(e.x, e.y)
            self.selection = {k for k, n in self.flow["nodes"].items() if k not in ("start", "end")
                              and min(ax, bx) <= n["x"] + self.width(n) / 2 <= max(ax, bx)
                              and min(ay, by) <= n["y"] + self.height(n) / 2 <= max(ay, by)}
            self.selected = next(iter(self.selection), None)
            self.draw()
            self.panels()
            return
        if mode in ("move", "wire", "edge") and not self.local_point(self.canvas, e.x_root, e.y_root):
            if mode == "move":
                self.restore_move()
            if self.local_point(self.shelf.bin, e.x_root, e.y_root):
                if mode == "move" and g[0] not in ("start", "end"):
                    self.remove()
                elif mode in ("wire", "edge") and g[1] in self.flow["wires"].get(g[0], {}):
                    self.edge = tuple(g)
                    self.remove()
            self.draw()
            return
        if mode == "wire":
            hit = self.hit(e.x, e.y)
            if hit and hit[0] == "in":
                try:
                    connect(self.flow, *g, hit[1])
                    self.commit()
                except ValueError as error:
                    self.studio.status.set(str(error))
            self.draw()
        elif mode == "move":
            if len(self.selected_keys()) == 1 and self.flow["nodes"][g[0]]["kind"] == "task":
                hit = self.hit(e.x, e.y, self.selected_keys())
                if hit and self.flow["nodes"].get(hit[1], {}).get("kind") == "parallel":
                    key = g[0]
                    self.restore_move()
                    try:
                        self.drop_on(self.code, Asset("taskref", title(self.flow["nodes"][key]),
                                                     origin=key, mission=self.code), target=hit[1])
                    except ValueError as error:
                        self.studio.status.set(str(error))
                        self.draw()
                    return
            if (self.flow["nodes"][g[0]]["x"], self.flow["nodes"][g[0]]["y"]) != (g[3], g[4]):
                self.commit(layout=True)

    def cancel(self):
        if self.gesture and self.gesture[0] == "move":
            self.restore_move()
        self.gesture = None
        self.draw()

    def restore_move(self):
        for key, (x, y) in self.move_origins.items():
            if self.flow and key in self.flow["nodes"]:
                self.flow["nodes"][key].update(x=x, y=y)

    def selected_keys(self):
        if self.selected is None:
            return set()
        return set(self.selection) if self.selected in self.selection else {self.selected}

    @staticmethod
    def shortcut(command):
        command()
        return "break"

    def select_all(self):
        if self.flow:
            self.selection = set(self.flow["nodes"]) - {"start", "end"}
            self.selected = next(iter(self.selection), "start")
            self.edge = None
            self.draw()
            self.panels()

    def copy(self):
        if not self.flow:
            return False
        try:
            self.fragment = copy_fragment(self.flow, self.selected_keys())
            self.studio.status.set(f"{len(self.fragment['nodes'])} lépés másolva · Beillesztés: Ctrl+V")
            return True
        except ValueError as error:
            self.studio.status.set(str(error))
            return False

    def paste(self, position=None):
        if not self.flow or not self.fragment:
            return
        try:
            position = position or self.world(self.canvas.winfo_width() * .35, self.canvas.winfo_height() * .35)
            position = self.free_position(self.flow, position)
            self.flow, keys = paste_fragment(self.flow, self.fragment, position)
            self.selection, self.selected, self.edge = set(keys), keys[0], None
            self.commit()
        except (ValueError, KeyError, TypeError) as error:
            self.studio.status.set(str(error))

    def duplicate(self):
        if self.copy():
            self.paste()

    def arrange(self):
        if self.flow and not self.flow.get("readonly"):
            try:
                self.flow = arrange(self.flow)
                self.commit(layout=True)
                self.fit()
            except ValueError as error:
                self.studio.status.set(str(error))

    def focus_node(self, key):
        if self.flow:
            if key not in self.flow["nodes"]:
                key = "native." + key if "native." + key in self.flow["nodes"] else "start"
            self.selected, self.selection = key, {key}
            self.edge = None
            n = self.flow["nodes"][key]
            self.zoom = max(.7, self.zoom)
            self.dx = self.canvas.winfo_width() / 2 - (n["x"] + self.width(n) / 2) * self.zoom
            self.dy = self.canvas.winfo_height() / 2 - (n["y"] + self.height(n) / 2) * self.zoom
            self.auto_fit = False
            self.draw()
            self.panels()

    def double_click(self, e):
        hit = self.hit(e.x, e.y)
        if hit and hit[0] in ("parallel_task", "parallel_port"):
            self.press(e)
            return
        if hit and hit[0] == "node":
            self.gesture = None
            self.edit(hit[1])

    def context(self, e):
        if not self.flow or self.flow.get("readonly"):
            return
        menu = tk.Menu(self, tearoff=False)
        hit = self.hit(e.x, e.y)
        if hit and hit[0] == "edge":
            self.edge = hit[1:]
            menu.add_command(label="Vezeték bontása", command=self.remove)
        else:
            pos = self.world(e.x, e.y)
            if hit and hit[0] in ("node", "in", "out"):
                if hit[1] not in self.selected_keys():
                    self.selected, self.selection = hit[1], {hit[1]}
                menu.add_command(label="Másolás · Ctrl+C", command=self.copy)
                menu.add_command(label="Duplikálás · Ctrl+D", command=self.duplicate)
                menu.add_separator()
            menu.add_command(label="Beillesztés ide · Ctrl+V", command=lambda: self.paste(pos),
                             state="normal" if self.fragment else "disabled")
            if len(self.selected_keys()) >= 2:
                menu.add_command(label="Párhuzamos csoportba rendezés", command=self.parallel_group)
            menu.add_command(label="Modulkönyvtár…", command=self.modules)
            if self.selected and self.flow["nodes"][self.selected]["kind"] == "module":
                menu.add_command(label="Modul kibontása lépésekre", command=self.unpack_module)
            menu.add_separator()
            for kind in STEPS:
                menu.add_command(label=TYPES[kind], command=lambda k=kind: self.add(k, pos))
        menu.tk_popup(e.x_root, e.y_root)

    @staticmethod
    def local_point(widget, x, y):
        if not widget or not widget.winfo_exists() or not widget.winfo_ismapped():
            return None
        px, py = x - widget.winfo_rootx(), y - widget.winfo_rooty()
        return (px, py) if 0 <= px < widget.winfo_width() and 0 <= py < widget.winfo_height() else None

    def clear_drop_hint(self):
        self.canvas.delete("drop_hint")
        self.studio.status.set("")

    def route_drop(self, asset, x, y, apply):
        self.canvas.delete("drop_hint")
        try:
            description = self.resolve_drop(asset, x, y, apply)
            if not apply:
                self.studio.status.set(description)
        except (ValueError, KeyError) as error:
            self.studio.status.set(str(error))

    def resolve_drop(self, asset, x, y, apply):
        app = self.studio
        if self.local_point(self.shelf.bin, x, y) and asset.kind == "stack" and asset.mission == self.code:
            if apply:
                candidate = deepcopy(self.flow)
                change_stack(candidate["nodes"][asset.origin]["bundle"], asset.subject, -asset.count, asset.role)
                self.flow = candidate
                self.commit()
            return "Kivétel a jutalomból · " + asset.name
        code = self.code
        target = edge = pos = item_role = None
        tab = app.tabs.select()
        tree_point = self.local_point(self.tree, x, y)
        graph_point = self.local_point(self.canvas, x, y)
        if asset.kind == "mission":
            act = None
            if tree_point:
                row = self.tree.identify_row(tree_point[1])
                if row.startswith("act:"):
                    act = int(row[4:])
            elif pt := self.local_point(app.campaign.canvas, x, y):
                act = app.campaign.act
                c = app.campaign.canvas
                px, py = c.canvasx(pt[0]), c.canvasy(pt[1])
                hit, other = app.campaign.hit(px, py)
                if hit in ("node", "out", "in") and other != asset.subject:
                    if apply:
                        app.campaign.change_link(asset.subject, other)
                    return "Küldetések összekötése"
                pos = (max(0, min(100000, round(px))), max(0, min(100000, round(py))))
            if act is None:
                raise ValueError("Húzd a küldetést egy felvonásra vagy a kampánygráfra.")
            if apply:
                card = app.board["cards"][asset.subject]
                card["act"] = act
                if pos:
                    card.update(x=pos[0], y=pos[1])
                app.campaign.act = act
                app.campaign.selected = asset.subject
                app.select_mission(asset.subject)
                app.campaign.refresh()
                self.refresh()
                app.save_layout()
            return "Küldetés elhelyezése · " + app.board["acts"][act]["name"]
        if tree_point:
            code = self.tree.identify_row(tree_point[1])
            if not code or code.startswith("act:"):
                raise ValueError("Egy küldetés nevére húzd az elemet.")
            target = "start" if asset.kind == "npc" else "end"
        elif tab == str(self) and graph_point:
            px, py = graph_point
            pos = self.world(px, py)
            hit = self.hit(px, py)
            if hit:
                if hit[0] in ("edge", "out") and asset.kind != "answer":
                    edge = tuple(hit[1:])
                else:
                    target = hit[1] if hit[0] != "edge" else None
        elif tab == str(self) and (
            self.local_point(self.inspector, x, y)
            or self.local_point(self.script, x, y)
            or self.local_point(self.preview, x, y)
        ):
            target = "start" if self.local_point(getattr(self, "giver_button", None), x, y) else self.selected
            if asset.kind in ("item", "stack"):
                item_role = next((role for widget, role in self.role_targets.items()
                                  if self.local_point(widget, x, y)), None)
            table = getattr(self, "answers_table", None)
            row_point = self.local_point(table, x, y)
            if asset.kind == "answer" and row_point and asset.mission == code and asset.origin == target:
                p = table.identify_row(row_point[1])
                if not p:
                    raise ValueError("A célhelyhez húzd egy válasz sorára.")
                if apply and p != asset.subject:
                    reorder_answer(self.flow, target, asset.subject, p)
                    self.commit()
                return "Válasz és hozzá tartozó ág átrendezése"
        elif tab == str(app.campaign) and (pt := self.local_point(app.campaign.canvas, x, y)):
            c = app.campaign.canvas
            kind, code = app.campaign.hit(c.canvasx(pt[0]), c.canvasy(pt[1]))
            if kind not in ("in", "out", "node"):
                raise ValueError("A kampányban egy küldetéskártyára húzd az elemet.")
            target = "start" if asset.kind == "npc" else "end"
        elif tab == str(app.editor) and (pt := self.local_point(app.steps, x, y)):
            target = app.steps.identify_row(pt[1])
            if not target:
                raise ValueError("Válassz egy lépést a listában.")
        elif tab == str(app.editor) and (pt := self.local_point(app.missions, x, y)):
            i = app.missions.nearest(pt[1])
            bbox = app.missions.bbox(i) if i >= 0 else None
            if not bbox or pt[1] >= bbox[1] + bbox[3] + 1:
                raise ValueError("Egy küldetés sorára húzd az elemet.")
            code = app.source["missions"][i]["mission"]
            target = "start" if asset.kind == "npc" else "end"
        else:
            raise ValueError("Húzd az elemet a gráfra vagy egy küldetésre.")
        if not code:
            raise ValueError("Előbb válassz küldetést.")
        if asset.kind in ("scene", "cast") or (
            asset.kind == "phrase" and tab == str(app.campaign) and not tree_point
        ):
            if tab != str(app.campaign):
                raise ValueError("Húzd a kampányban a célküldetésre.")
            if apply:
                card = app.board["cards"][code]
                if asset.kind == "scene":
                    card["scene"] = asset.name
                elif asset.kind == "cast":
                    card["speaker"] = asset.name
                else:
                    card.update(line=asset.line, speaker=asset.speaker or "")
                app.campaign.selected = code
                app.campaign.refresh()
                app.save_layout()
            return "Hozzárendelés a kampánykártyához · " + asset.name
        hint = self.drop_on(code, asset, target, edge, pos, apply, item_role)
        if not apply and graph_point and self.flow:
            if target in self.flow["nodes"]:
                n = self.flow["nodes"][target]
                self.canvas.create_rectangle(
                    *self.xy(n["x"] - 3, n["y"] - 3),
                    *self.xy(n["x"] + self.width(n) + 3, n["y"] + self.height(n) + 3),
                    outline=GOLD,
                    width=3,
                    tags="drop_hint",
                )
            elif edge:
                a, p = edge
                other = self.flow["wires"].get(a, {}).get(p)
                if other:
                    self.wire(*self.socket(a, p), *self.socket(other), GOLD, 4, "drop_hint")
        return hint

    def drop_on(self, code, asset, target=None, edge=None, pos=None, apply=True, item_role=None):
        app = self.studio
        graph = next(g for g in app.source["missions"] if g["mission"] == code)
        card = app.board["cards"][code]
        flow = self.flow if self.code == code else card.get("flow")
        if flow is None:
            flow = import_flow(app.source, graph)
            for key, (x, y) in card.get("node_positions", {}).items():
                if key in flow["nodes"]:
                    flow["nodes"][key].update(x=x, y=y)
        if flow.get("readonly"):
            raise ValueError("Ez az importált gráf csak olvasható.")
        if target == graph["root"] and target not in flow["nodes"]:
            target = "start" if asset.kind == "npc" else "end"
        if target is not None and target not in flow["nodes"]:
            raise ValueError("Ez a lépés nem szerkeszthető a gráfon.")
        if asset.mission and asset.mission != code:
            raise ValueError("Ezt az elemet ugyanazon küldetésen belül húzhatod át.")
        kind = flow["nodes"].get(target, {}).get("kind")
        hint = drop_action(asset, kind, edge)
        if hint and item_role and kind == "reward":
            hint = ITEM_ROLES[item_role]
        if not hint:
            raise ValueError("Ez az elem itt nem helyezhető el.")
        if (
            asset.kind == "item"
            and kind == "reward"
            and flow["nodes"][target]["bundle"].get("schema", 1) == 1
        ):
            raise ValueError("Ez a jutalom régi formátumú.")
        if not apply:
            return hint + " · " + asset.name
        if asset.kind == "npc" and target == "start" and edge is None:
            old = app.rules.get(code, [0, 1])
            app.rules[code] = [int(asset.subject.split(".")[1]), old[1]]
            selected = "start"
        else:
            in_parallel = kind == "parallel" and parallel_asset(asset) and edge is None
            if in_parallel:
                children = [flow["nodes"][dest] for dest in flow["wires"].get(target, {}).values()
                            if dest != flow["nodes"][target]["join"]]
                parent = flow["nodes"][target]
                pos = (max((n["x"] for n in children), default=parent["x"] + 250),
                       max((n["y"] for n in children), default=parent["y"] - 140) + 140)
                pos = self.free_position(flow, pos)
            elif pos is None:
                anchor = flow["nodes"][target or "end"]
                pos = anchor["x"] - 92, anchor["y"] + 107
            if (target or edge) and not in_parallel:
                predecessor = (
                    edge[0]
                    if edge
                    else next((k for k, outputs in flow["wires"].items() if target in outputs.values()), None)
                )
                following = flow["wires"].get(edge[0], {}).get(edge[1]) if edge else target
                if predecessor and following:
                    left, right = flow["nodes"][predecessor], flow["nodes"][following]
                    pos = ((left["x"] + self.width(left) + right["x"] - W) / 2, (left["y"] + right["y"]) / 2)
                pos = self.free_position(flow, pos)
            pos = tuple(max(-100000, min(100000, p)) for p in pos)
            candidate = deepcopy(flow)
            selected = apply_drop(candidate, asset, pos, target, edge, item_role)
            validate(candidate)
            if item_role:
                self.item_role = item_role
            card["flow"] = candidate
            card.pop("node_positions", None)
        self.playing = self.gesture = self.edge = None
        app.campaign.selected = code
        app.campaign.act = card["act"]
        app.changed(graph)
        self.selected = selected
        self.draw()
        self.panels()
        return hint

    def free_position(self, flow, pos):
        x, y = pos
        obstacles = [
            (n["x"] - W - 14, n["x"] + self.width(n) + 14, n["y"] - 100, n["y"] + self.height(n) + 14)
            for n in flow["nodes"].values()
        ]
        for i in range(len(obstacles) + 2):
            for py in (y + i * 112, y - i * 112):
                if -100000 <= py <= 100000 and not any(
                    l < x < r and top < py < bottom for l, r, top, bottom in obstacles
                ):
                    return x, py
        return pos

    def add(self, kind, pos=None):
        if not self.flow or self.flow.get("readonly"):
            return
        if len(self.flow["nodes"]) >= 512:
            self.studio.status.set("Egy gráf legfeljebb 512 csomópontot tartalmazhat.")
            return
        if pos is None:
            pos = self.world(self.canvas.winfo_width() * 0.42, self.canvas.winfo_height() * 0.45)
        self.drop_on(self.code, Asset("step", TYPES[kind], kind), pos=pos)

    def parallel_group(self):
        if not self.flow:
            return
        try:
            self.flow, fork = group_parallel(self.flow, self.selected_keys())
            self.flow = arrange(self.flow)
            self.selected, self.selection, self.edge = fork, {fork}, None
            self.commit()
            self.fit()
        except ValueError as error:
            self.studio.status.set(str(error))

    def parallel_branch(self, remove=False):
        candidate = deepcopy(self.flow)
        n = candidate["nodes"][self.selected]
        try:
            set_parallel_branch_count(candidate, self.selected, len(n["branches"]) + (-1 if remove else 1))
            validate(candidate)
            self.flow = candidate
            self.commit()
        except ValueError as error:
            self.studio.status.set(str(error))

    def parallel_task(self):
        self.auto_fit = False
        try:
            self.drop_on(self.code, Asset("step", "Feladat", "task"), target=self.selected)
        except ValueError as error:
            self.studio.status.set(str(error))

    def remove(self):
        if not self.flow or self.flow.get("readonly"):
            return
        if self.edge:
            k, p = self.edge
            self.flow["wires"][k].pop(p, None)
            self.edge = None
        elif self.selected_keys() - {"start", "end"}:
            for key in self.selected_keys() - {"start", "end"}:
                if key in self.flow["nodes"]:
                    drop_node(self.flow, key)
            self.selected = "start"
            self.selection = {"start"}
        else:
            return
        self.commit()

    def edit(self, k=None):
        if not self.flow or self.flow.get("readonly"):
            return
        k = k or self.selected
        n = self.flow["nodes"][k]
        if n["kind"] == "module":
            result = ModuleParameters(self, k).result
            if result:
                self.flow["nodes"][k] = result
                self.commit()
        elif n["kind"] == "task":
            r = self.studio.edit_flow_task((title(n), n["event"], n["subject"], n["goal"], n.get("distinct", False)))
            if r:
                n.update(name=r[0], event=r[1], subject=r[2], goal=r[3], distinct=r[4])
                self.commit()
        elif n["kind"] in EDITABLE:
            if n["kind"] == "reward" and n["bundle"].get("schema", 1) != 3:
                self.studio.status.set("A régi sémájú jutalom csak olvasható.")
                return
            result = NodeDialog(self, k).result
            if result:
                self.flow["nodes"][k], self.flow["wires"][k] = result
                self.commit()

    def modules(self):
        if self.flow and not self.flow.get("readonly"):
            ModuleLibrary(self)

    def unpack_module(self):
        try:
            self.flow, self.selected = unpack(self.flow, self.selected)
            self.selection = {self.selected}
            self.flow = arrange(self.flow)
            self.commit()
        except (ValueError, KeyError, TypeError) as error:
            self.studio.status.set(str(error))

    def panels(self):
        self.role_targets = {}
        for panel in (self.inspector, self.script, self.preview):
            clear(panel)
        if not self.flow or self.selected not in self.flow["nodes"]:
            return
        n = self.flow["nodes"][self.selected]
        box = self.inspector

        def line(parent, s, sz=10, col=TEXT):
            label(parent, s, sz, col, wraplength=215).pack(anchor="w", padx=4, pady=(4, 0))

        line(box, TYPES[n["kind"]], 10, COLORS[n["kind"]])
        line(box, title(n), 13)
        if n["kind"] in EDITABLE and not self.flow.get("readonly"):
            button(box, "Paraméterek szerkesztése…", self.edit).pack(anchor="w", padx=9, pady=6)
        line(box, details(n, self.flow), 10, MUTED)
        if n["kind"] == "module" and not self.flow.get("readonly"):
            button(box, "Kibontás lépésekre", self.unpack_module).pack(anchor="w", padx=9, pady=4)
            line(box, n["definition"].get("description", ""), 9, MUTED)
        if n["kind"] == "parallel" and not self.flow.get("readonly"):
            button(box, "+ Feladat hozzáadása", self.parallel_task).pack(anchor="w", padx=9, pady=3)
            button(box, "+ Ág", self.parallel_branch).pack(anchor="w", padx=9, pady=3)
            button(box, "Üres utolsó ág törlése", lambda: self.parallel_branch(True)).pack(anchor="w", padx=9)
            button(box, "Összeváró megmutatása", lambda: self.focus_node(n["join"])).pack(anchor="w", padx=9)
        elif n["kind"] == "join" and not self.flow.get("readonly"):
            button(box, "Párhuzamosító megmutatása", lambda: self.focus_node(n["parallel"])).pack(anchor="w", padx=9)
        edges = self.flow["wires"].get(self.selected, {})
        if ports(n):
            line(box, "Kimenetek", 11, GOLD)
            for p in ports(n):
                dest = edges.get(p)
                line(
                    box,
                    outlet(p) + "  →  " + (title(self.flow["nodes"][dest]) if dest else "Nincs bekötve"),
                    9,
                )
        if self.flow.get("readonly"):
            line(box, "Összetett importált natív gráf · olvasási nézet", 10, GOLD)
        else:
            btn = tk.Frame(box, bg=PANEL)
            btn.pack(side="bottom", fill="x", pady=8, padx=5)
            self.giver_button = button(btn, "Küldetésadó…", self.studio.admission)
            self.giver_button.pack(anchor="w")
            button(btn, "Küldetés neve és leírása…", self.studio.edit_text).pack(anchor="w")
            self.repeatable = tk.BooleanVar(value=self.studio.current().get("repeatable", False))
            def repeat():
                self.studio.current()["repeatable"] = self.repeatable.get()
                self.studio.changed(self.studio.current())
            tk.Checkbutton(btn, text="Ismételhető küldetés / szolgáltatás", variable=self.repeatable,
                           command=repeat, bg=PANEL, fg=TEXT, selectcolor=CARD, activebackground=PANEL,
                           activeforeground=TEXT, wraplength=175).pack(anchor="w", pady=6)
        label(
            self.script, "Párbeszéd szerkesztő" if n["kind"] == "dialogue" else "Kijelölt lépés", 11, GOLD
        ).pack(anchor="w")
        if n["kind"] == "dialogue":
            label(self.script, n["speaker"], 12).pack(anchor="w", pady=(3, 1))
            answer_list = ttk.Treeview(
                self.script, columns=("answer", "next"), show="headings", height=3, style="Quest.Treeview"
            )
            answer_list.heading("answer", text="Válasz")
            answer_list.heading("next", text="Következő lépés")
            answer_list.column("answer", width=115, minwidth=75)
            answer_list.column("next", width=95, minwidth=65)
            answer_list.pack(fill="both", expand=True, pady=(2, 1))
            for p, answer in zip(ports(n), n["answers"]):
                dest = edges.get(p)
                answer_list.insert(
                    "",
                    "end",
                    iid=p,
                    values=(p + "   " + answer, title(self.flow["nodes"][dest]) if dest else "Nincs bekötve"),
                )

            def follow(_):
                choice = answer_list.selection()
                if choice and choice[0] in edges:
                    self.selected = edges[choice[0]]
                    self.draw()
                    self.panels()

            answer_list.bind("<Double-1>", follow)
            self.answers_table = answer_list

            def answer_asset(e):
                port = answer_list.identify_row(e.y)
                if port:
                    return Asset(
                        "answer",
                        n["answers"][ports(n).index(port)],
                        subject=port,
                        origin=self.selected,
                        mission=self.code,
                    )
                return None

            self.dragger.bind(answer_list, answer_asset)
            controls = tk.Frame(self.script, bg=PANEL)
            controls.pack(anchor="w")
            def edit_answer():
                selected = answer_list.selection()
                if selected:
                    result = AnswerDialog(self, self.selected, selected[0]).result
                    if result:
                        self.flow = result
                        self.commit()
            if answer_list.get_children():
                answer_list.selection_set(answer_list.get_children()[0])
            button(controls, "Kijelölt válasz…", edit_answer).pack(anchor="w", pady=2)
            button(controls, "Párbeszéd szerkesztése…", self.edit).pack(anchor="w", pady=(1, 0))
        elif n["kind"] == "reward":
            role = self.item_role
            label(self.script, ITEM_ROLES[role], 12).pack(anchor="w")
            tabs = tk.Frame(self.script, bg=PANEL)
            tabs.pack(fill="x")
            def select_role(key):
                self.item_role = key
                self.panels()
            for key, caption in zip(ITEM_ROLES, ("Kiosztás", "Leadás", "Birtoklás")):
                tab_button = button(tabs, caption, lambda key=key: select_role(key))
                tab_button.pack(side="left", padx=1)
                self.role_targets[tab_button] = key
            table = ttk.Treeview(
                self.script, columns=("name", "count"), show="headings", height=4, style="Quest.Treeview"
            )
            table.heading("name", text="Tárgy")
            table.heading("count", text="Darab")
            table.column("count", width=50, stretch=False)
            table.pack(fill="both", expand=True, pady=3)
            self.role_targets[table] = role
            for r in n["bundle"].get(role, []):
                subject = reward_subject(r)
                table.insert("", "end", iid=subject, values=(display(subject), r["count"]))

            def stack(e):
                subject = table.identify_row(e.y)
                if subject:
                    count = int(table.set(subject, "count"))
                    return Asset(
                        "stack",
                        display(subject),
                        subject,
                        count=count,
                        role=role,
                        origin=self.selected,
                        mission=self.code,
                    )
                return None

            self.dragger.bind(table, stack)

            def quantity(e):
                a = stack(e)
                if not a or self.flow.get("readonly"):
                    return
                value = simpledialog.askinteger(
                    a.name, "Darabszám", initialvalue=a.count, minvalue=1, maxvalue=50000, parent=self
                )
                if value and value != a.count:
                    change_stack(n["bundle"], a.subject, value - a.count, a.role)
                    self.commit()

            table.bind("<Double-1>", quantity)
        elif n["kind"] == "text":
            label(self.script, n["speaker"], 12).pack(anchor="w")
            label(self.script, n["line"], 10, wraplength=214).pack(anchor="w")
            button(self.script, "Szöveg szerkesztése…", self.edit).pack(anchor="w", pady=4)
        else:
            label(self.script, title(n), 13, wraplength=214).pack(anchor="w", pady=(7, 2))
            label(self.script, details(n, self.flow), 10, MUTED, wraplength=214).pack(anchor="w")
            if n["kind"] == "task" and not self.flow.get("readonly"):
                button(self.script, "Feladat szerkesztése…", self.edit).pack(anchor="w", pady=6)
                ref = label(self.script, "↗  Húzd feltételre vagy párhuzamosítóra", 10, COLORS["condition"], cursor="hand2", wraplength=212)
                ref.pack(anchor="w")
                self.dragger.bind(
                    ref, lambda _: Asset("taskref", title(n), origin=self.selected, mission=self.code)
                )
        self.preview_draw()

    def start_preview(self):
        if not self.flow or self.flow.get("readonly"):
            return
        try:
            source = deepcopy(self.studio.source)
            graph = next(g for g in source["missions"] if g["mission"] == self.code)
            materialize(source, graph, self.flow)
        except ValueError as error:
            self.studio.status.set(str(error))
            return
        self.panel_preference = True
        self.place_panels()
        self.panel_tabs.select(self.panel_pages[2])
        self.preview_run = FlowPreview(self.flow)
        self.completed = self.preview_run.completed
        self.preview_refresh()

    def advance(self, port, key=None):
        if self.playing is None:
            return
        try:
            self.preview_run.advance(key or self.playing, port)
        except ValueError as error:
            self.studio.status.set(str(error))
            return
        self.preview_refresh()

    def preview_refresh(self):
        self.playing = next(iter(self.preview_run.active), "end")
        self.selected = self.preview_run.owners.get(self.playing, self.playing)
        self.draw()
        self.panels()

    def expire_preview(self, key):
        self.preview_run.expire(key)
        self.preview_refresh()

    def preview_draw(self):
        box = self.preview
        clear(box)
        header = tk.Frame(box, bg=box["bg"])
        header.pack(fill="x")
        label(header, "Próbajáték", 11, GOLD).pack(side="left")
        if not self.flow.get("readonly"):
            button(header, "Újrakezdés" if self.playing else "▶  Indítás", self.start_preview).pack(
                side="right"
            )
        preview_flow = self.preview_run.flow if self.playing else self.flow
        n = preview_flow["nodes"][self.playing or self.selected]
        body = tk.Frame(box, bg=box["bg"])
        body.pack(fill="both", expand=True, pady=(4, 0))
        if self.playing:
            for key in self.preview_run.deadlines:
                button(body, "Időkeret lejáratása", lambda k=key:self.expire_preview(k)).pack(anchor="w",pady=3)
            if self.preview_run.outcome == "failed":
                label(body,"Sikertelen lezárás · időkeret lejárt",12,DANGER).pack(anchor="w")
                return
        if self.playing and len(self.preview_run.active) > 1:
            label(body, "Egyszerre aktív lépések", 12, GOLD).pack(anchor="w")
            for key in self.preview_run.active:
                active = preview_flow["nodes"][key]
                label(body, title(active), 11, wraplength=214).pack(anchor="w", pady=(5, 0))
                label(body, details(active, preview_flow), 9, MUTED, wraplength=214).pack(anchor="w")
                if active["kind"] in ("text", "dialogue"):
                    for port, answer in zip(ports(active), active.get("answers", [active.get("continue_text", "Tovább")])):
                        button(body, answer, lambda p=port, k=key: self.advance(p, k), wraplength=198, justify="left").pack(anchor="w")
                else:
                    caption = {"task": "Feladat teljesítése", "timer": "Várakozás átlépése",
                               "reward": "Jutalom átvétele"}.get(active["kind"], "Tovább")
                    button(body, caption, lambda k=key: self.advance("next", k)).pack(anchor="w")
            return
        if n["kind"] in ("text", "dialogue"):
            portrait_key = n.get("portrait")
            if portrait_key in self.studio.campaign.images:
                tk.Label(body, image=self.studio.campaign.images[portrait_key], bg=box["bg"]).pack(
                    anchor="w", pady=(0, 4)
                )
            panel = tk.Frame(body, bg=box["bg"])
            panel.pack(fill="both", expand=True)
            label(panel, n["speaker"], 12, GOLD).pack(anchor="w")
            line = label(panel, n["line"], 10, wraplength=330)
            line.pack(anchor="w", fill="x")
            self.dragger.bind(line, lambda _: Asset("phrase", title(n), line=n["line"], speaker=n["speaker"]))
            panel.bind("<Configure>", lambda e: line.configure(wraplength=max(80, e.width - 4)))
            for p, ans in zip(ports(n), n.get("answers", [n.get("continue_text", "Tovább")])):
                if self.playing:
                    button(panel, p + "  " + ans, lambda out=p: self.advance(out), wraplength=198, justify="left").pack(anchor="w")
                else:
                    label(panel, p + "   " + ans, 9, SUCCESS, wraplength=214).pack(anchor="w")
        else:
            label(body, title(n), 14, wraplength=214).pack(anchor="w")
            label(body, details(n, preview_flow), 10, MUTED, wraplength=214).pack(anchor="w", pady=3)
            if self.playing and n["kind"] != "end":
                caption = {
                    "task": "Feladat teljesítése",
                    "timer": "Várakozás átlépése",
                    "reward": "Jutalom átvétele",
                }.get(n["kind"], "Tovább")
                button(body, caption, lambda: self.advance("next")).pack(anchor="w")
