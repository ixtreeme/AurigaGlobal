"""Compact, flat rows retaining the existing Qt models and editors."""
from PySide6.QtCore import QEvent, QObject, QPersistentModelIndex, QRectF, QSize, Qt, QTimer
from PySide6.QtGui import QColor, QPen
from PySide6.QtWidgets import (QAbstractItemView, QHeaderView, QListView, QStyle,
    QStyledItemDelegate, QStyleOptionViewItem, QTableView, QTreeView)


STYLE = '''
QWidget[nexoria="true"] QAbstractItemView[nxCards="true"] {
 background: #0b192a; alternate-background-color: #0e2032; outline: none;
 border: 1px solid #2a4359; border-radius: 3px;
}
QWidget[nexoria="true"] QTableView[nxCards="true"] QLineEdit,
QWidget[nexoria="true"] QTableView[nxCards="true"] QComboBox,
QWidget[nexoria="true"] QTableView[nxCards="true"] QSpinBox,
QWidget[nexoria="true"] QTableView[nxCards="true"] QDoubleSpinBox,
QWidget[nexoria="true"] QTableView[nxCards="true"] QPushButton { margin: 1px 3px; }
'''


class CompactRows(QStyledItemDelegate):
    """Keep each column's delegate responsible for content and editing."""
    def __init__(self, view, original):
        super().__init__(view)
        self.view, self.original = view, original
        original.commitData.connect(self.commitData.emit)
        original.closeEditor.connect(self.closeEditor.emit)
        original.sizeHintChanged.connect(self.sizeHintChanged.emit)

    def sizeHint(self, option, index):
        size = self.original.sizeHint(option, index)
        return QSize(size.width(), max(30, size.height() + 2))

    def content_option(self, option):
        clean = QStyleOptionViewItem(option)
        clean.rect = clean.rect.adjusted(7, 1, -7, -1)
        clean.state &= ~(QStyle.StateFlag.State_Selected | QStyle.StateFlag.State_MouseOver)
        if option.state & QStyle.StateFlag.State_Selected: clean.state &= ~QStyle.StateFlag.State_HasFocus
        clean.features &= ~QStyleOptionViewItem.ViewItemFeature.Alternate
        clean.widget = None
        return clean

    def paint(self, painter, option, index):
        hovered = getattr(self.view, '_nx_hover', QPersistentModelIndex())
        hover = hovered.isValid() and hovered.row() == index.row() and hovered.parent() == index.parent()
        selected = bool(option.state & QStyle.StateFlag.State_Selected)
        color = '#19415a' if selected else '#142e43' if hover else '#0e2032' if index.row() % 2 else '#0b192a'
        painter.save()
        painter.fillRect(option.rect, QColor(color))
        painter.setPen(QPen(QColor('#1e3347'), 1))
        painter.drawLine(option.rect.bottomLeft(), option.rect.bottomRight())
        first = index.column() == 0
        if isinstance(self.view, QTableView):
            header = self.view.horizontalHeader()
            first = index.column() == header.logicalIndexAt(0)
        if selected and first:
            painter.fillRect(option.rect.left(), option.rect.top(), 2, option.rect.height(), QColor('#7bcde3'))
        painter.restore()
        clean = self.content_option(option)
        if self.view.objectName() == 'CoreTable' and index.column() == 3:
            self.paint_status(painter, clean, index)
        else:
            self.original.paint(painter, clean, index)

    def paint_status(self, painter, option, index):
        text = str(index.data() or '').lstrip('●○ ').strip()
        color = index.data(Qt.ItemDataRole.ForegroundRole)
        color = color.color() if hasattr(color, 'color') else QColor('#a3b8c9')
        painter.save()
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(color)
        painter.drawEllipse(QRectF(option.rect.left(), option.rect.center().y() - 3, 6, 6))
        painter.setFont(option.font)
        painter.setPen(color)
        rect = option.rect.adjusted(13, 0, 0, 0)
        painter.drawText(rect, Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter,
            option.fontMetrics.elidedText(text, Qt.TextElideMode.ElideRight, max(0, rect.width())))
        painter.restore()

    def createEditor(self, parent, option, index): return self.original.createEditor(parent, self.content_option(option), index)
    def setEditorData(self, editor, index): self.original.setEditorData(editor, index)
    def setModelData(self, editor, model, index): self.original.setModelData(editor, model, index)
    def updateEditorGeometry(self, editor, option, index): self.original.updateEditorGeometry(editor, self.content_option(option), index)
    def destroyEditor(self, editor, index): self.original.destroyEditor(editor, index)
    def editorEvent(self, event, model, option, index): return self.original.editorEvent(event, model, self.content_option(option), index)
    def helpEvent(self, event, view, option, index): return self.original.helpEvent(event, view, option, index)
    def eventFilter(self, editor, event): return self.original.eventFilter(editor, event)


def configure(view):
    try:
        if view.property('nxCards') or isinstance(view, QHeaderView) or view.objectName() == 'Navigation': return
        wrappers = {}
        def wrap(original):
            if original not in wrappers: wrappers[original] = CompactRows(view, original)
            return wrappers[original]
        default = view.itemDelegate()
        header = view.horizontalHeader() if isinstance(view, QTableView) else view.header() if isinstance(view, QTreeView) else None
        columns = [(column, view.itemDelegateForColumn(column)) for column in range(header.count())] if header is not None else []
        view.setItemDelegate(wrap(default))
        for column, original in columns:
            if original is not None and original is not default: view.setItemDelegateForColumn(column, wrap(original))
        view._nx_delegates = wrappers
        view.setAlternatingRowColors(False); view.setMouseTracking(True)
        view.setVerticalScrollMode(QAbstractItemView.ScrollMode.ScrollPerPixel)
        if isinstance(view, QTableView):
            view.setShowGrid(False)
            header = view.verticalHeader()
            requested = header.defaultSectionSize()
            header.setMinimumSectionSize(26)
            # Explicit tall review/diff rows keep room for multiline content.
            header.setDefaultSectionSize(requested if requested >= 64 else max(30, min(36, requested)))
        view.setProperty('nxCards', True)
        def hover(index):
            previous = getattr(view, '_nx_hover', QPersistentModelIndex())
            if previous == index: return
            view._nx_hover = QPersistentModelIndex(index); view.viewport().update()
        view.entered.connect(hover)
        view.viewportEntered.connect(lambda: hover(view.rootIndex()))
        view.style().unpolish(view); view.style().polish(view); view.viewport().update()
    except RuntimeError:
        # A transient popup can be deleted before its queued Show handler runs.
        return


class ListTheme(QObject):
    def eventFilter(self, widget, event):
        if event.type() == QEvent.Type.Show and isinstance(widget, QAbstractItemView) and not isinstance(widget, QHeaderView):
            parent = widget
            while parent is not None and not parent.property('nexoria'): parent = parent.parentWidget()
            if parent is not None or widget.objectName() == 'NameSearchPopup': QTimer.singleShot(0, lambda: configure(widget))
        elif event.type() == QEvent.Type.Leave and isinstance(widget.parent(), QAbstractItemView):
            view = widget.parent()
            if view.property('nxCards'):
                view._nx_hover = QPersistentModelIndex(); view.viewport().update()
        return False
