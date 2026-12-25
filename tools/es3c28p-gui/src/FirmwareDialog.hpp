#pragma once

#include <QDialog>
#include <QString>

#include "FirmwareLibrary.hpp"

class QLabel;
class QListWidget;
class QPushButton;

class FirmwareDialog : public QDialog {
public:
    enum class Action {
        None,
        UseSelected,
        SwapRestart,
    };

    explicit FirmwareDialog(FirmwareLibrary& library, bool canSwap, bool isAttached,
                            QWidget* parent = nullptr);

    QString addFirmwareFromPaths(const QString& binPath, const QString& elfPath = QString());
    void selectEntry(const QString& id);
    QString currentEntryId() const;
    Action action() const;

private:
    void refresh(const QString& keepId = QString());
    void updateDetails();
    void setMessage(const QString& text);
    void onLoadBin();
    void onChooseElf();
    void onClearElf();
    void onRemove();
    void onUseSelected();
    void onSwapRestart();

    FirmwareLibrary& m_library;
    bool m_canSwap = false;
    bool m_isAttached = false;
    Action m_action = Action::None;

    QListWidget* m_list = nullptr;
    QPushButton* m_chooseElfButton = nullptr;
    QPushButton* m_clearElfButton = nullptr;
    QPushButton* m_removeButton = nullptr;
    QPushButton* m_useButton = nullptr;
    QPushButton* m_swapButton = nullptr;
    QLabel* m_pathsLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_messageLabel = nullptr;
};
