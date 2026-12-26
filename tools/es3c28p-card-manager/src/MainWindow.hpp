#pragma once

#include <QMainWindow>

#include "Fat32Image.hpp"

class QLabel;
class QPushButton;
class QTableWidget;

// Small file manager for one FAT32 SD card image.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

private:
    void newImage();
    void openImage();
    void closeImage();
    void refresh();
    void updateButtons();
    void openSelectedFolder();
    void goUp();
    void addFiles();
    void makeFolder();
    void extractSelected();
    void deleteSelected();
    QString entryPath(const QString& name) const;

    Fat32Image m_image;
    QString m_dir;
    QLabel* m_imageLabel = nullptr;
    QLabel* m_infoLabel = nullptr;
    QLabel* m_pathLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_closeButton = nullptr;
    QPushButton* m_upButton = nullptr;
    QPushButton* m_addFilesButton = nullptr;
    QPushButton* m_newFolderButton = nullptr;
    QPushButton* m_extractButton = nullptr;
    QPushButton* m_deleteButton = nullptr;
    QPushButton* m_refreshButton = nullptr;
};
