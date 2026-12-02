// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT
#include "media/PlaybackCoordinator.h"

#include "settings/Settings.h"

#include <QPointer>
#include <QVector>

PlaybackCoordinator &PlaybackCoordinator::self()
{
    static PlaybackCoordinator coordinator;
    return coordinator;
}

void PlaybackCoordinator::registerPlayer(QObject *owner, std::function<bool()> active, std::function<void()> pause)
{
    if (m_players.contains(owner))
        return;
    m_players.insert(owner, {std::move(active), std::move(pause), 0});
    connect(owner, &QObject::destroyed, this, [this, owner] { m_players.remove(owner); });
}

quint64 PlaybackCoordinator::request(QObject *owner)
{
    auto it = m_players.find(owner);
    if (it == m_players.end())
        return 0;
    const quint64 next = ++m_sequence;
    it->token = next;
    m_current = next;
    if (!allowMultiple()) {
        QVector<QPointer<QObject>> others;
        for (auto i = m_players.begin(); i != m_players.end(); ++i)
            if (i.key() != owner) {
                i->token = 0;
                others.append(i.key());
            }
        for (const auto &other : others) {
            if (m_current != next)
                break;
            const auto player = m_players.value(other.data());
            if (other && player.active && player.active() && other && m_current == next && player.pause)
                player.pause();
        }
    }
    if (m_current == next)
        Q_EMIT requested(owner, next);
    return next;
}

quint64 PlaybackCoordinator::token(QObject *owner) const
{
    return m_players.value(owner).token;
}

bool PlaybackCoordinator::canContinue(QObject *owner, quint64 token) const
{
    return token && m_players.contains(owner) && m_players.value(owner).token == token && (allowMultiple() || token == m_current);
}

bool PlaybackCoordinator::allowMultiple() const
{
    return Settings::Player::allowMultiplePlayback.get();
}

void PlaybackCoordinator::setAllowMultiple(bool allow)
{
    if (allowMultiple() == allow)
        return;
    Settings::Player::allowMultiplePlayback.set(allow);
    if (!allow) {
        QObject *latest = nullptr;
        quint64 newest = 0;
        for (auto i = m_players.cbegin(); i != m_players.cend(); ++i) {
            if (i->active() && i->token > newest) {
                newest = i->token;
                latest = i.key();
            }
        }
        m_current = newest;
        QVector<QPointer<QObject>> others;
        for (auto i = m_players.begin(); i != m_players.end(); ++i)
            if (i.key() != latest) {
                i->token = 0;
                others.append(i.key());
            }
        for (const auto &other : others) {
            if (m_current != newest)
                break;
            const auto player = m_players.value(other.data());
            if (other && player.active && player.active() && other && m_current == newest && player.pause)
                player.pause();
        }
        if (m_current == newest)
            Q_EMIT requested(latest, newest);
    }
    Q_EMIT allowMultipleChanged(allow);
}
