#pragma once

#include "CollapsibleCard.hpp"
#include "SdCardState.hpp"

class QLabel;
class QListWidget;
class QPushButton;

// Storage card: card image, slot controls, and optional firmware report.
class SdCardDock : public CollapsibleCard {
    Q_OBJECT
public:
    explicit SdCardDock(QWidget* parent = nullptr);

    void reset();
    void setCardImage(const QString& path);
    void setCardImageBytes(qint64 bytes);
    void setControlConnected(bool connected);
    void applyLine(const QString& line);
    void setCardInserted(bool inserted, const QString& note);
    void setMissingImage();
    void setResetPrompt();

signals:
    void ejectRequested();
    void insertRequested();

private:
    void refresh();
    QString imageSizeText() const;

    SdCardState m_state;
    QLabel* m_imageLabel = nullptr;
    QLabel* m_presentLabel = nullptr;
    QLabel* m_mountLabel = nullptr;
    QLabel* m_sizeLabel = nullptr;
    QLabel* m_noteLabel = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QWidget* m_details = nullptr;
    QListWidget* m_files = nullptr;
    QPushButton* m_ejectButton = nullptr;
    QPushButton* m_insertButton = nullptr;
    bool m_active = false;
    bool m_controlConnected = false;
    bool m_cardInserted = true;
    QString m_imageName = QStringLiteral("card.img");
    qint64 m_imageBytes = 0;
    bool m_imageFound = false;
};
