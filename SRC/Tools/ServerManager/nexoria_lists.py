"""Separated row surfaces, retaining the existing Qt models and editors."""
from PySide6.QtCore import QEvent, QObject, QPersistentModelIndex, QRectF, QSize, Qt, QTimer
from PySide6.QtGui import QColor, QFont, QLinearGradient, QPainter, QPen
from PySide6.QtWidgets import (QAbstractItemView, QHeaderView, QListView, QStyle,
    QStyledItemDelegate, QStyleOptionViewItem, QTableView, QTreeView)


STYLE = '''
QWidget[nexoria="true"] QAbstractItemView[nxCards="true"] {
 background: #061222; alternate-background-color: #061222; outline: none;
 border: 1px solid #355f7b; border-radius: 10px;
}
QWidget[nexoria="true"] QTableView[nxCards="true"] QLineEdit,
QWidget[nexoria="true"] QTableView[nxCards="true"] QComboBox,
QWidget[nexoria="true"] QTableView[nxCards="true"] QSpinBox,
QWidget[nexoria="true"] QTableView[nxCards="true"] QDoubleSpinBox,
QWidget[nexoria="true"] QTableView[nxCards="true"] QPushButton { margin: 7px 5px; }
'''


class RowCards(QStyledItemDelegate):
    """Decorate an existing delegate without replacing its editing behavior."""
    def __init__(self, view, original):
        super().__init__(view)
        self.view, self.original = view, original
        original.commitData.connect(self.commitData.emit)
        original.closeEditor.connect(self.closeEditor.emit)
        original.sizeHintChanged.connect(self.sizeHintChanged.emit)

    def sizeHint(self, option, index):
        size = self.original.sizeHint(option, index)
        return QSize(size.width(), max(56, size.height()))

    def content_option(self, option):
        clean = QStyleOptionViewItem(option)
        clean.rect = clean.rect.adjusted(12, 5, -12, -5)
        # Our surface owns the background. Native text, icons, check states and
        # model foreground roles remain with the original delegate.
        clean.state &= ~(QStyle.StateFlag.State_Selected | QStyle.StateFlag.State_MouseOver)
        if option.state & QStyle.StateFlag.State_Selected: clean.state &= ~QStyle.StateFlag.State_HasFocus
        clean.features &= ~QStyleOptionViewItem.ViewItemFeature.Alternate
        clean.widget = None
        return clean

    def row_rect(self, option, index):
        if isinstance(self.view, QListView): return QRectF(option.rect).adjusted(5, 4, -5, -4)
        header = self.view.horizontalHeader() if isinstance(self.view, QTableView) else self.view.header()
        columns = [header.logicalIndex(i) for i in range(header.count()) if not header.isSectionHidden(header.logicalIndex(i))]
        if not columns: return QRectF(option.rect).adjusted(5, 4, -5, -4)
        first = self.view.visualRect(index.sibling(index.row(), columns[0]))
        last = self.view.visualRect(index.sibling(index.row(), columns[-1]))
        left, right = max(0, first.left()) + 5, min(self.view.viewport().width(), last.right() + 1) - 5
        return QRectF(left, option.rect.top() + 4, max(0, right - left), option.rect.height() - 8)

    def paint(self, painter, option, index):
        rect = self.row_rect(option, index)
        hovered = getattr(self.view, '_nx_hover', QPersistentModelIndex())
        hover = hovered.isValid() and hovered.row() == index.row() and hovered.parent() == index.parent()
        selected = bool(option.state & QStyle.StateFlag.State_Selected)
        painter.save(); painter.setClipRect(option.rect); painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        gradient = QLinearGradient(rect.topLeft(), rect.bottomLeft())
        gradient.setColorAt(0, QColor('#20506a' if selected else '#183a51' if hover else '#122c43'))
        gradient.setColorAt(1, QColor('#123b54' if selected else '#102a40' if hover else '#0b1d31'))
        painter.setBrush(gradient)
        painter.setPen(QPen(QColor('#8deeff' if selected else '#6097b1' if hover else '#355d76'), 1.5 if selected else 1))
        painter.drawRoundedRect(rect.adjusted(.75, .75, -.75, -.75), 7, 7)
        if selected:
            painter.setPen(QPen(QColor('#96f2ff'), 3, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
            painter.drawLine(rect.left() + 2, rect.top() + 10, rect.left() + 2, rect.bottom() - 10)
        if not isinstance(self.view, QListView) and option.rect.right() < rect.right() - 3:
            painter.setPen(QPen(QColor('#2a4b63'), 1))
            painter.drawLine(option.rect.right(), rect.top() + 10, option.rect.right(), rect.bottom() - 10)
        painter.restore()
        clean = self.content_option(option)
        if self.view.objectName() == 'CoreTable' and index.column() == 3:
            self.paint_status(painter, clean, index)
        else:
            if index.column() == 0 and not isinstance(self.view, QListView): clean.font.setWeight(QFont.Weight.DemiBold)
            self.original.paint(painter, clean, index)

    def paint_status(self, painter, option, index):
        text = str(index.data() or '').removeprefix('● ').removeprefix('○ ')
        color = index.data(Qt.ItemDataRole.ForegroundRole)
        color = color.color() if hasattr(color, 'color') else QColor('#abc9de')
        width = min(option.rect.width(), option.fontMetrics.horizontalAdvance(text) + 32)
        rect = QRectF(option.rect.left(), option.rect.center().y() - 13, max(0, width), 26)
        painter.save(); painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        fill = QColor(color); fill.setAlpha(24); border = QColor(color); border.setAlpha(150)
        painter.setBrush(fill); painter.setPen(QPen(border, 1)); painter.drawRoundedRect(rect, 6, 6)
        painter.setPen(color); painter.drawText(rect, Qt.AlignmentFlag.AlignCenter, option.fontMetrics.elidedText(text, Qt.TextElideMode.ElideRight, max(0, int(width) - 12)))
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
            if original not in wrappers: wrappers[original] = RowCards(view, original)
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
            view.verticalHeader().setMinimumSectionSize(56)
            view.verticalHeader().setDefaultSectionSize(max(56, view.verticalHeader().defaultSectionSize()))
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
