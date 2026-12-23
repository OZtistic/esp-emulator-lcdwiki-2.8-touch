#pragma once

#include <QDockWidget>

#include "SdCardState.hpp"

class QLabel;
class QListWidget;

// SD card state from the firmware UART: mount, size, and root file list.
class SdCardDock : public QDockWidget {
    Q_OBJECT
public:
    explicit SdCardDock(QWidget* parent = nullptr);

    void reset();
    void applyLine(const QString& line);
    void setMissingImage();
    void setResetPrompt();

private:
    void refresh();

    SdCardState m_state;
    QLabel* m_mountLabel = nullptr;
    QLabel* m_sizeLabel = nullptr;
    QLabel* m_noteLabel = nullptr;
    QListWidget* m_files = nullptr;
};
