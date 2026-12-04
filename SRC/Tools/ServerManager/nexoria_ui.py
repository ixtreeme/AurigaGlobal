"""Shared Nexoria presentation for the server manager; no persistence logic."""
from PySide6.QtCore import QEvent, QObject, QSize, Qt
from PySide6.QtWidgets import QApplication, QDialog, QDialogButtonBox, QFrame, QLabel, QSizePolicy, QVBoxLayout
from nexoria_lists import STYLE as LIST_STYLE, ListTheme


STYLE = '''
QWidget[nexoria="true"] { background: #0a1626; color: #dce7f3; font-family: "Segoe UI"; font-size: 12px; font-weight: 400; }
QWidget[nexoria="true"] QWidget { background: transparent; }
QDialog[nexoria="true"], QWidget[nexoria="true"] QDialog[nexoria="true"] { background: #0a1626; }
QWidget[nexoria="true"] QLabel, QWidget[nexoria="true"] QCheckBox { background: transparent; }
QWidget[nexoria="true"] QWidget#Sidebar { background: #0d1b2b; border-right: 1px solid #223749; }
QWidget[nexoria="true"] QLabel#Brand { color: #e2f5fc; font-size: 17px; font-weight: 600; letter-spacing: 1px; }
QWidget[nexoria="true"] QLabel#BrandMark { color: #83d8ec; background: #123047; border: 1px solid #376276; border-radius: 5px; font-size: 18px; font-weight: 500; }
QWidget[nexoria="true"] QLabel#Title { color: #edf6fc; font-size: 20px; font-weight: 500; }
QWidget[nexoria="true"] QLabel#SectionTitle { color: #c9dfed; font-size: 13px; font-weight: 500; }
QWidget[nexoria="true"] QLabel#Subtle, QWidget[nexoria="true"] QLabel#FieldHint,
QWidget[nexoria="true"] QLabel#PageDescription { color: #92aabf; font-size: 11px; }
QWidget[nexoria="true"] QLabel#Eyebrow, QWidget[nexoria="true"] QLabel#NxEyebrow,
QWidget[nexoria="true"] QWidget#Card[accent] QLabel#Eyebrow { color: #8eacbf; font-size: 10px; font-weight: 400; letter-spacing: .5px; }
QWidget[nexoria="true"] QLabel#Metric { font-size: 19px; font-weight: 500; }
QWidget[nexoria="true"] QLabel#TargetBadge, QWidget[nexoria="true"] QLabel#SavedBadge { padding: 3px 6px; border-radius: 3px; font-size: 10px; font-weight: 500; }
QWidget[nexoria="true"] QWidget#Card, QWidget[nexoria="true"] QWidget#FormCard,
QWidget[nexoria="true"] QFrame#NxPanel { background: #0e1e30; border: 1px solid #22394d; border-radius: 4px; }
QWidget[nexoria="true"] QWidget#MetricCard { background: #0e1e30; border: none; border-bottom: 1px solid #28465c; border-radius: 3px; }
QWidget[nexoria="true"] QFrame#NxToolbar { background: transparent; border: none; border-bottom: 1px solid #263d50; border-radius: 0; }
QWidget[nexoria="true"] QFrame#NxDialogHeader { background: #102338; border: none; border-bottom: 1px solid #2a455b; border-radius: 3px; }
QWidget[nexoria="true"] QLabel#NxDialogTitle { color: #e2f1fc; font-size: 18px; font-weight: 500; }
QWidget[nexoria="true"] QWidget#NxActions { background: transparent; border: none; border-top: 1px solid #243b4e; border-radius: 0; }
QWidget[nexoria="true"] QLabel#NxCount { background: #132d40; color: #a4ddeb; border: none; border-radius: 3px; padding: 2px 6px; font-size: 11px; }
QWidget[nexoria="true"] QLabel#NxItemPortrait { background: #0c1a2a; color: #85d6e8; border: 1px solid #314d63; border-radius: 5px; font-size: 32px; }
QWidget[nexoria="true"] QPushButton, QWidget[nexoria="true"] QToolButton {
 background: #152c40; color: #d8e8f5; border: 1px solid #36566e; border-radius: 4px;
 padding: 4px 9px; min-height: 16px; font-weight: 400;
}
QWidget[nexoria="true"] QPushButton:hover, QWidget[nexoria="true"] QToolButton:hover { background: #1b384f; border-color: #6094ab; color: #f0f9ff; }
QWidget[nexoria="true"] QPushButton:pressed, QWidget[nexoria="true"] QToolButton:pressed { background: #102236; }
QWidget[nexoria="true"] QPushButton#Quiet { background: transparent; border-color: #2b4359; color: #a8c3d6; }
QWidget[nexoria="true"] QPushButton#QuickLink { padding: 4px 8px; border-color: #2b4359; font-weight: 400; }
QWidget[nexoria="true"] QToolButton#Disclosure { background: transparent; border: none; color: #a8c7d9; padding: 3px 0; text-align: left; }
QWidget[nexoria="true"] QToolButton:checked { background: #193d53; border-color: #528da5; }
QWidget[nexoria="true"] QToolButton#UnsavedChanges { background: #3a3020; color: #e6c88c; border-color: #6c5936; }
QWidget[nexoria="true"] QPushButton#Primary, QWidget[nexoria="true"] QPushButton[nxPrimary="true"] { background: #18415a; border: 1px solid #509ab3; color: #e4f7ff; font-weight: 500; padding: 4px 10px; }
QWidget[nexoria="true"] QPushButton[role="success"], QWidget[nexoria="true"] QPushButton#Primary[role="success"] { background: #163d37; border-color: #3e8273; color: #b6ead9; font-weight: 500; }
QWidget[nexoria="true"] QPushButton[role="reload"] { background: #163348; border-color: #3e768e; color: #b4e0ed; }
QWidget[nexoria="true"] QPushButton[role="warning"], QWidget[nexoria="true"] QPushButton#Primary[role="warning"] { background: #3a3020; border-color: #887047; color: #ead09b; }
QWidget[nexoria="true"] QPushButton[role="danger"], QWidget[nexoria="true"] QPushButton#Primary[role="danger"], QWidget[nexoria="true"] QPushButton#Stop { background: #362331; border-color: #825065; color: #ecc3cf; }
QWidget[nexoria="true"] QPushButton[role="danger"]:hover, QWidget[nexoria="true"] QPushButton#Primary[role="danger"]:hover, QWidget[nexoria="true"] QPushButton#Stop:hover { background: #4a2b3c; border-color: #c17a92; }
QWidget[nexoria="true"] QPushButton:disabled, QWidget[nexoria="true"] QPushButton#Primary:disabled,
QWidget[nexoria="true"] QPushButton[role]:disabled, QWidget[nexoria="true"] QPushButton#Stop:disabled,
QWidget[nexoria="true"] QPushButton#Primary[role]:disabled, QWidget[nexoria="true"] QToolButton:disabled { background: #102132; color: #71879b; border-color: #263d50; }
QWidget[nexoria="true"] QLineEdit, QWidget[nexoria="true"] QPlainTextEdit,
QWidget[nexoria="true"] QComboBox, QWidget[nexoria="true"] QSpinBox, QWidget[nexoria="true"] QDoubleSpinBox {
 background: #0a1828; color: #dceaf5; border: 1px solid #354f66; border-radius: 3px; padding: 4px 7px;
 min-height: 16px; selection-background-color: #24536c;
}
QWidget[nexoria="true"] QPlainTextEdit { font-family: "Consolas"; font-size: 12px; }
QWidget[nexoria="true"] QLineEdit:focus, QWidget[nexoria="true"] QComboBox:focus,
QWidget[nexoria="true"] QSpinBox:focus, QWidget[nexoria="true"] QPushButton:focus,
QWidget[nexoria="true"] QToolButton:focus { border-color: #7ac9e0; }
QWidget[nexoria="true"] QLineEdit[invalid="true"] { border-color: #d9839b; }
QWidget[nexoria="true"] QComboBox QAbstractItemView, QWidget[nexoria="true"] QMenu { background: #102439; color: #dceaf5; border: 1px solid #3b5d75; selection-background-color: #1a435b; }
QWidget[nexoria="true"] QMenu::item { padding: 5px 14px; }
QWidget[nexoria="true"] QMenu::item:selected { background: #1a435b; color: #ffffff; }
QWidget[nexoria="true"] QTableWidget, QWidget[nexoria="true"] QTableView, QWidget[nexoria="true"] QTreeView,
QWidget[nexoria="true"] QListWidget { background: #0b192a; alternate-background-color: #0e2032; color: #dce7f3; border: 1px solid #2a4359; border-radius: 3px; gridline-color: #1e3449; padding: 0; selection-background-color: #19415a; selection-color: #f3fbff; }
QWidget[nexoria="true"] QTableWidget::item:selected, QWidget[nexoria="true"] QTableView::item:selected,
QWidget[nexoria="true"] QTreeView::item:selected, QWidget[nexoria="true"] QListWidget::item:selected { background: #19415a; color: #f3fbff; }
QWidget[nexoria="true"] QListWidget#Categories, QWidget[nexoria="true"] QListWidget#ItemSections { padding: 3px; background: #0d1e30; }
QWidget[nexoria="true"] QListWidget#Categories::item, QWidget[nexoria="true"] QListWidget#ItemSections::item { padding: 5px 7px; margin: 0; border-radius: 2px; }
QWidget[nexoria="true"] QListWidget#Categories::item:selected, QWidget[nexoria="true"] QListWidget#ItemSections::item:selected { background: #193c52; border-left: 2px solid #72c6de; color: #edf9ff; }
QWidget[nexoria="true"] QTableWidget QLineEdit, QWidget[nexoria="true"] QTableWidget QComboBox,
QWidget[nexoria="true"] QTableWidget QSpinBox { margin: 1px; padding: 2px 5px; }
QWidget[nexoria="true"] QHeaderView::section { background: #142a3e; color: #9fbdcf; border: none; border-bottom: 1px solid #304b62; padding: 5px 7px; font-weight: 500; }
QWidget[nexoria="true"] QTabBar::tab { background: transparent; color: #92adbf; padding: 6px 12px; border: none; border-bottom: 2px solid transparent; margin-right: 3px; border-radius: 0; }
QWidget[nexoria="true"] QTabBar::tab:selected { background: #122c40; border-bottom-color: #72c6de; color: #d8f3fb; }
QWidget[nexoria="true"] QTabBar::tab:hover { background: #152d40; color: #e3f7ff; }
QWidget[nexoria="true"] QTabWidget::pane { border: none; padding-top: 6px; }
QWidget[nexoria="true"] QSplitter::handle { background: #21394d; border: none; }
QWidget[nexoria="true"] QScrollBar:vertical { background: #0a1828; width: 9px; margin: 0; }
QWidget[nexoria="true"] QScrollBar::handle:vertical { background: #3d617a; border: none; min-height: 28px; border-radius: 3px; }
QWidget[nexoria="true"] QScrollBar:horizontal { background: #0a1828; height: 9px; margin: 0; }
QWidget[nexoria="true"] QScrollBar::handle:horizontal { background: #3d617a; border: none; min-width: 28px; border-radius: 3px; }
QWidget[nexoria="true"] QDialogButtonBox { border-top: 1px solid #294258; padding-top: 8px; margin-top: 4px; }
QWidget[nexoria="true"] QWidget#Guidance { background: #10283a; border: none; border-left: 2px solid #588da6; border-radius: 2px; }
QWidget[nexoria="true"] QWidget#Guidance QLabel#SectionTitle { font-size: 12px; font-weight: 500; }
QWidget[nexoria="true"] QLabel#GuidanceIcon { font-size: 14px; font-weight: 500; color: #91c9db; }
QWidget[nexoria="true"] QWidget#Guidance[tone="good"] { background: #12302e; border-left-color: #6ab29c; }
QWidget[nexoria="true"] QWidget#Guidance[tone="warning"] { background: #30291f; border-left-color: #d3b174; }
QWidget[nexoria="true"] QWidget#Guidance[tone="danger"] { background: #322330; border-left-color: #d892a8; }
QWidget[nexoria="true"] QCheckBox { padding: 2px; spacing: 5px; }
QWidget[nexoria="true"] QCheckBox#Channel { background: transparent; border: 1px solid transparent; border-radius: 3px; color: #a9c2d4; padding: 3px 5px; }
QWidget[nexoria="true"] QCheckBox#Channel:checked { background: #163b34; border-color: #386e60; color: #b8e3d2; }
QWidget[nexoria="true"] QCheckBox#Channel:disabled { background: transparent; border-color: transparent; color: #71879b; }
QWidget[nexoria="true"] QCheckBox::indicator, QWidget[nexoria="true"] QCheckBox#Channel::indicator { width: 13px; height: 13px; border: 1px solid #5b7a90; border-radius: 2px; background: #102339; }
QWidget[nexoria="true"] QCheckBox#Channel::indicator:checked { background: #317e67; border-color: #74bea6; }
QWidget[nexoria="true"] QProgressBar { background: #102438; border: 1px solid #354f66; border-radius: 3px; color: #a8c5d9; }
QWidget[nexoria="true"] QProgressBar::chunk { background: #3b7d95; border-radius: 2px; }
QWidget[nexoria="true"] QStatusBar { background: #0c1c2d; border-top: 1px solid #22394d; color: #8eaabd; font-size: 11px; }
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


def panel(parent=None, name='NxPanel', margins=(12, 9, 12, 9)):
    frame = QFrame(parent); frame.setObjectName(name)
    layout = QVBoxLayout(frame); layout.setContentsMargins(*margins); layout.setSpacing(6)
    return frame, layout


def action_row(layout):
    """A distinct operation area, keeping the existing button instances/signals."""
    frame, body = panel(name='NxActions', margins=(0, 6, 0, 0))
    layout.setSpacing(6); body.addLayout(layout)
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
