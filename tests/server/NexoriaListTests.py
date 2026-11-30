"""Real Qt editing, selection and check-state behavior through row surfaces."""
import os
from pathlib import Path
import sys
import unittest
from unittest import mock
os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'SRC/Tools/ServerManager'))
from PySide6.QtCore import Qt
from PySide6.QtGui import QStandardItem, QStandardItemModel
from PySide6.QtTest import QTest
from PySide6.QtWidgets import (QAbstractItemView, QApplication, QComboBox, QLineEdit,
    QListWidget, QStyledItemDelegate, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget)
from manager_ui import STYLE
from nexoria_ui import scope
from window import JsonFields, VALUE_ROLE
from name_picker import enable_name_search


class AuditDelegate(QStyledItemDelegate):
    def __init__(self, owner):
        super().__init__(owner); self.calls = []; self.owner = owner
    def createEditor(self, parent, option, index):
        self.calls.append(('create', self.parent() is self.owner))
        return QLineEdit(parent)
    def setModelData(self, editor, model, index):
        self.calls.append(('commit', editor.text()))
        super().setModelData(editor, model, index)


class ListTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setStyle('Fusion'); cls.app.setStyleSheet(STYLE)

    def setUp(self):
        self.callback_errors = []
        self.error_hook = mock.patch.object(sys, 'excepthook', side_effect=lambda *args: self.callback_errors.append(args))
        self.error_hook.start()
        self.host = QWidget(); scope(self.host)
        self.layout = QVBoxLayout(self.host); self.host.resize(760, 460)

    def tearDown(self):
        self.host.close(); self.host.deleteLater(); self.app.processEvents()
        self.error_hook.stop()
        self.assertEqual(self.callback_errors, [], 'A queued Qt callback failed')

    def show(self, view):
        self.layout.addWidget(view); self.host.show(); self.app.processEvents(); QTest.qWait(10)

    def table(self):
        view = QTableWidget(3, 2)
        for row in range(3):
            for col in range(2): view.setItem(row, col, QTableWidgetItem(str(row * 10 + col)))
        return view

    def test_custom_editor_keeps_owner_and_commits_once_with_enter(self):
        view = self.table(); audit = AuditDelegate(self.host); view.setItemDelegate(audit); self.show(view)
        view.editItem(view.item(0, 0)); self.app.processEvents()
        editor = view.findChild(QLineEdit)
        self.assertIsNotNone(editor)
        editor.selectAll(); QTest.keyClicks(editor, '42'); QTest.keyClick(editor, Qt.Key.Key_Return); self.app.processEvents()
        self.assertEqual(view.item(0, 0).text(), '42')
        self.assertEqual(audit.calls, [('create', True), ('commit', '42')])

    def test_escape_cancels_without_publishing_the_editor_value(self):
        view = self.table(); audit = AuditDelegate(self.host); view.setItemDelegate(audit); self.show(view)
        view.editItem(view.item(1, 0)); self.app.processEvents(); editor = view.findChild(QLineEdit)
        editor.selectAll(); QTest.keyClicks(editor, '99'); QTest.keyClick(editor, Qt.Key.Key_Escape); self.app.processEvents()
        self.assertEqual(view.item(1, 0).text(), '10')
        self.assertEqual(audit.calls, [('create', True)])

    def test_column_specific_editor_and_hidden_columns_keep_their_targets(self):
        view = self.table(); audit = AuditDelegate(self.host); view.setItemDelegateForColumn(1, audit)
        view.setColumnHidden(0, True); self.show(view)
        view.editItem(view.item(2, 1)); self.app.processEvents(); editor = view.findChild(QLineEdit)
        editor.selectAll(); QTest.keyClicks(editor, '77'); QTest.keyClick(editor, Qt.Key.Key_Return); self.app.processEvents()
        self.assertEqual(view.item(2, 1).text(), '77'); self.assertEqual(view.item(2, 0).text(), '20')
        self.assertEqual(audit.calls, [('create', True), ('commit', '77')])

    def test_boolean_json_editor_preserves_boolean_type(self):
        fields = JsonFields(); fields.set_value({'rows': [{'number': 1, 'enabled': False}]}); self.show(fields)
        table = fields.table
        cell = next(table.item(r, c) for r in range(table.rowCount()) for c in range(table.columnCount())
                    if table.item(r, c) is not None and type(table.item(r, c).data(VALUE_ROLE)) is bool)
        table.editItem(cell); self.app.processEvents(); editor = table.findChild(QComboBox)
        self.assertIsNotNone(editor)
        editor.setCurrentIndex(1); QTest.keyClick(editor, Qt.Key.Key_Return); self.app.processEvents(); fields.flush()
        self.assertIs(fields.value['rows'][0]['enabled'], True)

    def test_ctrl_selection_and_paint_do_not_modify_model_data(self):
        view = self.table(); view.setSelectionBehavior(QAbstractItemView.SelectionBehavior.SelectRows)
        view.setSelectionMode(QAbstractItemView.SelectionMode.ExtendedSelection); self.show(view)
        changes = []; view.model().dataChanged.connect(lambda *args: changes.append(args))
        QTest.mouseClick(view.viewport(), Qt.MouseButton.LeftButton, pos=view.visualRect(view.model().index(0, 0)).center())
        QTest.mouseClick(view.viewport(), Qt.MouseButton.LeftButton, Qt.KeyboardModifier.ControlModifier,
                         view.visualRect(view.model().index(2, 0)).center())
        view.grab(); self.app.processEvents()
        self.assertEqual([i.row() for i in view.selectionModel().selectedRows()], [0, 2])
        self.assertEqual(changes, [])

    def test_keyboard_check_state_still_toggles(self):
        view = self.table(); view.item(0, 0).setCheckState(Qt.CheckState.Unchecked); self.show(view)
        view.setCurrentCell(0, 0); view.setFocus(); QTest.keyClick(view, Qt.Key.Key_Space); self.app.processEvents()
        self.assertEqual(view.item(0, 0).checkState(), Qt.CheckState.Checked)

    def test_multiline_list_can_scroll_to_and_select_the_last_entry(self):
        view = QListWidget(); view.addItems(['Csoport %d\nHárom külön tárgy' % i for i in range(30)]); self.show(view)
        view.scrollToItem(view.item(29)); self.app.processEvents()
        QTest.mouseClick(view.viewport(), Qt.MouseButton.LeftButton, pos=view.visualItemRect(view.item(29)).center())
        self.assertEqual(view.currentRow(), 29)
        self.assertEqual(view.item(29).text(), 'Csoport 29\nHárom külön tárgy')

    def test_completion_popup_keeps_the_selected_native_item_key(self):
        combo = QComboBox(); model = QStandardItemModel(combo)
        for name, key in [('Alma', '6:1'), ('Almásfa', '6:2')]:
            item = QStandardItem(name); item.setData(key, Qt.ItemDataRole.UserRole); model.appendRow(item)
        combo.setModel(model); enable_name_search(combo); self.show(combo)
        combo.lineEdit().selectAll(); QTest.keyClicks(combo.lineEdit(), 'alma'); combo.completer().complete(); self.app.processEvents()
        popup = combo.completer().popup(); popup.setCurrentIndex(popup.model().index(1, 0))
        QTest.keyClick(popup, Qt.Key.Key_Return); self.app.processEvents()
        self.assertEqual(combo.currentData(), '6:2'); self.assertEqual(combo.currentText(), 'Almásfa')


if __name__ == '__main__': unittest.main()
