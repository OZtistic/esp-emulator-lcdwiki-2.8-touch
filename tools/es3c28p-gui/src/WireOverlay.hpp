#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QTimer>
#include <QWidget>

class QScrollBar;

// Draws the curved lines from each part card to the board, in the board stage.
// A line lights in the accent color for a moment when its part is active.
class WireOverlay : public QWidget {
    Q_OBJECT
public:
    explicit WireOverlay(QWidget* stage, QWidget* parent = nullptr);

    void setBoard(QWidget* board);
    void addWire(const QString& name, QWidget* card, bool left);
    void pulse(const QString& name, int ms = 260);
    int wireCount() const { return int(m_wires.size()); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    struct Wire {
        QString name;
        QWidget* card = nullptr;
        QWidget* clip = nullptr;
        bool left = false;
    };
    struct Pulse {
        qint64 started = 0;
        int ms = 0;
    };

    QWidget* m_stage = nullptr;
    QWidget* m_board = nullptr;
    QList<Wire> m_wires;
    QSet<QScrollBar*> m_scrollBars;
    QHash<QString, Pulse> m_pulses;
    QTimer m_timer;
};
