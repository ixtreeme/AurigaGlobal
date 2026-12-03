import itertools
import tkinter as tk
from pathlib import Path
from tkinter import messagebox, simpledialog, ttk

from campaign import KINDS, gate, links, place_missing, set_link
from nexoria_theme import ACCENT, BG, BORDER, CARD, FIELD, FONT, MUTED, PANEL, SELECT, TEXT, TITLE, TOOLBAR

INK, GOLD = TEXT, ACCENT
PALETTE = {"main": ("#123647", ACCENT), "side": ("#182e49", "#a0c9ff"), "secret": ("#2b2941", "#d0b1ef")}
ART = Path(__file__).with_name("art")
CARD_W, CARD_H = 170, 58


def label(parent, text, *, size=10, fg=INK, bg=PANEL, serif=False, **kw):
    return tk.Label(parent, text=text, font=(FONT, size, "bold" if serif else "normal"),
                    fg=fg, bg=bg, anchor="w", **kw)


def button(parent, text, command, *, selected=False, **options):
    return tk.Button(parent, text=text, command=command, font=(FONT, 9),
                     padx=7, pady=3, relief="flat", borderwidth=0,
                     bg=SELECT if selected else TOOLBAR, fg=TITLE if selected else TEXT,
                     activebackground=SELECT, activeforeground=TITLE, disabledforeground=MUTED,
                     highlightthickness=1, highlightbackground=BORDER, highlightcolor=ACCENT,
                     takefocus=True, cursor="hand2", **options)


class ScrollPane(tk.Frame):
    """Keep dynamic inspector controls in reach while the graph keeps its own zoom wheel."""

    def __init__(self, parent, bg=PANEL):
        super().__init__(parent, bg=bg)
        self.canvas = tk.Canvas(self, bg=bg, width=1, height=1, highlightthickness=0)
        self.bar = ttk.Scrollbar(self, command=self.canvas.yview)
        self.canvas.configure(yscrollcommand=self.bar.set, yscrollincrement=18)
        self.bar.pack(side="right", fill="y")
        self.canvas.pack(side="left", fill="both", expand=True)
        self.body = tk.Frame(self.canvas, bg=bg, padx=8, pady=8)
        self.window = self.canvas.create_window(0, 0, anchor="nw", window=self.body)
        self.canvas.bind("<Configure>", lambda e: self.canvas.itemconfigure(self.window, width=e.width))
        self.body.bind("<Configure>", lambda _: self.canvas.configure(scrollregion=self.canvas.bbox("all")))
        # Child controls have independent binding tags. Route only events from this
        # pane so navigating a notebook or a list does not also scroll the graph.
        self.top = self.winfo_toplevel()
        self.wheel_binding = self.top.bind("<MouseWheel>", self.wheel, add=True)
        self.focus_binding = self.top.bind("<FocusIn>", self.reveal, add=True)
        self.bind("<Destroy>", self.unbind_parent)

    def contains(self, widget):
        while widget is not None and widget is not self:
            widget = getattr(widget, "master", None)
        return widget is self

    def wheel(self, event):
        if self.contains(event.widget) and not isinstance(event.widget, (ttk.Combobox, tk.Text, tk.Listbox, ttk.Treeview)):
            units = -max(1, abs(event.delta) // 120) if event.delta > 0 else max(1, abs(event.delta) // 120)
            self.canvas.yview_scroll(units, "units")

    def reveal(self, event):
        widget = event.widget
        if not self.contains(widget) or widget in (self, self.canvas, self.bar):
            return
        y = widget.winfo_rooty() - self.body.winfo_rooty()
        top = self.canvas.canvasy(0)
        bottom = top + self.canvas.winfo_height()
        if y < top or y + widget.winfo_height() > bottom:
            start = y if y < top else y + widget.winfo_height() - self.canvas.winfo_height()
            self.canvas.yview_moveto(max(0, start) / max(1, self.body.winfo_height()))

    def unbind_parent(self, event):
        if event.widget is self:
            self.top.unbind("<MouseWheel>", self.wheel_binding)
            self.top.unbind("<FocusIn>", self.focus_binding)


class CampaignView(tk.Frame):
    def __init__(self, parent, studio):
        super().__init__(parent, bg=BG)
        self.studio = studio
        self.act, self.selected, self.edge = 0, None, None
        self.drag = self.wiring = None
        self.images = {p.stem: tk.PhotoImage(file=p) for p in ART.glob("*.png") if not p.stem.startswith("nexoria-")}
        self.header = tk.Frame(self, bg=PANEL)
        self.header.pack(fill="x")
        self.cover = tk.Canvas(self.header, bg=PANEL, width=180, height=1, highlightthickness=0)
        if "panorama" in self.images:
            self.cover.create_image(-20, -23, anchor="nw", image=self.images["panorama"])
        self.header.bind("<Configure>", self.place_cover)
        titles = tk.Frame(self.header, bg=PANEL)
        self.header_titles = titles
        titles.pack(side="left", fill="x", expand=True, padx=12, pady=6)
        self.title = label(titles, "", size=15, fg=TITLE, serif=True, width=1)
        self.title.pack(fill="x")
        self.act_title = label(titles, "", size=9, fg=MUTED, width=1)
        self.act_title.pack(fill="x")
        button(self.header, "Kampány neve…", self.rename_campaign).pack(side="right", padx=8)
        self.acts = tk.Frame(self, bg=PANEL)
        self.acts.pack(fill="x", pady=(1, 5), ipady=3)
        self.body = tk.Frame(self, bg=BG)
        self.body.pack(fill="both", expand=True)
        self.library = tk.Frame(self.body, bg=PANEL, width=285, highlightthickness=1, highlightbackground=BORDER)
        self.library.pack(side="right", fill="y", padx=(5, 0))
        self.library.pack_propagate(False)
        self.tabs = ttk.Notebook(self.library)
        self.tabs.pack(fill="both", expand=True, padx=4, pady=5)
        self.card_tab = ScrollPane(self.tabs)
        cast_tab = ScrollPane(self.tabs)
        scene_tab = ScrollPane(self.tabs)
        for tab, name in ((self.card_tab, "Kártya"), (cast_tab, "Szereplők"), (scene_tab, "Helyszínek")):
            self.tabs.add(tab, text=name)
        self.detail, self.rail, self.scenes = self.card_tab.body, cast_tab.body, scene_tab.body
        self.right = tk.Frame(self.body, bg=BG)
        self.right.pack(side="left", fill="both", expand=True)
        self.graphbar = tk.Frame(self, bg=PANEL)
        self.graphbar.pack(before=self.body, fill="x", pady=(0, 1), ipady=4)
        self.panel_preference = None
        self.panel_button = ttk.Button(self.graphbar, text="Panelek", style="Quiet.TButton", command=self.toggle_panels)
        self.panel_button.pack(side="right", padx=(3, 5))
        self.bind("<Configure>", lambda _: self.place_panels(), add=True)
        label(self.graphbar, "Küldetésfa", size=12, fg=TITLE, serif=True).pack(side="left", padx=8)
        button(self.graphbar, "Új küldetés…", studio.quick_mission).pack(side="right", padx=(3, 5))
        self.unlink_button = button(self.graphbar, "Kapcsolat bontása", self.unlink)
        self.unlink_button.pack(side="right", padx=2)
        frame = tk.Frame(self.right, bg=BORDER)
        frame.pack(fill="both", expand=True)
        self.canvas = tk.Canvas(
            frame,
            bg=BG,
            highlightthickness=1,
            highlightbackground=BORDER,
            takefocus=True,
            width=480,
            height=240,
        )
        hx = ttk.Scrollbar(frame, orient="horizontal", command=self.canvas.xview)
        vy = ttk.Scrollbar(frame, command=self.canvas.yview)
        self.canvas.configure(xscrollcommand=hx.set, yscrollcommand=vy.set)
        frame.rowconfigure(0, weight=1)
        frame.columnconfigure(0, weight=1)
        self.canvas.grid(row=0, column=0, sticky="nsew")
        vy.grid(row=0, column=1, sticky="ns")
        hx.grid(row=1, column=0, sticky="ew")
        for event, action in (
            ("<ButtonPress-1>", self.press),
            ("<B1-Motion>", self.motion),
            ("<ButtonRelease-1>", self.release),
            ("<Double-Button-1>", self.open_card),
            ("<Delete>", lambda _: self.unlink()),
            ("<Left>", lambda _: self.navigate_card(-1)),
            ("<Right>", lambda _: self.navigate_card(1)),
            ("<Return>", lambda _: self.studio.open_details(self.selected) if self.selected in self.shown() else None),
            ("<Escape>", self.cancel_gesture),
        ):
            self.canvas.bind(event, action)
        self.canvas.bind("<MouseWheel>", lambda e: self.canvas.yview_scroll(-int(e.delta / 120), "units"))
        self.canvas.bind(
            "<Shift-MouseWheel>", lambda e: self.canvas.xview_scroll(-int(e.delta / 120), "units")
        )

    def place_cover(self, _=None):
        act = self.board["acts"][self.act] if hasattr(self.studio, "board") else {}
        show = (self.header.winfo_width() >= 710 and "panorama" in self.images
                and any(scene.get("art") in self.images for scene in act.get("scenes", [])))
        if show and not self.cover.winfo_manager():
            self.cover.pack(before=self.header_titles, side="left", fill="y")
        elif not show and self.cover.winfo_manager():
            self.cover.pack_forget()

    def toggle_panels(self):
        self.panel_preference = not self.library.winfo_manager()
        self.place_panels()

    def place_panels(self):
        scale = self.tk.call("tk", "scaling") / (96 / 72)
        self.library.configure(width=round(285 * scale))
        show = self.winfo_width() >= 670 * scale if self.panel_preference is None else self.panel_preference
        if show and not self.library.winfo_manager():
            self.library.pack(before=self.right, side="right", fill="y", padx=(5, 0))
        elif not show and self.library.winfo_manager():
            self.library.pack_forget()
        self.panel_button.configure(text="Panelek ◂" if show else "Panelek ▸")

    def navigate_card(self, direction):
        cards = self.shown()
        if cards:
            keys = sorted(cards, key=lambda k: (cards[k]["x"], cards[k]["y"], k))
            key = keys[(keys.index(self.selected) + direction) % len(keys)] if self.selected in keys else keys[0]
            self.selected, self.edge = key, None
            self.studio.select_mission(key)
            self.tabs.select(self.card_tab)
            self.draw()
            self.details()
            x, y = cards[key]["x"], cards[key]["y"]
            region = self.canvas.bbox("all")
            if region:
                extents = [float(v) for v in self.canvas.cget("scrollregion").split()]
                self.canvas.xview_moveto(max(0, x + CARD_W/2 - self.canvas.winfo_width()/2) / max(1, extents[2]))
                self.canvas.yview_moveto(max(0, y + CARD_H/2 - self.canvas.winfo_height()/2) / max(1, extents[3]))
        return "break"

    @property
    def board(self):
        return self.studio.board

    def graph(self, code):
        return next(g for g in self.studio.source["missions"] if g["mission"] == code)

    def name(self, code):
        binding, texts = self.studio.presentation(self.graph(code))
        return texts[binding["title"]]

    def reset(self):
        self.act, self.selected, self.edge = 0, None, None
        self.drag = self.wiring = None
        self.canvas.xview_moveto(0)
        self.canvas.yview_moveto(0)

    @staticmethod
    def clear(frame):
        for widget in frame.winfo_children():
            widget.destroy()

    def refresh(self):
        place_missing(self.board, self.studio.source, self.act)
        self.title.config(text=self.board["title"])
        act = self.board["acts"][self.act]
        self.act_title.config(text=f"{self.act + 1}. felvonás   ·   {act['name']}")
        self.place_cover()
        self.clear(self.acts)
        label(self.acts, "Felvonás", size=10, fg=MUTED).pack(side="left", padx=(12, 4))
        chooser = ttk.Combobox(self.acts, values=self.act_names(), state="readonly", width=20)
        chooser.current(self.act)
        chooser.pack(side="left", fill="x", expand=True, padx=4)
        chooser.bind("<<ComboboxSelected>>", lambda _: self.choose_act(chooser.current()))
        button(self.acts, "+ Felvonás", self.add_act).pack(side="left", padx=2)
        button(self.acts, "Átnevezés…", self.rename_act).pack(side="left", padx=(2, 8))
        self.clear(self.rail)
        button(self.rail, "+ Szereplő", lambda: self.add_reference("cast")).pack(fill="x", pady=(0, 6))
        for row in act.get("cast", []):
            tile = tk.Frame(self.rail, bg=PANEL)
            tile.pack(fill="x", padx=9, pady=3)
            if row.get("art") in self.images:
                tk.Label(tile, image=self.images[row["art"]], bg=BORDER, padx=1, pady=1).pack(side="left")
            text = tk.Frame(tile, bg=PANEL)
            text.pack(side="left", padx=7)
            label(text, row["name"], fg=GOLD, serif=True, wraplength=115).pack(anchor="w")
            label(text, row.get("role", ""), size=9, fg=MUTED, wraplength=116).pack(anchor="w")
            self.bind_reference(tile,"cast",row)
        self.clear(self.scenes)
        button(self.scenes, "+ Helyszín", lambda: self.add_reference("scenes")).pack(fill="x", pady=(0, 6))
        for row in act.get("scenes", []):
            tile = tk.Frame(self.scenes, bg=CARD, highlightthickness=1, highlightbackground=BORDER)
            tile.pack(fill="x", pady=3)
            if row.get("art") in self.images:
                area = tk.Canvas(tile, height=68, width=1, bg=CARD, highlightthickness=0)
                area.pack(fill="x")
                area.create_image(0, -12, anchor="nw", image=self.images[row["art"]])
            label(tile, row["name"], size=10, bg=CARD, wraplength=216).pack(anchor="w", padx=7, pady=4)
            self.bind_reference(tile, "scene", row)
        self.draw()
        self.details()

    def choose_act(self, index):
        self.reset()
        self.act = index
        self.refresh()

    def bind_reference(self,widget,kind,row):
        from quest_assets import Asset
        asset=Asset(kind,row["name"],subject=row.get("art",""),line=row.get("line",""))
        widget.configure(cursor="hand2")
        self.studio.flow_view.dragger.bind(widget,lambda _:asset)
        for child in widget.winfo_children():
            self.bind_reference(child,kind,row)

    def act_names(self):
        return [f"{i + 1}. {a['name']}" for i, a in enumerate(self.board["acts"])]

    def add_act(self):
        if len(self.board["acts"]) >= 128:
            return
        name = simpledialog.askstring("Új felvonás", "Felvonás neve", parent=self)
        if name and name.strip():
            self.board["acts"].append({"name": name.strip()})
            self.choose_act(len(self.board["acts"]) - 1)
            self.studio.save_layout()

    def rename_campaign(self):
        name = simpledialog.askstring(
            "Kampány", "Kampány neve", initialvalue=self.board["title"], parent=self
        )
        if name and name.strip():
            self.board["title"] = name.strip()
            self.refresh()
            self.studio.save_layout()

    def rename_act(self):
        act = self.board["acts"][self.act]
        name = simpledialog.askstring("Felvonás", "Felvonás neve", initialvalue=act["name"], parent=self)
        if name and name.strip():
            act["name"] = name.strip()
            self.refresh()
            self.studio.save_layout()

    def add_reference(self, section):
        name = simpledialog.askstring(
            "Felvonás", "Szereplő neve" if section == "cast" else "Helyszín neve", parent=self
        )
        if not name or not name.strip():
            return
        role = (
            simpledialog.askstring("Szereplő", "Szerepe a történetben", parent=self)
            if section == "cast"
            else ""
        )
        if role is not None:
            self.board["acts"][self.act].setdefault(section, []).append(
                {"name": name.strip(), "role": role.strip()}
            )
            self.refresh()
            self.studio.save_layout()

    def shown(self):
        return {k: v for k, v in self.board["cards"].items() if v["act"] == self.act}

    @staticmethod
    def arrow_path(cards, a, b):
        left, right = cards[a], cards[b]
        x1, y1 = left["x"] + CARD_W, left["y"] + CARD_H / 2
        x2, y2 = right["x"], right["y"] + CARD_H / 2
        middle = (x1 + x2) / 2
        direct = [(x1, y1), (middle, y1), (middle, y2), (x2, y2)]

        def clear(path):
            for (x, y), (xx, yy) in itertools.pairwise(path):
                for key, card in cards.items():
                    if key in (a, b):
                        continue
                    if (
                        max(x, xx) >= card["x"] - 4
                        and min(x, xx) <= card["x"] + CARD_W + 4
                        and max(y, yy) >= card["y"] - 4
                        and min(y, yy) <= card["y"] + CARD_H + 4
                    ):
                        return False
            return True

        if x2 > x1 and clear(direct):
            return direct
        lanes = sorted(
            {max(5, c["y"] - 16) for c in cards.values()} | {c["y"] + CARD_H + 16 for c in cards.values()},
            key=lambda y: abs(y - y1) + abs(y - y2),
        )
        for y in lanes:
            path = [(x1, y1), (x1 + 14, y1), (x1 + 14, y), (x2 - 14, y), (x2 - 14, y2), (x2, y2)]
            if clear(path):
                return path
        return direct

    def draw(self):
        c = self.canvas
        c.delete("all")
        cards = self.shown()
        for i, (a, b) in enumerate(links(self.studio.source)):
            if a not in cards or b not in cards:
                continue
            path = self.arrow_path(cards, a, b)
            c.create_line(
                *[v for p in path for v in p],
                arrow="last",
                width=3 if self.edge == (a, b) else 2,
                fill=INK if self.edge == (a, b) else PALETTE[cards[b]["kind"]][1],
                tags=(f"wire:{i}",),
            )
        for key, card in cards.items():
            x, y = card["x"], card["y"]
            fill, color = PALETTE[card["kind"]]
            tag = f"node:{key}"
            c.create_rectangle(
                x,
                y,
                x + CARD_W,
                y + CARD_H,
                fill=fill,
                outline=INK if key == self.selected else color,
                width=2 if key == self.selected else 1,
                tags=(tag,),
            )
            c.create_rectangle(x + 1, y + 1, x + 4, y + CARD_H - 1, fill=color, outline="", tags=(tag,))
            c.create_text(
                x + 12,
                y + 10,
                text=KINDS[card["kind"]].upper(),
                font=("Segoe UI", 8),
                anchor="nw",
                fill=color,
                tags=(tag,),
            )
            c.create_text(
                x + 12,
                y + 27,
                text=self.name(key),
                font=(FONT, 10),
                width=CARD_W - 21,
                anchor="nw",
                fill=INK,
                tags=(tag,),
            )
            for px, side in ((x, "in"), (x + CARD_W, "out")):
                cy = y + CARD_H / 2
                c.create_oval(
                    px - 5, cy - 5, px + 5, cy + 5, fill=color, outline=BG, tags=(f"{side}:{key}", tag)
                )
        xmax = max([p["x"] + CARD_W + 35 for p in cards.values()] or [1])
        ymax = max([p["y"] + CARD_H + 25 for p in cards.values()] or [1])
        c.configure(scrollregion=(0, 0, max(xmax, c.winfo_width() - 2), max(ymax, c.winfo_height() - 2)))
        if not cards:
            c.create_text(16, 20, anchor="nw", text="Ebben a felvonásban még nincs küldetés.", fill=MUTED,
                          width=max(100, c.winfo_width() - 34), font=(FONT, 11))
        self.unlink_button.config(state="normal" if self.edge else "disabled")

    def hit(self, x, y):
        for item in reversed(self.canvas.find_overlapping(x - 3, y - 3, x + 3, y + 3)):
            for tag in self.canvas.gettags(item):
                if ":" in tag:
                    return tag.split(":", 1)
        return "", ""

    def point(self, e):
        return self.canvas.canvasx(e.x), self.canvas.canvasy(e.y)

    def press(self, e):
        self.canvas.focus_set()
        x, y = self.point(e)
        kind, key = self.hit(x, y)
        self.drag = self.wiring = self.edge = None
        if kind == "out":
            self.wiring = key
        elif kind in ("node", "in"):
            card = self.board["cards"][key]
            self.drag = (key, x - card["x"], y - card["y"], card["x"], card["y"])
        elif kind == "wire":
            self.edge = links(self.studio.source)[int(key)]
        else:
            self.canvas.scan_mark(e.x, e.y)
        if kind in ("node", "in", "out"):
            self.selected = key
            self.studio.select_mission(key)
            self.tabs.select(self.card_tab)
        self.draw()
        self.details()

    def motion(self, e):
        x, y = self.point(e)
        if self.wiring:
            card = self.board["cards"][self.wiring]
            self.canvas.delete("preview")
            self.canvas.create_line(
                card["x"] + CARD_W,
                card["y"] + CARD_H / 2,
                x,
                y,
                fill=GOLD,
                dash=(4, 3),
                arrow="last",
                tags=("preview",),
            )
        elif self.drag:
            key, dx, dy, _, _ = self.drag
            self.board["cards"][key].update(
                x=min(100000, max(9, round(x - dx))), y=min(100000, max(6, round(y - dy)))
            )
            self.draw()
        elif not self.edge:
            self.canvas.scan_dragto(e.x, e.y, gain=1)

    def release(self, e):
        if self.wiring:
            origin = self.wiring
            self.wiring = None
            self.canvas.delete("preview")
            kind, target = self.hit(*self.point(e))
            if kind in ("in", "node"):
                self.change_link(origin, target)
        if self.drag:
            key, _, _, old_x, old_y = self.drag
            self.drag = None
            card = self.board["cards"][key]
            if (old_x, old_y) != (card["x"], card["y"]):
                self.studio.save_layout()

    def cancel_gesture(self, _=None):
        if self.drag:
            key, _, _, x, y = self.drag
            self.board["cards"][key].update(x=x, y=y)
        self.drag = self.wiring = self.edge = None
        self.draw()
        self.details()

    def change_link(self, a, b, remove=False):
        try:
            affected = set_link(self.studio.source, a, b, remove=remove)
        except ValueError as error:
            messagebox.showerror("Kapcsolat", str(error), parent=self)
            return
        self.edge = None
        self.selected = b
        self.studio.changed(self.graph(b), affected=affected)

    def unlink(self):
        if self.edge:
            self.change_link(*self.edge, remove=True)

    def open_card(self, e):
        kind, key = self.hit(*self.point(e))
        if kind == "node":
            self.drag = self.wiring = None
            self.studio.open_details(key)

    def details(self):
        self.clear(self.detail)
        if self.edge:
            a, b = self.edge
            label(self.detail, self.name(a) + "   →   " + self.name(b), fg=GOLD).pack(
                anchor="w", padx=9, pady=9
            )
            return
        if self.selected not in self.shown():
            label(
                self.detail,
                "A nyíl létrehozásához húzd az egyik kártya jobb oldali pontját a következő kártyára.",
                fg=MUTED,
                wraplength=218,
            ).pack(anchor="w", padx=9, pady=9)
            return
        code = self.selected
        graph = self.graph(code)
        card = self.board["cards"][code]
        intro = tk.Frame(self.detail, bg=PANEL)
        intro.pack(fill="x", padx=8, pady=(6, 2))
        label(intro, self.name(code), size=13, fg=TITLE, serif=True, wraplength=213, justify="left").pack(anchor="w")
        button(intro, "Küldetés szerkesztése", lambda: self.studio.open_details(code)).pack(fill="x", pady=(6, 2))
        row = tk.Frame(self.detail, bg=PANEL)
        row.pack(fill="x", padx=8)
        button(row, "Kapcsolatok…", lambda: self.connections(code)).pack(fill="x", pady=2)
        button(row, "Történeti jegyzet…", lambda: self.note(card)).pack(fill="x", pady=2)
        label(row, "Küldetés típusa", size=9, fg=MUTED).pack(anchor="w", pady=(7, 2))
        kind = ttk.Combobox(row, state="readonly", values=list(KINDS.values()), width=14)
        kind.set(KINDS[card["kind"]])
        kind.pack(fill="x", pady=(0, 4))

        def category(_):
            card["kind"] = next(k for k, v in KINDS.items() if v == kind.get())
            self.draw()
            self.studio.save_layout()

        kind.bind("<<ComboboxSelected>>", category)
        if card.get("scene"):
            label(self.detail,"Helyszín · "+card["scene"],size=10).pack(anchor="w",padx=9)
        if card.get("speaker") and not card.get("line"):
            label(self.detail,"Szereplő · "+card["speaker"],size=10).pack(anchor="w",padx=9)
        if card.get("line"):
            quote_bar = tk.Frame(self.detail, bg=CARD, padx=8, pady=5)
            quote_bar.pack(before=row, fill="x", padx=8, pady=(2, 6))
            speaker = card.get("speaker", "")
            portrait = next((self.images.get(person.get("art"))
                             for person in self.board["acts"][card["act"]].get("cast", [])
                             if person["name"] == speaker), None)
            if portrait:
                tk.Label(quote_bar, image=portrait, bg=CARD).pack(side="left", anchor="n", padx=(0, 6))
            lines = tk.Frame(quote_bar, bg=CARD)
            lines.pack(side="left", fill="x", expand=True)
            if speaker:
                label(lines, speaker, size=10, fg=ACCENT, bg=CARD, serif=True,
                      wraplength=135 if portrait else 196, justify="left").pack(anchor="w")
            quote = label(lines, card["line"], fg=INK, bg=CARD,
                          wraplength=135 if portrait else 196, justify="left")
            quote.pack(fill="x")
            lines.bind("<Configure>", lambda event: quote.configure(wraplength=max(60, event.width - 4)))
            from quest_assets import Asset
            self.studio.flow_view.dragger.bind(quote,lambda _:Asset("phrase",self.name(code),line=card["line"],speaker=card.get("speaker","")))
        parents = [self.name(a) for a, b in links(self.studio.source) if b == code]
        if parents:
            rule = gate(graph)
            lower = tk.Frame(self.detail, bg=PANEL)
            lower.pack(fill="x", padx=9, pady=(2, 4))
            label(lower, "Előfeltétel", size=9, fg=MUTED).pack(anchor="w")
            mode = ttk.Combobox(lower, state="readonly", width=10, values=["Mindegyik", "Bármelyik"])
            mode.set("Mindegyik" if rule["op"] == "all_of" else "Bármelyik")
            mode.pack(fill="x", pady=3)
            label(lower, ", ".join(parents), size=9, fg=MUTED, wraplength=205, justify="left").pack(anchor="w")

            def change_mode(_):
                rule["op"] = "all_of" if mode.get() == "Mindegyik" else "any_of"
                self.studio.changed(graph)

            mode.bind("<<ComboboxSelected>>", change_mode)

    def note(self, card):
        speaker = simpledialog.askstring(
            "Történeti jegyzet", "Beszélő neve", initialvalue=card.get("speaker", ""), parent=self
        )
        if speaker is None:
            return
        line = simpledialog.askstring(
            "Történeti jegyzet", "Párbeszédvázlat", initialvalue=card.get("line", ""), parent=self
        )
        if line is not None:
            card.update(speaker=speaker.strip(), line=line.strip())
            self.details()
            self.studio.save_layout()

    def connections(self, code):
        # This list also exposes incoming connections from other acts and
        # allows authoring the graph using only the keyboard.
        win = tk.Toplevel(self)
        win.title(self.name(code) + " · Kapcsolatok")
        win.transient(self.winfo_toplevel())
        body = ttk.Frame(win, padding=12)
        body.pack(fill="both", expand=True)
        ttk.Label(body, text="A kártya felvonása").pack(anchor="w")
        acts = ttk.Combobox(body, state="readonly", values=self.act_names(), width=50)
        acts.current(self.board["cards"][code]["act"])
        acts.pack(fill="x", pady=(2, 10))
        ttk.Label(body, text="Lehetséges előfeltétel").pack(anchor="w")
        list_frame = ttk.Frame(body)
        list_frame.pack(fill="both", expand=True)
        box = ttk.Treeview(list_frame, columns=("state",), height=8, selectmode="browse")
        box.heading("#0", text="Felvonás és küldetés")
        box.heading("state", text="Kapcsolat")
        box.column("state", width=110, stretch=False)
        scroll = ttk.Scrollbar(list_frame, orient="vertical", command=box.yview)
        box.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        box.pack(side="left", fill="both", expand=True)

        def populate():
            parents = {a for a, b in links(self.studio.source) if b == code}
            active = box.selection()
            box.delete(*box.get_children())
            for other, card in self.board["cards"].items():
                if other != code:
                    act = self.board["acts"][card["act"]]["name"]
                    box.insert(
                        "",
                        "end",
                        iid=other,
                        text=act + "  /  " + self.name(other),
                        values=("Előfeltétel" if other in parents else "—",),
                    )
            if active:
                box.selection_set(active[0])

        populate()

        def move(_):
            self.board["cards"][code]["act"] = acts.current()
            self.choose_act(acts.current())
            self.selected = code
            self.refresh()
            self.studio.save_layout()

        acts.bind("<<ComboboxSelected>>", move)

        def toggle():
            selected = box.selection()
            if selected:
                parent = selected[0]
                self.change_link(parent, code, remove=(parent, code) in links(self.studio.source))
                populate()

        ttk.Button(body, text="Kapcsolat hozzáadása / bontása", command=toggle).pack(anchor="w", pady=(8, 0))

        def remove():
            if messagebox.askyesno(
                "Küldetés kivétele",
                "Kiveszed a küldetést és a hozzá tartozó nyilakat a tervezetből?",
                parent=win,
            ):
                try:
                    self.studio.remove_card(code)
                except ValueError as error:
                    messagebox.showerror("Küldetés kivétele", str(error), parent=win)
                else:
                    win.destroy()

        ttk.Button(body, text="Küldetés kivétele a tervezetből…", style="Danger.TButton", command=remove).pack(
            anchor="w", pady=(6, 0)
        )
        ttk.Button(body, text="Bezárás", command=win.destroy).pack(side="right", pady=(6, 0))
        box.bind("<Return>", lambda _: toggle())
        win.bind("<Escape>", lambda _: win.destroy())
        win.grab_set()
        box.focus_set()
