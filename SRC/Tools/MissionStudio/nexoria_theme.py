"""Nexoria's desktop palette, interactive states and modal form layout for Tk."""
from pathlib import Path
import sys
import tkinter as tk
from tkinter import font, simpledialog, ttk


BG, PANEL, CARD = "#081426", "#0b1b30", "#10263d"
FIELD, TOOLBAR, BORDER = "#08182a", "#15344d", "#355f7b"
ACCENT, TEXT, TITLE, MUTED = "#7fe9ff", "#ddeafa", "#f0f8ff", "#abc4d8"
SELECT, DANGER, SUCCESS, WARNING = "#19445e", "#f9b9c9", "#93e5d1", "#f3d396"
FONT = "Segoe UI"
DISABLED, HOVER = "#879db2", "#214a64"


def brand_logo(parent, width=120):
    art = Path(__file__).with_name("art")
    if width == 120:
        return tk.PhotoImage(master=parent, file=art / "nexoria-logo-120.png")
    original = tk.PhotoImage(master=parent, file=art / "nexoria-logo.png")
    return original.subsample(max(1, round(original.width() / width)))


def _caption(event):
    if sys.platform != "win32" or not isinstance(event.widget, (tk.Tk, tk.Toplevel)):
        return
    import ctypes
    # Tk uses a separate outer HWND for the native title bar.
    hwnd = ctypes.windll.user32.GetParent(event.widget.winfo_id())
    if hwnd:
        for attribute, value in ((20, 1), (35, 0x261408), (36, 0xfff8f0)):
            color = ctypes.c_int(value)
            ctypes.windll.dwmapi.DwmSetWindowAttribute(hwnd, attribute, ctypes.byref(color), ctypes.sizeof(color))


def _menu_indicator(root, style):
    # The clam indicator expands to fill the button height on Windows.
    # A point-sized chevron keeps the target large and the icon proportional.
    if "Nexoria.menuarrow" not in style.element_names():
        half = max(3, round(root.winfo_fpixels("3p")))
        stroke = max(1, round(root.winfo_fpixels("1.2p")))
        gap = max(3, round(root.winfo_fpixels("4p")))
        images = []
        for color in (MUTED, ACCENT, DISABLED):
            image = tk.PhotoImage(master=root, width=gap + 2 * half + 1, height=half + stroke)
            for x in range(2 * half + 1):
                y = half - abs(x - half)
                image.put(color, to=(gap + x, y, gap + x + 1, y + stroke))
            images.append(image)
        root._nexoria_menu_arrows = images
        style.element_create("Nexoria.menuarrow", "image", images[0], ("disabled", images[2]),
                             ("active", images[1]), ("focus", images[1]))
    style.layout("TMenubutton", [("Menubutton.border", {"sticky": "nswe", "children": [
        ("Menubutton.focus", {"sticky": "nswe", "children": [
            ("Menubutton.padding", {"sticky": "nswe", "children": [
                ("Nexoria.menuarrow", {"side": "right", "sticky": ""}),
                ("Menubutton.label", {"side": "left", "sticky": "w"})]})]})]})])
    style.configure("TMenubutton", width=0, relief="flat")


def install(root):
    """Install before constructing views. A separate Tk interpreter owns each theme."""
    for name in ("TkDefaultFont", "TkTextFont", "TkMenuFont", "TkHeadingFont"):
        font.nametofont(name, root=root).configure(family=FONT, size=10)
    root.configure(background=BG)
    if sys.platform == "win32":
        icon = Path(__file__).with_name("art") / "nexoria.ico"
        if icon.is_file():
            root.iconbitmap(default=str(icon))
    options = {
        "*background": PANEL, "*foreground": TEXT,
        "*activeBackground": HOVER, "*activeForeground": TITLE,
        "*disabledForeground": DISABLED, "*highlightBackground": BORDER, "*highlightColor": ACCENT,
        "*selectBackground": SELECT, "*selectForeground": TITLE, "*insertBackground": ACCENT,
        "*Button.background": TOOLBAR, "*Button.relief": "flat", "*Button.borderWidth": 1,
        "*Entry.background": FIELD, "*Text.background": FIELD, "*Listbox.background": FIELD,
        "*Text.font": "TkTextFont", "*Text.relief": "flat", "*Text.highlightThickness": 1,
        "*Text.padX": 5, "*Text.padY": 4,
        "*Entry.highlightThickness": 1, "*Listbox.relief": "flat", "*Listbox.highlightThickness": 1,
        "*Listbox.borderWidth": 0, "*Listbox.selectBorderWidth": 0, "*Listbox.activeStyle": "dotbox",
        "*Checkbutton.selectColor": SELECT, "*Radiobutton.selectColor": SELECT,
        "*Menu.background": CARD, "*Menu.activeBackground": SELECT, "*Menu.activeForeground": TITLE,
        "*TCombobox*Listbox.background": FIELD, "*TCombobox*Listbox.foreground": TEXT,
        "*TCombobox*Listbox.selectBackground": SELECT, "*TCombobox*Listbox.selectForeground": TITLE,
    }
    for pattern, value in options.items():
        root.option_add(pattern, value)
    style = ttk.Style(root)
    style.theme_use("clam")
    style.configure(".", font="TkDefaultFont", background=PANEL, foreground=TEXT, fieldbackground=FIELD,
                    bordercolor=BORDER, darkcolor=PANEL, lightcolor=PANEL, focuscolor=ACCENT,
                    troughcolor=BG, selectbackground=SELECT, selectforeground=TITLE, arrowsize=13)
    style.configure("TFrame", background=PANEL)
    style.configure("TLabel", background=PANEL, foreground=TEXT)
    style.configure("Muted.TLabel", foreground=MUTED)
    style.configure("Heading.TLabel", foreground=TITLE, font=(FONT, 17, "bold"))
    style.configure("Section.TLabel", foreground=ACCENT, font=(FONT, 11, "bold"))
    style.configure("TLabelframe", background=PANEL, bordercolor=BORDER, relief="solid", borderwidth=1)
    style.configure("TLabelframe.Label", foreground="#c8f5ff", font=(FONT, 10, "bold"))
    for name, normal, edge, ink, hover in (
            ("TButton", "#17354c", "#49738d", TEXT, HOVER),
            ("TMenubutton", "#17354c", "#49738d", TEXT, HOVER),
            ("Primary.TButton", "#17465e", "#65bfd5", TITLE, "#235b73"),
            ("Quiet.TButton", "#10263d", BORDER, "#cee4f3", HOVER),
            ("Danger.TButton", "#382335", "#8e5e75", DANGER, "#522b42")):
        style.configure(name, background=normal, foreground=ink, bordercolor=edge, lightcolor=normal,
                        darkcolor=normal, padding=(9, 4), borderwidth=1,
                        font=(FONT, 10, "bold") if name == "Primary.TButton" else "TkDefaultFont")
        style.map(name, foreground=[("disabled", DISABLED), ("active", TITLE)],
                  bordercolor=[("disabled", "#30445a"), ("focus", ACCENT), ("active", "#82c9de")],
                  **{k: [("disabled", "#152335"), ("pressed", BG), ("active", hover)]
                     for k in ("background", "lightcolor", "darkcolor")})
    _menu_indicator(root, style)
    for name in ("TEntry", "TCombobox", "TSpinbox"):
        style.configure(name, background=TOOLBAR, fieldbackground=FIELD, foreground=TEXT, insertcolor=ACCENT,
                        bordercolor=BORDER, lightcolor=FIELD, darkcolor=FIELD, arrowcolor=TEXT, padding=4)
        style.map(name, foreground=[("disabled", DISABLED), ("readonly", TEXT)],
                  fieldbackground=[("disabled", "#152335"), ("readonly", FIELD)],
                  background=[("disabled", "#152335"), ("active", HOVER), ("readonly", TOOLBAR)],
                  bordercolor=[("focus", ACCENT), ("active", "#5289a3")], arrowcolor=[("disabled", DISABLED)])
    for name in ("TCheckbutton", "TRadiobutton"):
        style.configure(name, background=PANEL, foreground=TEXT, indicatorbackground=FIELD,
                        indicatorforeground=TITLE, indicatorcolor=FIELD, bordercolor="#6c96ac", padding=3)
        style.map(name, foreground=[("disabled", DISABLED)], background=[("active", CARD)],
                  indicatorbackground=[("selected", SELECT)], indicatorcolor=[("selected", ACCENT)],
                  bordercolor=[("focus", ACCENT), ("active", ACCENT)])
    style.configure("Treeview", background=FIELD, fieldbackground=FIELD, foreground=TEXT, borderwidth=1,
                    rowheight=font.nametofont("TkDefaultFont", root=root).metrics("linespace") + 8)
    style.map("Treeview", background=[("selected", SELECT)], foreground=[("selected", TITLE)],
              bordercolor=[("focus", ACCENT)])
    style.configure("Treeview.Heading", foreground="#d1f6ff", background=TOOLBAR, relief="flat",
                    font=(FONT, 10, "bold"), padding=(6, 4), lightcolor=TOOLBAR, darkcolor=TOOLBAR)
    style.map("Treeview.Heading", background=[("active", HOVER)])
    style.configure("TNotebook", background=BG, borderwidth=0, bordercolor=BORDER,
                    lightcolor=BG, darkcolor=BG, tabmargins=0)
    style.configure("TNotebook.Tab", background=PANEL, foreground=MUTED, padding=(9, 5),
                    lightcolor=PANEL, darkcolor=PANEL, bordercolor=BORDER)
    style.map("TNotebook.Tab", background=[("selected", SELECT), ("active", HOVER)],
              lightcolor=[("selected", SELECT), ("active", HOVER), ("!selected", PANEL)],
              darkcolor=[("selected", SELECT), ("active", HOVER)], padding=[],
              foreground=[("selected", TITLE)], bordercolor=[("focus", ACCENT), ("selected", "#5ba2b9")])
    style.configure("TScrollbar", background="#416981", troughcolor=BG, lightcolor="#416981",
                    darkcolor="#416981", bordercolor=PANEL, arrowcolor=TEXT, arrowsize=12)
    style.map("TScrollbar", **{k: [("pressed", "#6db1c5"), ("active", "#52869e")]
                               for k in ("background", "lightcolor", "darkcolor")})
    style.configure("TSeparator", background=BORDER)
    style.configure("TPanedwindow", background=BG, sashwidth=7)
    style.configure("Sash", sashthickness=7, background=BORDER, gripcount=0)
    style.configure("TProgressbar", background="#39849e", troughcolor=FIELD)
    root.bind_all("<Map>", _caption, add="+")


class Dialog(simpledialog.Dialog):
    """Modal form with a fixed action footer and a viewport for overlong forms."""
    accept_text = "Rendben"

    def __init__(self, parent, title=None):
        tk.Toplevel.__init__(self, parent)
        self.withdraw()
        self.parent, self.result = parent, None
        previous_grab = self.grab_current()
        if parent.winfo_viewable():
            self.transient(parent.winfo_toplevel())
        self.title(title or "")
        self.configure(background=PANEL)
        self.protocol("WM_DELETE_WINDOW", self.cancel)
        area = ttk.Frame(self)
        area.columnconfigure(0, weight=1)
        area.rowconfigure(0, weight=1)
        self.viewport = tk.Canvas(area, background=PANEL, highlightthickness=0, borderwidth=0,
                                  width=1, height=1, takefocus=0)
        self.viewport.grid(row=0, column=0, sticky="nsew")
        self.horizontal = ttk.Scrollbar(area, orient="horizontal", command=self.viewport.xview)
        self.vertical = ttk.Scrollbar(area, orient="vertical", command=self.viewport.yview)
        self.viewport.configure(xscrollcommand=self.horizontal.set, yscrollcommand=self.vertical.set)
        self.form = ttk.Frame(self.viewport, padding=(4, 2))
        self.form_id = self.viewport.create_window(0, 0, anchor="nw", window=self.form)
        self.initial_focus = self.body(self.form) or self
        self.buttonbox()
        area.pack(side="top", fill="both", expand=True, padx=10, pady=(10, 4))
        self.update_idletasks()
        owner = parent.winfo_toplevel()
        max_w = max(340, min(owner.winfo_screenwidth() - 34, owner.winfo_width() - 28
                             if owner.winfo_viewable() else owner.winfo_screenwidth()))
        max_h = max(270, min(owner.winfo_screenheight() - 100, owner.winfo_height() - 32
                             if owner.winfo_viewable() else owner.winfo_screenheight()))
        # Leave space for the titlebar, footer and scrollbar without expanding the whole window.
        width = min(max_w, max(self.form.winfo_reqwidth() + 42, self.winfo_reqwidth(), 350))
        height = min(max_h, self.form.winfo_reqheight() + self.winfo_reqheight() + 5)
        self._room = (max_w, max_h)
        self._natural_size = (self.form.winfo_reqwidth(), self.form.winfo_reqheight())
        self.viewport.configure(width=max(1, width - 20), height=max(1, height - self.winfo_reqheight()))
        self.minsize(min(width, 340), min(height, 200))
        self._layout_pending = None
        self.form.bind("<Configure>", self._schedule_layout)
        self.viewport.bind("<Configure>", self._schedule_layout)
        self.bind("<FocusIn>", self._show_focus, add="+")
        self.bind("<MouseWheel>", self._wheel, add="+")
        simpledialog._place_window(self, owner)
        self.initial_focus.focus_set()
        self.wait_visibility()
        self.grab_set()
        try:
            self.wait_window(self)
        finally:
            if previous_grab and previous_grab.winfo_exists():
                previous_grab.grab_set()

    def _schedule_layout(self, _event):
        if self._layout_pending is None:
            self._layout_pending = self.after_idle(self._layout)

    def _layout(self):
        self._layout_pending = None
        natural_w, natural_h = self.form.winfo_reqwidth(), self.form.winfo_reqheight()
        if self._natural_size != (natural_w, natural_h) and self.winfo_viewable():
            # Opening extra fields (e.g. the dungeon template) uses spare space before scrolling.
            max_w, max_h = self._room
            width, height = self.winfo_width(), self.winfo_height()
            grow_w = max(0, min(max_w - width, natural_w - self.viewport.winfo_width()))
            grow_h = max(0, min(max_h - height, natural_h - self.viewport.winfo_height(),
                                self.winfo_vrooty() + self.winfo_vrootheight() - self.winfo_rooty() - height - 38))
            if grow_w or grow_h:
                self.geometry(f"{width + grow_w}x{height + grow_h}")
            self._natural_size = (natural_w, natural_h)
        self.viewport.itemconfigure(self.form_id, width=max(natural_w, self.viewport.winfo_width()))
        self.viewport.configure(scrollregion=self.viewport.bbox(self.form_id))
        if natural_w > self.viewport.winfo_width():
            self.horizontal.grid(row=1, column=0, sticky="ew")
        else:
            self.horizontal.grid_remove()
        if natural_h > self.viewport.winfo_height():
            self.vertical.grid(row=0, column=1, sticky="ns")
        else:
            self.vertical.grid_remove()

    def _wheel(self, event):
        widget = self.winfo_containing(event.x_root, event.y_root)
        if not widget or widget.winfo_toplevel() != self or widget.winfo_class() in (
                "Text", "Listbox", "Treeview", "TCombobox", "TSpinbox"):
            return
        if self.vertical.winfo_ismapped():
            self.viewport.yview_scroll(-max(1, abs(event.delta) // 120) if event.delta > 0 else
                                       max(1, abs(event.delta) // 120), "units")
            return "break"

    def _show_focus(self, event):
        widget = event.widget
        if not str(widget).startswith(str(self.form) + ".") or not self.winfo_viewable():
            return
        for dimension, scrollbar, scroll, start, size, visible in (
                ("y", self.vertical, self.viewport.yview_moveto, self.viewport.canvasy(0),
                 self.form.winfo_height(), self.viewport.winfo_height()),
                ("x", self.horizontal, self.viewport.xview_moveto, self.viewport.canvasx(0),
                 self.form.winfo_width(), self.viewport.winfo_width())):
            if scrollbar.winfo_ismapped():
                pos = getattr(widget, "winfo_root" + dimension)() - getattr(self.form, "winfo_root" + dimension)()
                length = widget.winfo_height() if dimension == "y" else widget.winfo_width()
                if pos < start:
                    scroll(max(0, pos - 4) / max(1, size))
                elif pos + length > start + visible:
                    scroll(max(0, min(pos, pos + length - visible + 4)) / max(1, size))

    def buttonbox(self):
        actions = ttk.Frame(self, padding=(12, 8))
        actions.pack(side="bottom", fill="x")
        ttk.Separator(self).pack(side="bottom", fill="x")
        ttk.Button(actions, text=self.accept_text, style="Primary.TButton", command=self.ok).pack(side="right")
        ttk.Button(actions, text="Mégse", style="Quiet.TButton", command=self.cancel).pack(side="right", padx=(0, 6))
        self.bind("<Escape>", self.cancel)
        self.bind("<Control-Return>", self.ok)
        self.bind("<Return>", self._enter)

    def _enter(self, event):
        if event.widget.winfo_class() not in ("Text", "TButton", "Button", "TCombobox"):
            return self.ok()

    def destroy(self):
        pending = getattr(self, "_layout_pending", None)
        if pending is not None:
            self.after_cancel(pending)
        super().destroy()
