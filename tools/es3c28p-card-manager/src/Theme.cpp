#include "Theme.hpp"

QString Theme::styleSheet() {
    return QStringLiteral(R"(
QWidget { color: #e9eaf0; font-size: 13px; }
QMainWindow, QDialog, QMessageBox { background-color: #0d0e12; }
QWidget#TopBar { background-color: #16181f; border-bottom: 1px solid #272b37; }
QLabel { background: transparent; }
QLabel[brand="true"] { font-size: 15px; font-weight: 600; }
QLabel[muted="true"] { color: #8a8fa1; }
QLabel[error="true"] { color: #ff8080; }
QPushButton { background-color: #1d2029; border: 1px solid #272b37; border-radius: 7px;
              padding: 5px 10px; color: #e9eaf0; }
QPushButton:hover { background-color: #232733; border-color: #3a4050; }
QPushButton:pressed { background-color: #16181f; }
QPushButton:disabled { color: #5c6172; }
QPushButton[accent="true"] { border-color: #ff7a45; color: #ff7a45; }
QLineEdit, QSpinBox { background-color: #1d2029; border: 1px solid #272b37; border-radius: 6px;
                      padding: 3px 6px; color: #e9eaf0; selection-background-color: #ff7a45; }
QTableWidget { background-color: #0a0b0e; border: 1px solid #272b37; border-radius: 8px;
               color: #e9eaf0; gridline-color: #272b37; }
QTableWidget::item { padding: 2px 6px; }
QTableWidget::item:selected { background-color: #272b37; }
QHeaderView::section { background-color: #16181f; color: #8a8fa1; border: none;
                       border-bottom: 1px solid #272b37; padding: 5px 8px; }
QTableCornerButton::section { background-color: #16181f; border: none; }
QToolTip { background-color: #1d2029; color: #e9eaf0; border: 1px solid #272b37; padding: 4px; }
QScrollBar:vertical { background: #0a0b0e; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #272b37; border-radius: 5px; min-height: 20px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: #0a0b0e; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: #272b37; border-radius: 5px; min-width: 20px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QMenu { background-color: #16181f; border: 1px solid #272b37; color: #e9eaf0; }
QMenu::item:selected { background-color: #272b37; }
)");
}
