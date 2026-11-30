"""Shared Nexoria presentation for the server manager; no persistence logic."""
from PySide6.QtCore import QEvent, QObject, QSize, Qt
from PySide6.QtWidgets import QApplication, QDialog, QDialogButtonBox, QFrame, QLabel, QSizePolicy, QVBoxLayout
from nexoria_lists import STYLE as LIST_STYLE, ListTheme


STYLE = '''
QWidget[nexoria="true"] { background: #081426; color: #ddeafa; }
QWidget[nexoria="true"] QWidget { background: transparent; }
QDialog[nexoria="true"], QWidget[nexoria="true"] QDialog[nexoria="true"] { background: #081426; }
QWidget[nexoria="true"] QWidget#Sidebar { background: #0b1b30; border-right: 1px solid #355f7b; }
QWidget[nexoria="true"] QLabel#Brand { color: #d5f7ff; letter-spacing: 2px; }
QWidget[nexoria="true"] QLabel#BrandMark { color: #a5f1ff; background: #143b55; border: 1px solid #74c6df; }
QWidget[nexoria="true"] QLabel#PageDescription { color: #b2c9de; }
QWidget[nexoria="true"] QLabel#Eyebrow { color: #7fe9ff; }
QWidget[nexoria="true"] QWidget#Card[accent] QLabel#Eyebrow { color: #7fe9ff; }
QWidget[nexoria="true"] QStatusBar { background: #0b2035; border-top: 1px solid #355f7b; color: #abc9de; }
QWidget[nexoria="true"] QLabel, QWidget[nexoria="true"] QCheckBox { background: transparent; }
QWidget[nexoria="true"] QWidget#Card, QWidget[nexoria="true"] QWidget#FormCard,
QWidget[nexoria="true"] QFrame#NxPanel {
 background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #10233d,stop:1 #09172c);
 border: 1px solid #355f7b; border-radius: 10px;
}
QWidget[nexoria="true"] QFrame#NxToolbar, QWidget[nexoria="true"] QFrame#NxDialogHeader {
 background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #15344d,stop:1 #0b1a30);
 border: 1px solid #477f99; border-radius: 10px;
}
QWidget[nexoria="true"] QWidget#NxActions {
 background: #0c1d32; border: 1px solid #2b526d; border-radius: 8px;
}
QWidget[nexoria="true"] QLabel#SectionTitle { color: #c8f5ff; font-size: 17px; font-weight: 650; }
QWidget[nexoria="true"] QLabel#Title { color: #f0f8ff; font-size: 23px; }
QWidget[nexoria="true"] QLabel#NxEyebrow { color: #7fe9ff; font-size: 10px; font-weight: 650; letter-spacing: 1px; }
QWidget[nexoria="true"] QLabel#NxDialogTitle { color: #f0f8ff; font-size: 21px; font-weight: 650; }
QWidget[nexoria="true"] QLabel#Subtle, QWidget[nexoria="true"] QLabel#FieldHint { color: #adc4da; }
QWidget[nexoria="true"] QLabel#FieldHint { font-size: 12px; }
QWidget[nexoria="true"] QLabel#NxCount {
 background: #14394c; color: #a9f0ff; border: 1px solid #42788d;
 border-radius: 6px; padding: 4px 10px; font-size: 12px;
}
QWidget[nexoria="true"] QLabel#NxItemPortrait {
 background: #071226; color: #7fe9ff; border: 1px solid #5086a3; border-radius: 12px; font-size: 42px;
}
QWidget[nexoria="true"] QPushButton, QWidget[nexoria="true"] QToolButton {
 background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #20445f,stop:1 #10253e);
 color: #e6f5ff; border: 1px solid #4d7d98; border-radius: 7px;
 padding: 8px 13px; min-height: 18px;
}
QWidget[nexoria="true"] QPushButton:hover, QWidget[nexoria="true"] QToolButton:hover {
 background: #214a64; border-color: #8cefff; color: #ffffff;
}
QWidget[nexoria="true"] QPushButton:pressed, QWidget[nexoria="true"] QToolButton:pressed { background: #0b1c32; }
QWidget[nexoria="true"] QPushButton#Quiet { background: #0d233b; border-color: #365e79; color: #c7e5f5; }
QWidget[nexoria="true"] QPushButton#QuickLink { text-align: left; color: #bdf2ff; border-color: #477b94; }
QWidget[nexoria="true"] QToolButton#Disclosure { background: #0d233b; border: 1px solid #365e79; color: #bdf2ff; text-align: left; padding: 9px 12px; }
QWidget[nexoria="true"] QToolButton:checked { background: #19445e; border-color: #7cdeef; }
QWidget[nexoria="true"] QToolButton#UnsavedChanges { background: #453723; color: #ffe0a0; border-color: #a5874e; }
QWidget[nexoria="true"] QPushButton#Primary, QWidget[nexoria="true"] QPushButton[nxPrimary="true"] {
 background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #22546d,stop:1 #10324f);
 border: 1px solid #7cdeef; color: #f1fcff; font-weight: 650;
}
QWidget[nexoria="true"] QPushButton[role="success"] { background: #153b3e; border-color: #64bbad; color: #c5fff1; }
QWidget[nexoria="true"] QPushButton[role="reload"] { background: #13334b; border-color: #5496ad; color: #b5f2ff; }
QWidget[nexoria="true"] QPushButton[role="warning"] { background: #453723; border-color: #a5874e; color: #ffe0a0; }
QWidget[nexoria="true"] QPushButton[role="danger"], QWidget[nexoria="true"] QPushButton#Stop { background: #3a2033; border-color: #a6677d; color: #ffd0d9; }
QWidget[nexoria="true"] QPushButton[role="danger"]:hover, QWidget[nexoria="true"] QPushButton#Stop:hover { background: #54263b; border-color: #f296ae; }
QWidget[nexoria="true"] QPushButton:disabled, QWidget[nexoria="true"] QPushButton#Primary:disabled,
QWidget[nexoria="true"] QPushButton[role]:disabled, QWidget[nexoria="true"] QPushButton#Stop:disabled, QWidget[nexoria="true"] QToolButton:disabled {
 background: #122033; color: #7f96ad; border-color: #2c435b;
}
QWidget[nexoria="true"] QLineEdit, QWidget[nexoria="true"] QPlainTextEdit,
QWidget[nexoria="true"] QComboBox, QWidget[nexoria="true"] QSpinBox, QWidget[nexoria="true"] QDoubleSpinBox {
 background: #071528; color: #e4f1fc; border: 1px solid #3c6380; border-radius: 6px; padding: 7px 9px;
 selection-background-color: #205473;
}
QWidget[nexoria="true"] QLineEdit { min-height: 18px; }
QWidget[nexoria="true"] QLineEdit:focus, QWidget[nexoria="true"] QComboBox:focus,
QWidget[nexoria="true"] QSpinBox:focus, QWidget[nexoria="true"] QPushButton:focus { border-color: #9aeeff; }
QWidget[nexoria="true"] QLineEdit[invalid="true"] { border-color: #ef899e; }
QWidget[nexoria="true"] QPlainTextEdit { font-family: "Consolas"; font-size: 12px; }
QWidget[nexoria="true"] QComboBox QAbstractItemView, QWidget[nexoria="true"] QMenu {
 background: #10263f; color: #e4f1fc; border: 1px solid #4d7d98; selection-background-color: #205473;
}
QWidget[nexoria="true"] QMenu::item:selected { background: #205473; color: #ffffff; }
QWidget[nexoria="true"] QTableWidget, QWidget[nexoria="true"] QTableView, QWidget[nexoria="true"] QTreeView,
QWidget[nexoria="true"] QListWidget {
 background: #08172b; alternate-background-color: #10243c; color: #e0edf9;
 border: 1px solid #365e7c; border-radius: 7px; gridline-color: #24425d; padding: 0;
 selection-background-color: #1b4b68; selection-color: #ffffff;
}
QWidget[nexoria="true"] QTableWidget::item:selected, QWidget[nexoria="true"] QTableView::item:selected,
QWidget[nexoria="true"] QTreeView::item:selected { background: #1b4b68; color: #ffffff; }
QWidget[nexoria="true"] QListWidget::item:selected { background: #1b4b68; color: #ffffff; }
QWidget[nexoria="true"] QListWidget#Categories { padding: 7px; background: #0a1b30; }
QWidget[nexoria="true"] QListWidget#Categories::item:selected { background: #1b405a; border-left: 3px solid #7fe9ff; }
QWidget[nexoria="true"] QTableWidget QLineEdit, QWidget[nexoria="true"] QTableWidget QComboBox,
QWidget[nexoria="true"] QTableWidget QSpinBox { margin: 2px; padding: 5px 7px; }
QWidget[nexoria="true"] QHeaderView::section {
 background: #17324e; color: #c5f1ff; border: none; border-bottom: 1px solid #54839d;
 padding: 9px 10px; font-weight: 600;
}
QWidget[nexoria="true"] QListWidget#ItemSections { padding: 8px; background: #0a1b30; }
QWidget[nexoria="true"] QListWidget#ItemSections::item { padding: 10px; margin: 2px 0; border-radius: 6px; }
QWidget[nexoria="true"] QListWidget#ItemSections::item:selected {
 background: #1b405a; border-left: 3px solid #7fe9ff; color: #ffffff;
}
QWidget[nexoria="true"] QTabBar::tab { background: #0d2139; color: #adc6dc; padding: 10px 18px; border: 1px solid #315775; margin-right: 5px; border-radius: 6px; }
QWidget[nexoria="true"] QTabBar::tab:selected { background: #193f59; border-color: #80d9ed; color: #ecfcff; }
QWidget[nexoria="true"] QTabBar::tab:hover { background: #20455e; color: #ffffff; }
QWidget[nexoria="true"] QTabWidget::pane { border: none; padding-top: 10px; }
QWidget[nexoria="true"] QSplitter::handle { background: #17334b; border: 1px solid #315b74; border-radius: 3px; }
QWidget[nexoria="true"] QScrollBar:vertical { background: #07172a; width: 12px; margin: 2px; }
QWidget[nexoria="true"] QScrollBar::handle:vertical { background: #467b98; border: 1px solid #76b2c8; min-height: 32px; border-radius: 4px; }
QWidget[nexoria="true"] QScrollBar:horizontal { background: #07172a; height: 12px; margin: 2px; }
QWidget[nexoria="true"] QScrollBar::handle:horizontal { background: #467b98; border: 1px solid #76b2c8; min-width: 32px; border-radius: 4px; }
QWidget[nexoria="true"] QDialogButtonBox { border-top: 1px solid #315670; padding-top: 12px; margin-top: 6px; }
QWidget[nexoria="true"] QWidget#Guidance { background: #102a42; border: 1px solid #477f99; border-left: 4px solid #7fe9ff; }
QWidget[nexoria="true"] QWidget#Guidance[tone="good"] { background: #102e32; border-color: #497e79; border-left-color: #78d4c4; }
QWidget[nexoria="true"] QWidget#Guidance[tone="warning"] { background: #302a21; border-color: #8f784b; border-left-color: #e9c27d; }
QWidget[nexoria="true"] QWidget#Guidance[tone="danger"] { background: #312333; border-color: #985f76; border-left-color: #eba2bb; }
QWidget[nexoria="true"] QCheckBox#Channel { background: #10263f; border: 1px solid #3c6380; color: #c7e5f5; }
QWidget[nexoria="true"] QCheckBox#Channel:checked { background: #16483f; border-color: #70bba9; color: #c5fff1; }
QWidget[nexoria="true"] QCheckBox#Channel:disabled { background: #122033; border-color: #2c435b; color: #7f96ad; }
QWidget[nexoria="true"] QCheckBox::indicator:unchecked { width: 15px; height: 15px; border: 1px solid #6a98ad; border-radius: 3px; background: #10263f; }
QWidget[nexoria="true"] QCheckBox::indicator:unchecked:hover { border-color: #a5f1ff; }
QWidget[nexoria="true"] QProgressBar { background: #0b2035; border: 1px solid #3c6380; color: #c7e5f5; }
QWidget[nexoria="true"] QProgressBar::chunk { background: #39849e; }
'''
STYLE += LIST_STYLE


class ToolbarTitle(QLabel):
    """Keep actions reachable on small desktops; the page heading stays visible."""
    def __init__(self, text):
        super().__init__(text); self.full_text = text; self.setToolTip(text)
        self.setObjectName('SectionTitle')
        self.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)

    def minimumSizeHint(self): return QSize(0, super().minimumSizeHint().height())

    def resizeEvent(self, event):
        super().resizeEvent(event)
        self.setText(self.fontMetrics().elidedText(self.full_text, Qt.TextElideMode.ElideRight, self.width()))


def panel(parent=None, name='NxPanel', margins=(16, 14, 16, 14)):
    frame = QFrame(parent); frame.setObjectName(name)
    layout = QVBoxLayout(frame); layout.setContentsMargins(*margins); layout.setSpacing(10)
    return frame, layout


def action_row(layout):
    """A distinct operation area, keeping the existing button instances/signals."""
    frame, body = panel(name='NxActions', margins=(12, 10, 12, 10))
    layout.setSpacing(10); body.addLayout(layout)
    return frame


def section(layout, title):
    frame, body = panel()
    heading = QLabel(title); heading.setObjectName('SectionTitle'); body.addWidget(heading)
    layout.addWidget(frame)
    return body


def scope(widget):
    widget.setProperty('nexoria', True)
    widget.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
    app = QApplication.instance()
    if app is not None and not hasattr(app, '_nexoria_dialogs'):
        app._nexoria_dialogs = _DialogTheme(app)
        app.installEventFilter(app._nexoria_dialogs)
        app._nexoria_lists = ListTheme(app)
        app.installEventFilter(app._nexoria_lists)


class _DialogTheme(QObject):
    def eventFilter(self, widget, event):
        if event.type() != QEvent.Type.Show or not isinstance(widget, QDialog): return False
        parent = widget.parentWidget()
        while parent is not None and not parent.property('nexoria'): parent = parent.parentWidget()
        if parent is None or widget.property('nexoria'): return False
        scope(widget)
        # Native OS title bars and dialog acceptance remain under Qt's control.
        layout = widget.layout()
        if widget.width() >= 700 and widget.height() >= 480 and isinstance(layout, QVBoxLayout):
            header, body = panel(name='NxDialogHeader', margins=(16, 10, 16, 10))
            brand = QLabel('NEXORIA  /  SZERVERKEZELŐ'); brand.setObjectName('NxEyebrow'); body.addWidget(brand)
            first = layout.itemAt(0).widget() if layout.count() else None
            if isinstance(first, QLabel) and first.objectName() == 'Title' and first.text() == widget.windowTitle():
                layout.removeWidget(first); title = first
            else: title = QLabel(widget.windowTitle())
            title.setObjectName('NxDialogTitle'); title.setWordWrap(True); body.addWidget(title)
            layout.insertWidget(0, header)
        for box in widget.findChildren(QDialogButtonBox):
            for button in box.buttons():
                role = box.buttonRole(button)
                if role in (QDialogButtonBox.ButtonRole.AcceptRole, QDialogButtonBox.ButtonRole.YesRole): button.setProperty('nxPrimary', True)
                elif role == QDialogButtonBox.ButtonRole.DestructiveRole: button.setProperty('role', 'danger')
        widget.setStyleSheet(STYLE)
        return False
