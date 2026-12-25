#include "Theme.hpp"

QString Theme::styleSheet() {
    return QStringLiteral(R"(
QWidget { color: #e9eaf0; font-size: 13px; }
QMainWindow, QWidget#CentralRoot, QWidget#BoardStage { background-color: #0d0e12; }
QWidget#TopBar { background-color: #16181f; border-bottom: 1px solid #272b37; }
QWidget#ConsolePanel { background-color: #0a0b0e; border-top: 1px solid #272b37; }
QWidget#BoardBody { background-color: qlineargradient(x1:0.22, y1:0, x2:0.78, y2:1,
                     stop:0 #ffffff, stop:0.75 #e4e5e1);
                     border: 1px solid #c9cbc5; border-radius: 6px; }
QWidget[card="true"] { background-color: #16181f; border: 1px solid #272b37; border-radius: 12px; }
QToolButton#CardChevron { background: transparent; border: none; padding: 0; }
QScrollArea#CardColumnScroll, QWidget#CardColumnViewport, QWidget#CardColumnContent {
    background: transparent; border: none; }
QScrollArea#CardColumnScroll QScrollBar:vertical { width: 0px; min-width: 0px; max-width: 0px;
                                                   margin: 0px; border: none; background: transparent; }
QLabel { background: transparent; }
QLabel[brand="true"] { font-size: 15px; font-weight: 600; }
QLabel[tag="true"] { color: #8a8fa1; }
QLabel[cardTitle="true"] { font-size: 13px; font-weight: 600; }
QLabel[cardSub="true"] { color: #5c6172; font-family: "Consolas"; font-size: 11px; }
QLabel[cardSummary="true"] { color: #8a8fa1; font-size: 11px; }
QLabel[muted="true"] { color: #8a8fa1; }
QLabel[batteryHealth="warning"] { color: #ffb454; font-weight: 600; }
QLabel[batteryHealth="fault"] { color: #ff8080; font-weight: 600; }
QLabel[hint="true"] { color: #8a8fa1; font-size: 12px; }
QLabel[pill="true"] { background-color: #1d2029; border: 1px solid #272b37; border-radius: 11px;
                       padding: 3px 10px; color: #8a8fa1; }
QPushButton, QToolButton { background-color: #1d2029; border: 1px solid #272b37; border-radius: 7px;
                           padding: 5px 10px; color: #e9eaf0; }
QPushButton:hover, QToolButton:hover { background-color: #232733; border-color: #3a4050; }
QPushButton:pressed, QToolButton:pressed { background-color: #16181f; }
QPushButton:disabled, QToolButton:disabled { color: #5c6172; }
QPushButton:checked, QToolButton:checked { border-color: #ff7a45; color: #ff7a45; }
QPushButton[small="true"], QToolButton[small="true"] { padding: 3px 8px; font-size: 12px; }
QPushButton[accent="true"], QToolButton[accent="true"] { border-color: #ff7a45; color: #ff7a45; }
QToolButton::menu-indicator { image: none; width: 0px; }
QComboBox, QSpinBox, QLineEdit { background-color: #1d2029; border: 1px solid #272b37; border-radius: 6px;
                                 padding: 3px 6px; color: #e9eaf0; selection-background-color: #ff7a45; }
QComboBox QAbstractItemView { background-color: #16181f; border: 1px solid #272b37; color: #e9eaf0;
                              selection-background-color: #272b37; }
QCheckBox { color: #8a8fa1; }
QSlider::groove:horizontal { height: 4px; background: #272b37; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #ff7a45; border-radius: 2px; }
QSlider::add-page:horizontal { background: #272b37; border-radius: 2px; }
QSlider::handle:horizontal { width: 12px; margin: -5px 0; background: #e9eaf0; border-radius: 6px; }
QProgressBar { background-color: #1d2029; border: none; border-radius: 3px; max-height: 6px; }
QProgressBar#SetupProgressBar { max-height: 12px; border-radius: 4px; }
QProgressBar::chunk { background-color: #4fd18b; border-radius: 3px; }
QListWidget, QPlainTextEdit { background-color: #0a0b0e; border: 1px solid #272b37; border-radius: 6px;
                              color: #e9eaf0; }
QPlainTextEdit#UartLog { border: none; border-top: 1px solid #272b37; border-radius: 0;
                         padding: 2px 14px 8px 14px; }
QListWidget::item { padding: 1px 2px; }
QMenu { background-color: #16181f; border: 1px solid #272b37; padding: 4px; color: #e9eaf0; }
QMenu::item { padding: 4px 18px; }
QMenu::item:selected { background-color: #272b37; }
QMenu::item:disabled { color: #5c6172; }
QMenu::separator { height: 1px; background: #272b37; margin: 4px 6px; }
QToolTip { background-color: #1d2029; color: #e9eaf0; border: 1px solid #272b37; padding: 4px; }
QDialog, QMessageBox { background-color: #0d0e12; }
QGroupBox { background-color: #16181f; border: 1px solid #272b37; border-radius: 8px; margin-top: 10px;
            padding-top: 8px; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #8a8fa1; }
QScrollBar:vertical { background: #0a0b0e; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #272b37; border-radius: 5px; min-height: 20px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: #0a0b0e; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: #272b37; border-radius: 5px; min-width: 20px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
)");
}
