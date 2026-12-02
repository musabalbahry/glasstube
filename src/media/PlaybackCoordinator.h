// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT
#pragma once

#include <QHash>
#include <QObject>
#include <functional>

/// Coordinates the logical watch and Shorts players, including pending loads.
class PlaybackCoordinator : public QObject
{
    Q_OBJECT
public:
    static PlaybackCoordinator &self();
    void registerPlayer(QObject *owner, std::function<bool()> active, std::function<void()> pause);
    quint64 request(QObject *owner);
    quint64 token(QObject *owner) const;
    bool canContinue(QObject *owner, quint64 token) const;
    bool allowMultiple() const;
    void setAllowMultiple(bool allow);

Q_SIGNALS:
    void allowMultipleChanged(bool allow);
    void requested(QObject *owner, quint64 token);

private:
    struct Player {
        std::function<bool()> active;
        std::function<void()> pause;
        quint64 token = 0;
    };
    QHash<QObject *, Player> m_players;
    quint64 m_sequence = 0;
    quint64 m_current = 0;
};
