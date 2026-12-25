#pragma once

#include <QHash>
#include <QList>
#include <QTimer>
#include <QWidget>

// Draws the curved lines from each part card to the board, in the board stage.
// A line lights in the accent color for a moment when its part is active.
class WireOverlay : public QWidget {
    Q_OBJECT
public:
    explicit WireOverlay(QWidget* stage, QWidget* parent = nullptr);

    void setBoard(QWidget* board);
    void addWire(const QString& name, QWidget* card, bool left, double fraction);
    void pulse(const QString& name, int ms = 260);
    int wireCount() const { return int(m_wires.size()); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    struct Wire {
        QString name;
        QWidget* card = nullptr;
        bool left = false;
        double fraction = 0.5;
    };
    struct Pulse {
        qint64 started = 0;
        int ms = 0;
    };

    QWidget* m_stage = nullptr;
    QWidget* m_board = nullptr;
    QList<Wire> m_wires;
    QHash<QString, Pulse> m_pulses;
    QTimer m_timer;
};
